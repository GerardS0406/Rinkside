// Presentation only. The game owns every call and puck release.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace nhl::officials {

struct Point {
  float x = 0, z = 0;
  Point operator+(Point p) const { return {x + p.x, z + p.z}; }
  Point operator-(Point p) const { return {x - p.x, z - p.z}; }
  Point operator*(float k) const { return {x * k, z * k}; }
  float dot(Point p) const { return x * p.x + z * p.z; }
  float length() const { return std::sqrt(dot(*this)); }
  Point limit(float max) const {
    const float d = length();
    return d > max ? *this * (max / d) : *this;
  }
};

struct Traffic {
  Point pos, ahead;
};

struct Zone {
  bool entered = false, offside = false;
};

struct Scene {
  uint32_t tick, period, phase, seconds;
  Point puck, ahead, native;
  Traffic traffic[14];
  int count = 0;
  Zone zones[2];
  bool penalty = false;
};

// Clip to the boards, including their rounded corners.
inline Point rink(Point p) {
  p.z = std::clamp(p.z, -28.35f, 28.35f);
  const float corner = std::max(0.f, std::abs(p.z) - 21.95f);
  const float edge = 4.42f + std::sqrt(7.92f * 7.92f - corner * corner);
  return {std::clamp(p.x, -edge, edge), p.z};
}

struct Skater {
  Point pos, velocity;
  float heading = 0, look = 0, wave = 0, raised = 0, stride = 0;

  // Score swept paths in the moving player's frame. Try braking and the
  // boards first, then a short inside detour. Never push players or the puck.
  Point steer(const Scene& s, Point desired, float side, float dt) const {
    constexpr float horizon = .46f;
    auto risk = [&](Point v) {
      const Point end = rink(pos + (velocity * .12f + v * (horizon - .12f)));
      float cost = 0;
      for (int j = 0; j < s.count; ++j) {
        const auto& t = s.traffic[j];
        const Point gap = pos - t.pos;
        if (gap.dot(gap) > 121.f) continue;
        const Point rel = end - pos - (t.ahead - t.pos) * (horizon * 30.f / 8.f);
        const float time = std::clamp(-gap.dot(rel) / std::max(.0001f, rel.dot(rel)), dt / horizon, 1.f);
        const float room = (gap + rel * time).length();
        const float overlap = std::max(0.f, 1.55f - room);
        cost += overlap * overlap * 120.f + std::max(0.f, 1.f - room) * 450.f;
      }
      return cost;
    };
    Point best = desired;
    float score = risk(desired);
    if (score == 0) return best;
    auto try_path = [&](Point v) {
      const Point change = desired - v, turn = velocity - v;
      const float cost = risk(v) + .34f * change.dot(change) + .13f * turn.dot(turn);
      if (cost < score) {
        score = cost;
        best = v;
      }
    };
    try_path({});
    for (float x : {4.f, 0.f, -3.5f}) {
      for (float z : {desired.z, 0.f, 4.f, -4.f}) try_path(Point{x * side, z}.limit(7.f));
    }
    return best;
  }

  // A skater can cut into our lane after we started braking. Remove the
  // closing component of the step and slide along the outside of the player.
  Point slide(const Scene& s, Point next, float dt) const {
    for (int j = 0; j < s.count; ++j) {
      const auto& t = s.traffic[j];
      const Point gap = pos - t.pos;
      if (gap.dot(gap) > 9.f) continue;
      const Point normal = gap * (1.f / std::max(.001f, gap.length()));
      const Point future = t.pos + (t.ahead - t.pos) * (dt * 30.f / 8.f);
      const float closing = .94f - (next - future).dot(normal);
      if (closing > 0) next = rink(next + normal * std::min(4.f * dt, closing));
    }
    return pos + (next - pos).limit(8.5f * dt);
  }

