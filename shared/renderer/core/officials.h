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
  bool goalie = false;
  unsigned team = 0;
};

struct Zone {
  bool entered = false, offside = false;
};

struct Scene {
  uint32_t tick, period, phase, seconds, goals;
  uint32_t regulation_seconds = 1200;
  Point puck, ahead, native;
  Traffic traffic[14];
  int count = 0;
  Zone zones[2];
  bool penalty = false, boxed = false;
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
  float heading = 0, look = 0, wave = 0, raised = 0, stride = 0, drive = 0;
  float point = 0, windup = 0, perch = 0, native = 0;
  float jump = 0;
  Point landing{};

  // A board hop is anchored on the wall until the skater lands. Hold
  // briefly at the top if a second player is following the first one.
  void hop(Point boards, bool start, bool occupied, float dt) {
    constexpr float duration = .78f;
    if (start && jump <= 0) {
      landing = boards;
      jump = duration;
    }
    if (jump > 0) {
      jump = std::max(0.f, jump - dt);
      if (occupied && perch >= .99f) jump = std::max(.24f, jump);
      perch = std::clamp(std::min(jump, duration - jump) * 5.f, 0.f, 1.f);
    } else
      perch = 0;
  }

  // Look down the wall far enough to take off before the skater arrives.
  // A player passing inside the available lane needs no reaction.
  void watch_wall(const Scene& s, float side, float dt) {
    bool approach = false, occupied = false;
    for (int j = 0; j < s.count; ++j) {
      const auto& t = s.traffic[j];
      if (t.goalie) continue;
      const Point path = t.ahead - t.pos;
      const float time = std::clamp((pos - t.pos).dot(path) / std::max(.001f, path.dot(path)), 0.f, 1.35f);
      const Point closest = t.pos + path * time;
      if (side * closest.x < 10.85f || std::abs(closest.z - pos.z) > 1.35f) continue;
      occupied = true;
      if (std::abs(path.z) > .32f && (pos.z - t.pos.z) * path.z > 0) approach = true;
    }
    hop(rink({side * 13.f, pos.z}), approach, occupied, dt);
  }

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

  void move(const Scene& s, Point target, float side, float dt, bool reset, bool hustle, bool hold,
            bool reverse = false, const Point* watch = nullptr) {
    if (reset) {
      pos = target;
      velocity = {};
      stride = drive = native = 0;
    } else {
      Point desired = ((rink(target) - pos) * 2.6f).limit(hustle ? 8.f : 6.6f);
      if (hold) desired = {};
      const Point path = steer(s, desired, side, dt);
      const bool evade = (path - desired).length() > .1f;
      const Point step = velocity + (path - velocity).limit(dt * (evade ? 26.f : hustle ? 18.f : 13.f));
      const Point next = slide(s, rink(pos + step * dt), dt);
      velocity = (next - pos) * (1.f / dt);
      pos = next;
      const float speed = velocity.length();
      // Ease into the stride and coast out of it as the skater brakes.
      const float effort = std::clamp((speed - .25f) / 5.5f, 0.f, 1.f);
      drive += std::clamp(effort - drive, -dt * 3.5f, dt * 4.f);
      stride += dt * 30.f * std::min(1.f, speed / 4.f);
    }
    const Point focus = watch ? *watch : s.puck;
    Point gaze = focus - pos;
    const float speed = velocity.length();
    if (speed > 1.2f && !hold && !reverse) {
      // Follow the skating lane with the hips. Keep watching play when
      // backing out, and hold the view across the line while signalling.
      const Point travel = velocity * (velocity.dot({std::sin(heading), std::cos(heading)}) < 0 ? -1.f : 1.f);
      const float w = std::min(.88f, (speed - 1.2f) * .45f);
      gaze = gaze.limit(1.f) * (1.f - w) + travel.limit(1.f) * w;
    } else if (hold || reverse) {
      gaze = {-side, 0};
    }
    const float turn = std::remainder(std::atan2(gaze.x, gaze.z) - heading, 6.2831853f);
    const float rate = hold ? 1.25f : 3.6f;
    heading += reset ? turn : std::clamp(turn, -rate * dt, rate * dt);
    const Point puck = focus - pos;
    const float yaw = std::remainder(std::atan2(puck.x, puck.z) - heading, 6.2831853f);
    look += std::clamp(std::clamp(yaw, -.95f, .95f) - look, -dt * 4.f, dt * 4.f);
  }
};

