// Presentation only. The game's single official owns every whistle and puck
// release.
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
  float length() const { return std::sqrt(x * x + z * z); }
  Point limit(float max) const {
    const float d = length();
    return d > max ? *this * (max / d) : *this;
  }
};

struct Traffic {
  Point pos, ahead;
  int team;
  bool goalie;
};

struct Scene {
  uint32_t tick, period, phase, seconds;
  Point puck, ahead, native;
  Traffic traffic[14];
  int count = 0;
};

struct Skater {
  Point pos, velocity;
  float heading = 0, wave = 0, raised = 0;

  void move(Point target, Point puck, float dt, bool reset, bool hurry = false) {
    if (reset) {
      pos = target;
      velocity = {};
    } else {
      const Point desired = ((target - pos) * (hurry ? 5.f : 3.f)).limit(hurry ? 8.5f : 7.2f);
      velocity = velocity + (desired - velocity).limit((hurry ? 23.f : 14.f) * dt);
      pos = pos + velocity * dt;
    }
    const Point look = puck - pos;
    const float turn = std::remainder(std::atan2(look.x, look.z) - heading, 6.2831853f);
    heading += reset ? turn : std::clamp(turn, -4.f * dt, 4.f * dt);
  }
};

// Visual signals only. Infer the entry from skater and puck crossings, with
// room for a trailing skate. A tag-up clears the raised arm into a washout.
struct BlueLine {
  bool inside = false, delayed = false;
  float remaining = 0;

  void update(const Scene& s, Skater& skater, int attacking, float end, float dt, bool reset) {
    const float depth = end * s.puck.z;
    if (reset || s.phase != 4) {
      inside = depth > 7.62f;
      delayed = false;
      remaining = 0;
    } else {
      bool early = false;
      for (int j = 0; j < s.count; ++j) {
        const auto& t = s.traffic[j];
        if (t.team == attacking && !t.goalie && t.pos.z * end > 8.25f) early = true;
      }
      if (depth < 7.35f) {
        inside = delayed = false;
      } else if (!inside && depth > 7.8f) {
        inside = true;
        delayed = early;
        remaining = early ? 0.f : .95f;
      } else if (delayed && !early) {
        delayed = false;
        remaining = .95f;
      }
    }
    remaining = std::max(0.f, remaining - dt);
    const float wave = std::min(1.f, remaining * 4.f);
    skater.wave += std::clamp(wave - skater.wave, -dt * 5.f, dt * 5.f);
    skater.raised += std::clamp(float(delayed) - skater.raised, -dt * 5.f, dt * 5.f);
  }
};

struct Formation {
  Skater skaters[4];  // Referees, then linesmen. Index parity selects the end.
  int dropper = 0;
  bool at_dot = false, rotate = false;
};

struct Crew : Formation {
  uint32_t last = 0, period = ~0u, release = 0;
  bool live = false, draw = false, opening = true;
  float wall = -1.f;  // Wall of the negative-end linesman. The other pair mirrors it.
  int home_end = 1;
  BlueLine lines[2];