  void move(const Scene& s, Point target, float side, float dt, bool reset, bool hustle, bool signal) {
    if (reset) {
      pos = target;
      velocity = {};
      stride = 0;
    } else {
      Point desired = ((rink(target) - pos) * 2.6f).limit(hustle ? 8.f : 6.6f);
      if (signal) desired = {};
      const Point path = steer(s, desired, side, dt);
      const bool evade = (path - desired).length() > .1f;
      const Point step = velocity + (path - velocity).limit(dt * (evade ? 26.f : hustle ? 18.f : 13.f));
      const Point next = slide(s, rink(pos + step * dt), dt);
      velocity = (next - pos) * (1.f / dt);
      pos = next;
      const float speed = velocity.length();
      stride += dt * std::min(7.2f, speed * 1.35f);
    }
    Point gaze = s.puck - pos;
    const float speed = velocity.length();
    if (speed > 1.2f && !signal) {
      // Follow the skating lane with the hips. Keep watching play when
      // backing out, and hold the view across the line while signalling.
      const Point travel = velocity * (velocity.dot({std::sin(heading), std::cos(heading)}) < 0 ? -1.f : 1.f);
      const float w = std::min(.88f, (speed - 1.2f) * .45f);
      gaze = gaze.limit(1.f) * (1.f - w) + travel.limit(1.f) * w;
    } else if (signal) {
      gaze = {-side, 0};
    }
    const float turn = std::remainder(std::atan2(gaze.x, gaze.z) - heading, 6.2831853f);
    const float rate = signal ? 1.25f : 3.6f;
    heading += reset ? turn : std::clamp(turn, -rate * dt, rate * dt);
    const Point puck = s.puck - pos;
    const float yaw = std::remainder(std::atan2(puck.x, puck.z) - heading, 6.2831853f);
    look += std::clamp(std::clamp(yaw, -.95f, .95f) - look, -dt * 4.f, dt * 4.f);
  }
};

struct BlueLine {
  bool inside = false, delayed = false;
  float remaining = 0;

  void update(Zone zone, Skater& skater, float dt, bool reset) {
    // A warning before the puck crosses isn't yet a delayed offside.
    const bool raise = zone.entered && zone.offside;
    if (reset || raise)
      remaining = 0;
    else if (delayed || (zone.entered && !inside))
      remaining = 1.2f;
    inside = zone.entered;
    delayed = !reset && raise;
    remaining = std::max(0.f, remaining - dt);
    const float wave = std::min(1.f, remaining * 4.f);
    skater.wave += std::clamp(wave - skater.wave, -dt * 5.f, dt * 5.f);
    skater.raised += std::clamp(float(delayed) - skater.raised, -dt * 5.f, dt * 5.f);
  }
};

struct Formation {
  Skater skaters[4];  // Referees, then linesmen. Index parity selects the end.
  int dropper = 0;
  bool at_dot = false, centre = false, holding = false;
};

struct Crew : Formation {
  uint32_t last = 0, period = ~0u, release = 0;
  bool live = false, draw = false, opening = true;
  float wall = -1.f;  // Wall of the negative-end linesman. The other pair mirrors it.
  float stoppage = 0;
  int exit[2]{};
  BlueLine lines[2];