struct BlueLine {
  bool armed = false;
  float remaining = 0;

  void update(Zone zone, Skater& skater, float depth, float dt, bool ready) {
    // Ignore the previous play's latches at the drop and while returning
    // to the line.
    if (!ready) {
      armed = false;
      remaining = skater.wave = skater.raised = 0;
      return;
    }
    // The game can register a re-entry between rendered samples. Its
    // warning is authoritative even when we missed the neutral-zone tick.
    // Only the onside washout needs a witnessed crossing.
    const bool delayed = zone.entered && zone.offside;
    if (delayed) {
      armed = false;
      remaining = skater.wave = 0;
    } else if (!zone.entered && depth < 7.35f && skater.raised == 0) {
      armed = true;
    } else if (armed && zone.entered && depth > 7.5f) {
      armed = false;
      remaining = 1.2f;
    }
    remaining = std::max(0.f, remaining - dt);
    const float wave = std::min(1.f, remaining * 4.f);
    skater.wave += std::clamp(wave - skater.wave, -dt * 5.f, dt * 5.f);
    skater.raised += std::clamp(float(delayed) - skater.raised, -dt * 4.f, dt * 5.f);
  }
};

// One referee at each end brackets the *skaters*, including the last
// defender on a breakout. A stationary goalie doesn't hold a ref back.
struct Coverage {
  bool deep = false;
  int lane = 0;

  float blocked = 0, escape = 0;
  Point boards{};

  // Prefer a skating route. If pinned on the puck side, retreat to the
  // closest section of boards. Only hop once the boards are within reach.
  void clear_lane(const Scene& s, Skater& ref, Point& target, float dt) {
    const float side = ref.pos.x < 0 ? -1.f : 1.f;
    bool crowded = false;
    for (int j = 0; j < s.count; j++) {
      const auto& skater = s.traffic[j];
      if (!skater.goalie && (ref.pos - skater.ahead).length() < 1.85f) crowded = true;
    }
    const bool pinned = crowded && (ref.pos - s.puck).length() < 3.1f &&
                        (ref.velocity.length() < 2.4f || std::abs(ref.pos.x) > 10.9f);
    blocked = pinned && ref.jump <= 0 ? blocked + dt : 0.f;
    if (blocked > .18f && escape <= 0) {
      boards = rink({side * 13.f, ref.pos.z});
      escape = std::max(1.15f, (boards - ref.pos).length() / 5.f + 1.f);
      blocked = 0;
    }
    bool start = false;
    if (escape > 0) {
      target = boards;
      escape = std::max(0.f, escape - dt);
      start = (ref.pos - boards).length() < .45f && (s.puck - ref.pos).length() < 3.3f && crowded;
      if (start) escape = 0;
    }
    ref.hop(boards, start, crowded, dt);
    if (ref.jump > 0) target = ref.landing;
  }