  void update(const Scene& s) {
    const bool start = period != s.period || s.tick < last;
    const bool setup = start || (s.phase == 3 && !draw);
    draw = s.phase == 3;
    if (start) opening = (period != ~0u && s.period != period) || s.seconds == 1200;
    if (setup) {
      const bool centre = std::abs(s.puck.z) < 3.f;
      const bool opener = opening && s.period < 3 && centre;
      dropper = opener ? 0 : (s.puck.z > 1.f || (centre && s.native.x < 0) ? 3 : 2);
      // At centre the benches are at +X. Put the dropping referee on
      // that side, facing the other ref at the penalty box on -X.
      rotate = opener && s.native.x < 0;
      if (opener)
        wall = -1.f;
      else if (std::abs(s.puck.x) > 2.f)
        wall = (s.puck.x < 0 ? -1.f : 1.f) * (dropper == 2 ? 1.f : -1.f);
    }
    if (s.phase == 4 && !live) {
      release = s.tick;
      opening = false;
    }
    live = s.phase == 4;
    at_dot = draw || (live && s.tick - release < 12);
    const float dt = std::min(s.tick - last, 4u) / 30.f;
    last = s.tick;
    period = s.period;
    for (int j = 0; j < s.count; ++j) {
      const auto& t = s.traffic[j];
      if (t.goalie && std::abs(t.pos.z) > 17.f) home_end = (t.pos.z > 0 ? 1 : -1) * (t.team == 0 ? 1 : -1);
    }
    for (int i = 0; i < 4; ++i) {
      auto& skater = skaters[i];
      const float end = i % 2 ? 1.f : -1.f;
      const bool line = i >= 2;
      const float side = wall * (i % 2 ? -1.f : 1.f) * (line ? 1.f : -1.f);
      if (line) lines[i - 2].update(s, skater, home_end == end ? 1 : 0, end, dt, setup);
      if (i == dropper && at_dot) {
        skater.move(rotate ? s.native * -1.f : s.native, s.puck, dt, true);
        continue;
      }
      const float depth = s.puck.z * end;
      Point target;
      bool hurry = false;
      const bool retreat = line && i == dropper && live && s.tick - release < 26 && skater.pos.z * end > 12;
      if (line) {
        // Stay on the neutral side once play has entered. After a draw
        // back out to the nearest wall before tracking up to the line.
        target = {side * 11.75f, end * (depth > 7.62f ? 6.85f : 7.35f)};
        if (retreat) target.z = end * 15.f;
      } else if (draw && dropper == 0) {
        target = {-11.65f, 0.f};
      } else {
        const float lead = std::clamp((depth - 9.f) / 12.f, 0.f, 1.f);
        target = {side * (10.9f - 2.f * lead), end * std::clamp(11.f + .92f * depth, -2.f, 26.75f)};
        // Leave the corner before the puck arrives. Escape up the boards
        // if the puck is low, or tuck below the goal line on a high cycle.
        if (depth > 12.f && (s.puck.x * side > 3.5f || s.ahead.x * side > 4.f)) {
          if (std::max(depth, s.ahead.z * end) > 23.f) {
            target = {side * 11.85f, end * std::clamp(depth - 7.f, 14.f, 20.f)};
          } else {
            target = {side * 7.3f, end * 28.15f};
          }
          hurry = true;
        }
      }
      auto avoid = [&](Point obstacle, float radius) {
        const Point gap = target - obstacle;
        if (std::abs(gap.x) > radius || std::abs(gap.z) > radius) return;
        const float push = radius - gap.length();
        if (push > 0) {
          target.x += side * push * .4f;
          target.z += (gap.z < 0 ? -1.f : 1.f) * push;
          hurry = true;
        }
      };
      if (!draw) {
        avoid(s.puck, line ? 3.f : 4.2f);
        avoid(s.ahead, line ? 3.f : 4.8f);
        for (int j = 0; j < s.count; ++j) avoid(s.traffic[j].ahead, 2.7f);
      }
      if (line) {
        avoid(skaters[i == 2 ? 1 : 0].pos, 2.4f);
        target.z = end * std::clamp(end * target.z, 4.8f, retreat ? 15.f : depth > 7.62f ? 7.1f : 8.8f);
      }
      target.x = std::clamp(target.x, -12.25f, 12.25f);
      target.z = std::clamp(target.z, -28.35f, 28.35f);
      skater.move(target, s.puck, dt, setup, hurry);
      const float corner = std::max(0.f, std::abs(skater.pos.z) - 21.95f);
      const float edge = 4.42f + std::sqrt(std::max(0.f, 7.92f * 7.92f - corner * corner));
      skater.pos.x = std::clamp(skater.pos.x, -edge, edge);
    }
  }
};

}  // namespace nhl::officials
