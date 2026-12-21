// Presentation only. The game's single official owns every whistle and puck release.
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

struct Scene {
  uint32_t tick, period, phase, seconds;
  Point puck, native;
  Point traffic[14];
  int count = 0;
};

struct Skater {
  Point pos, velocity;
  float heading = 0;

  void move(Point target, Point puck, float dt, bool reset) {
    if (reset) {
      pos = target;
      velocity = {};
    } else {
      const Point desired = ((target - pos) * 3.f).limit(7.2f);
      velocity = velocity + (desired - velocity).limit(13.f * dt);
      pos = pos + velocity * dt;
    }
    const Point look = puck - pos;
    const float turn = std::remainder(std::atan2(look.x, look.z) - heading, 6.2831853f);
    heading += reset ? turn : std::clamp(turn, -4.f * dt, 4.f * dt);
  }
};

struct Crew {
  Skater skaters[4];  // Referees, then linesmen. Index parity selects the end.
  int dropper = 0;
  uint32_t last = 0, period = ~0u, release = 0;
  bool live = false, at_dot = false, opening = true;

  void update(const Scene& s) {
    const bool start = period != s.period || s.tick < last;
    const bool draw = s.phase == 3;
    const bool setup = start || (draw && !at_dot);
    if (start) opening = (period != ~0u && s.period != period) || s.seconds == 1200;
    if (setup) {
      // AD periods start at zero. A repeat at centre after a goal is a linesman's draw.
      dropper = opening && s.period < 3 && std::abs(s.puck.z) < 3.f
                    ? 0
                    : (s.puck.z > 1.f || (s.puck.z >= -1.f && s.native.x < 0) ? 3 : 2);
    }
    at_dot = draw;
    if (s.phase == 4 && !live) {
      release = s.tick;
      opening = false;
    }
    live = s.phase == 4;
    const float dt = std::min(s.tick - last, 4u) / 30.f;
    last = s.tick;
    period = s.period;
    for (int i = 0; i < 4; ++i) {
      auto& skater = skaters[i];
      if (i == dropper && (draw || (live && s.tick - release < 20))) {
        skater.move(s.native, s.puck, dt, true);
        continue;
      }
      const float end = i % 2 ? 1.f : -1.f;
      const float side = i >= 2 ? -end : end;
      const float depth = s.puck.z * end;
      // Straddle opposite blue lines. The lead ref gets below the dots and
      // the trailing ref follows the rush up through neutral ice.
      Point target = i >= 2
                         ? Point{side * 11.65f, end * (7.62f + std::clamp((depth - 8.f) * .07f, -1.f, 1.f))}
                         : Point{side * (9.4f - std::clamp(depth - 17.f, 0.f, 10.f) * .16f),
                                 end * std::clamp(12.f + .84f * depth, -3.f, 26.4f)};
      auto avoid = [&](Point obstacle, float radius) {
        const Point gap = target - obstacle;
        if (std::abs(gap.x) > radius || std::abs(gap.z) > radius) return;
        const float push = radius - gap.length();
        if (push > 0) {
          target.x += side * push * .5f;
          target.z += (gap.z < 0 ? -1.f : 1.f) * push;
        }
      };
      avoid(s.puck, 3.3f);
      for (int j = 0; j < s.count; ++j) avoid(s.traffic[j], 2.4f);
      if (i >= 2) {
        avoid(skaters[i == 2 ? 1 : 0].pos, 2.3f);
        target.z = end * std::clamp(end * target.z, 4.5f, 10.8f);
      }
      target.x = std::clamp(target.x, -12.25f, 12.25f);
      target.z = std::clamp(target.z, -26.6f, 26.6f);
      skater.move(target, s.puck, dt, setup);
      // A sudden reversal while avoiding traffic can carry a skater past
      // his target. Stop at the boards, including the rounded corners.
      const float corner = std::max(0.f, std::abs(skater.pos.z) - 21.95f);
      const float wall = 4.42f + std::sqrt(std::max(0.f, 7.92f * 7.92f - corner * corner));
      skater.pos.x = std::clamp(skater.pos.x, -wall, wall);
    }
  }

  bool nativeAtDot() const { return at_dot || (live && last - release < 20); }
};

}  // namespace nhl::officials