  Point target(const Scene& s, float side, float end, bool setup) {
    const float puck = end * s.puck.z;
    float last = -30.f;
    for (int j = 0; j < s.count; ++j) {
      const auto& player = s.traffic[j];
      if (player.goalie || std::abs(player.pos.x) > 12.95f) continue;
      last = std::max({last, end * player.pos.z, end * player.ahead.z});
    }
    // Get ahead of a rush early. Wait for both puck and skaters to clear
    // the line before following them into neutral ice.
    if (setup || (puck < 6.9f && last < 7.6f)) deep = false;
    if (puck > 7.7f || last > 13.f) deep = true;
    if (!deep) {
      lane = 0;
      const float lead = std::max(puck, s.ahead.z * end);
      const float depth = std::clamp(std::max(lead + 13.f, last + 4.f), -2.f, 24.f);
      return {side * 10.2f, end * depth};
    }

    // Golden triangle: home base on the dot's goal-line extension, a
    // closer sightline at the net, and a short escape along the boards.
    const float across = side * s.puck.x;
    const float approach = side * s.ahead.x;
    const bool corner = std::max(across, approach) > 5.f && std::max(puck, end * s.ahead.z) > 21.f;
    if (setup || puck < 18.f || across < 2.f) lane = 0;
    if (corner && lane == 0) lane = across > 7.f || approach > 8.f ? -1 : 1;
    if (lane == 1 && across > 8.f && puck > 23.f) lane = -1;
    if (lane == -1) return {side * 4.8f, end * 27.85f};
    if (lane == 1) return {side * 11.05f, end * 24.4f};
    if (puck > 23.f && std::abs(across) < 3.5f) return {side * 3.9f, end * 27.35f};
    return {side * 6.7f, end * 27.1f};
  }
};

// After the initial approach, each linesman shadows the skaters on his
// half of the crease. Prefer opponents close together over a lone skater.
// If there is no room between them, stay just outside the pair.
struct Whistle {
  Point focus{}, station{};
  bool arrived = false;

  Point follow(const Scene& s, Point pos, float side, float end, float dt, bool alone) {
    const Point flank{side * 3.8f, end * 24.6f};
    if (!arrived) {
      focus = {0, end * 26.f};
      station = flank;
      if (pos.z * end < 15.f) return {side * 7.f, end * 24.f};
      if ((pos - flank).length() > 3.f) return flank;
      arrived = true;
    }
    Point group{0, end * 25.f}, next = flank;
    if (alone) {
      // If both groups have already left the crease, follow them out
      // toward the blue line instead of waiting beside an empty net.
      group = {0, 0};
      next = {side * 5.f, end * 8.4f};
    }
    float best = 100.f;
    auto eligible = [&](const Traffic& t) {
      return !t.goalie && end * t.pos.z > (alone ? -4.f : 16.f) && std::abs(t.pos.x) < 11.8f &&
             end * t.pos.z < 29.f;
    };
    for (int i = 0; i < s.count; ++i) {
      const auto& a = s.traffic[i];
      if (!eligible(a)) continue;
      for (int j = i; j < s.count; ++j) {
        const auto& b = s.traffic[j];
        if (j != i && (!eligible(b) || b.team == a.team)) continue;
        const Point mid = (a.ahead + b.ahead) * .5f;
        if (!alone && mid.x * side < -.6f) continue;
        const float gap = (a.pos - b.pos).length();
        if (gap > 5.f) continue;
        const float score =
            (i == j ? 6.f : gap) + .42f * (mid - focus).length() + .22f * (mid - flank).length();
        if (score >= best) continue;
        best = score;
        group = mid;
        const Point offset = gap >= 3.f ? Point{} : Point{side * .8f, -end * 1.55f};
        next = mid + offset;
      }
    }
    if (alone) {
      // Trail the group at walking pace. Go around the front of the
      // crease if the players move to the other side of the net.
      next.x = std::clamp(next.x, -10.8f, 10.8f);
      if (pos.x * next.x < 0 || std::abs(next.x) < 2.f) next.z = end * std::min(22.8f, end * next.z);
    } else
      next.x = side * std::clamp(side * next.x, 1.6f, 10.8f);
    next.z = end * std::clamp(end * next.z, alone ? 6.f : 16.f, 26.f);
    focus = focus + (group - focus).limit(6.f * dt);
    station = station + (next - station).limit((alone ? 2.1f : 3.1f) * dt);
    return (station - pos).length() < .35f ? pos : station;
  }
};

struct Formation {
  Skater skaters[4];  // Referees, then linesmen. Index parity selects the end.
  int dropper = 0, reporting = -1;
  bool at_dot = false, centre = false, holding = false;
};