  void update(const Scene& s) {
    const bool start = period != s.period || s.tick < last;
    const bool setup = start || (s.phase == 3 && !draw);
    draw = s.phase == 3;
    if (start) opening = (period != ~0u && s.period != period) || s.seconds == 1200;
    if (setup) {
      centre = std::abs(s.puck.z) < 3.f;
      const bool opener = opening && s.period < 3 && centre;
      dropper = opener ? 0 : (centre ? (wall > 0 ? 2 : 3) : (s.puck.z > 0 ? 3 : 2));
      // At centre the benches are at +X. Put the dropping referee on
      // that side, facing the other ref at the penalty box on -X.
      if (opener)
        wall = -1.f;
      else if (!centre && std::abs(s.puck.x) > 2.f)
        wall = (s.puck.x < 0 ? -1.f : 1.f) * (dropper == 2 ? 1.f : -1.f);
    }
    if (s.phase == 4 && !live) {
      release = s.tick;
      opening = false;
    }
    live = s.phase == 4;
    holding = draw;
    at_dot = draw || (live && s.tick - release < 12);
    const float dt = std::clamp(s.tick - last, 1u, 4u) / 30.f;
    last = s.tick;
    period = s.period;
    if (live || draw) stoppage = 0;
    if (!draw && !live && !stoppage && std::abs(s.puck.z) > 8.f) stoppage = s.puck.z < 0 ? -1.f : 1.f;
    for (int i = 0; i < 4; ++i) {
      auto& skater = skaters[i];
      const float end = i % 2 ? 1.f : -1.f;
      const bool line = i >= 2;
      const float side = wall * (i % 2 ? -1.f : 1.f) * (line ? 1.f : -1.f);
      if (line)
        lines[i - 2].update(s.zones[i - 2], skater, dt, setup || !live);
      else
        skater.raised += std::clamp(float(live && s.penalty) - skater.raised, -dt * 5.f, dt * 5.f);
      if (i == dropper && at_dot) {
        skater.move(s, centre && s.native.x < 0 ? s.native * -1.f : s.native, side, dt, true, false, false);
        continue;
      }
      const float depth = s.puck.z * end;
      Point target;
      bool hustle = false, hold = false;
      if (line && stoppage) {
        // Approach along separate lanes, then stay to either side of the
        // crease.
        const float lane = skater.pos.z * stoppage < 15.f ? 7.f : 3.8f;
        target = {side * lane, stoppage * (end == stoppage ? 25.5f : 23.8f)};
        hustle = true;
      } else if (line) {
        const bool retreat = i == dropper && live && s.tick - release < 26 && skater.pos.z * end > 12;
        target = {side * 11.85f, end * (retreat ? 15.f : 6.95f)};
        const bool at_line = std::abs(skater.pos.z - target.z) < .65f && side * skater.pos.x > 10.5f;
        hold = at_line && (skater.wave > .01f || skater.raised > .01f);
        if (!hold && !draw && !retreat && (s.ahead - target).length() < 2.5f) {
          target = {side * 12.25f, end * 5.25f};
        }
      } else if (draw && dropper == 0) {
        target = {-11.65f, 0.f};
      } else {
        // Keep a quiet lane along the wall. When a cycle comes down this
        // side, commit to one exit until play clears instead of reversing
        // every time the puck crosses the goal line.
        const float lead = std::clamp((depth - 9.f) / 12.f, 0.f, 1.f);
        target = {side * (11.45f - 2.7f * lead), end * std::clamp(11.f + .92f * depth, -2.f, 26.75f)};
        if (!live || depth < 10.f || (s.puck.x * side < 2.f && s.ahead.x * side < 2.f))
          exit[i] = 0;
        else if (!exit[i] && depth > 12.f && (s.puck.x * side > 4.f || s.ahead.x * side > 4.f))
          exit[i] = skater.pos.z * end > std::max(depth, s.ahead.z * end) + 1.f ? 1 : -1;
        if (exit[i] == 1)
          target = {side * 7.4f, end * 28.1f};
        else if (exit[i] == -1)
          target = {side * 12.1f, end * std::clamp(depth - 6.f, 10.f, 20.f)};
        if (live && ((s.ahead - skater.pos).length() < 4.f || (s.puck - target).length() < 3.f)) {
          target.x = side * 12.25f;
          const float away = skater.pos.z < s.ahead.z ? -1.f : 1.f;
          target.z = skater.pos.z + away * 3.f;
        }
        if (live && (target - skater.pos).length() < .6f) target = skater.pos;
        if (stoppage) target = skater.pos;
        const auto& linesman = skaters[i == 0 ? 3 : 2];
        if (live && (target - linesman.pos).length() < 1.9f) target.x = side * 9.6f;
      }
      skater.move(s, target, side, dt, setup, hustle, hold);
    }
  }
};

}  // namespace nhl::officials