struct Crew : Formation {
  uint32_t last = 0, period = ~0u, release = 0;
  bool live = false, draw = false, opening = true, pending = false;
  float wall = -1.f;  // Wall of the negative-end linesman. The other pair mirrors it.
  float stoppage = 0;
  Coverage refs[2];
  Whistle watch[2];
  uint32_t goals = 0;
  float scoring_end = 0, point_time = 0;
  bool backing = false, returning = false;
  Point dot;
  BlueLine lines[2];

  void update(const Scene& s) {
    const bool start = period != s.period || s.tick < last;
    const bool setup = start || (s.phase == 3 && !draw);
    draw = s.phase == 3;
    if (start) opening = (period != ~0u && s.period != period) || s.seconds == s.regulation_seconds;
    if (setup) {
      if (scoring_end && !start && std::abs(s.puck.z) < 3.f) wall = scoring_end;
      scoring_end = point_time = 0;
      refs[0] = refs[1] = {};
    } else if (s.goals != goals) {
      scoring_end = s.puck.z < 0 ? -1.f : 1.f;
      point_time = 2.4f;
    }
    goals = s.goals;
    // The game's actor performs the infraction-specific motion. Reserve
    // the nearer referee for the entire stoppage, even as the camera cuts.
    if (draw || s.phase == 4 || scoring_end) {
      reporting = -1;
    } else if (reporting < 0 && (pending || s.penalty || s.boxed)) {
      reporting = (skaters[0].pos - s.native).length() < (skaters[1].pos - s.native).length() ? 0 : 1;
    }
    pending = s.penalty || (s.phase == 4 && s.boxed);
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
    if (draw || start) {
      dot = s.puck;
      returning = dropper >= 2;
      backing = returning && std::abs(dot.z) > 15.f;
    }
    if (s.phase == 4 && !live) {
      release = s.tick;
      opening = false;
    }
    live = s.phase == 4;
    holding = draw;
    at_dot = draw || (live && s.tick - release < 12);
    const float dt = std::clamp(s.tick - last, 1u, 4u) / 30.f;
    point_time = std::max(0.f, point_time - dt);
    last = s.tick;
    period = s.period;
    if (live || draw) {
      stoppage = 0;
      watch[0] = watch[1] = {};
    }
    if (!draw && !live && !stoppage && std::abs(s.puck.z) > 8.f) stoppage = s.puck.z < 0 ? -1.f : 1.f;
    for (int i = 0; i < 4; ++i) {
      auto& skater = skaters[i];
      const float end = i % 2 ? 1.f : -1.f;
      const bool line = i >= 2;
      const float side = wall * (i % 2 ? -1.f : 1.f) * (line ? 1.f : -1.f);
      const float depth = s.puck.z * end;
      if (setup) skater.point = skater.windup = 0;
      if (!live || setup) skater.jump = skater.perch = 0;
      if (line) {
        const bool on_duty = live && s.tick - release > 30 && !(i == dropper && returning);
        lines[i - 2].update(s.zones[i - 2], skater, depth, dt, on_duty);
      } else
        skater.raised += std::clamp(float(live && s.penalty) - skater.raised, -dt * 5.f, dt * 5.f);
      if (i == reporting) {
        skater.pos = s.native;
        skater.velocity = {};
        skater.raised = 0;
        continue;
      }
      if (i == dropper && at_dot) {
        skater.move(s, centre && s.native.x < 0 ? s.native * -1.f : s.native, side, dt, true, false, false);
        continue;
      }
      Point target;
      bool hustle = false, hold = false;
      const bool to_centre = line && scoring_end && end != scoring_end;
      if (to_centre) {
        // The high linesman takes the next draw. Leave the other one
        // at the scoring end to follow the players.
        target = {.9f, 0};
      } else if (line && stoppage) {
        auto& group = watch[i - 2];
        target = group.follow(s, skater.pos, side, stoppage, dt, scoring_end != 0);
        hustle = !group.arrived;
      } else if (line) {
        if (live && i == dropper && returning) {
          if (skater.pos.x * side > 11.25f) backing = false;
          if (!backing && std::abs(end * skater.pos.z - 7.62f) < 1.2f && skater.pos.x * side > 10.3f)
            returning = false;
        }
        // Face the dot and back straight to the wall before turning up ice.
        // On the far line wait on the end-zone side, then step across as
        // play enters. The rules latches can be stale during faceoffs.
        if (i == dropper && backing && live) {
          target = {side * 12.f, dot.z};
          hustle = true;
        } else {
          const bool inside = depth > 7.62f;
          const bool rush = depth > 4.f && end * s.ahead.z > 7.62f;
          target = {side * 11.85f, end * (inside ? 6.95f : rush ? 7.75f : 8.4f)};
          const bool at_line = std::abs(skater.pos.z - target.z) < .25f && side * skater.pos.x > 10.5f;
          hold = at_line && (skater.wave > .01f || skater.raised > .01f);
          if (!hold && !draw && (s.ahead - target).length() < 2.f)
            target = {side * 12.25f, end * (inside ? 5.8f : 9.5f)};
          hustle = i == dropper && returning;
        }
      } else if (draw && dropper == 0) {
        target = {-11.65f, 0.f};
      } else {
        target = refs[i].target(s, side, end, setup);
        const bool goal = scoring_end == end;
        if (goal) {
          // After the signal, clear the net on the same side and report
          // to the scorer's table at centre on the penalty-box wall.
          if (point_time > 0 || skater.point > .15f)
            target = {side * 2.75f, end * 27.1f};
          else if (skater.pos.z * end > 19.f)
            target = {side * 7.8f, end * 15.f};
          else
            target = {-11.55f, 0};
        } else if (scoring_end && skater.pos.x < -8.f && std::abs(skater.pos.z) < 4.5f) {
          target = {-10.3f, end * 5.2f};
        } else if (stoppage || (!setup && (target - skater.pos).length() < .48f))
          target = skater.pos;
        const bool point = goal && point_time > 0 && end * skater.pos.z > 21.f;
        // Cock the elbow, then drive the forearm down toward the net.
        // Let the straight arm fall naturally instead of rewinding the cue.
        skater.point += std::clamp(float(point) - skater.point, -dt * 2.8f, dt * 2.1f);
        skater.windup += std::clamp(float(point && skater.point < .6f) - skater.windup, -dt * 5.f, dt * 5.f);
        if (live && !goal)
          refs[i].clear_lane(s, skater, target, dt);
        else
          skater.perch = 0;
        hustle = (target - skater.pos).length() > 6.f;
      }
      const bool reverse = i == dropper && backing && live;
      const bool on_boards =
          line && live && !reverse && side * skater.pos.x > 11.25f && std::abs(skater.pos.z) < 22.f;
      if (on_boards || (line && live && skater.jump > 0)) skater.watch_wall(s, side, dt);
      const Point table{-13.f, 0};
      const Point* focus = to_centre ? &table : line && stoppage ? &watch[i - 2].focus : nullptr;
      if (!line && end == scoring_end && point_time <= 0 && skater.point <= .15f) focus = &table;
      skater.move(s, target, side, dt, setup, hustle, hold, reverse, focus);
      if (!line && skater.point > 0) {
        const float toward = std::atan2(-skater.pos.x, 27.2f * end - skater.pos.z);
        const float turn = std::remainder(toward - skater.heading, 6.2831853f);
        skater.heading += std::clamp(turn, -dt * 7.f, dt * 7.f);
        skater.look *= 1 - skater.point;
      }
      if (on_boards && skater.pos.x * side < 11.5f) {
        skater.pos.x = side * 11.5f;
        skater.velocity.x = 0;
      }
      if (skater.perch > 0) {
        skater.pos = skater.pos + (skater.landing - skater.pos) * skater.perch;
        skater.velocity = {};
      }
    }
  }
};

}  // namespace nhl::officials
