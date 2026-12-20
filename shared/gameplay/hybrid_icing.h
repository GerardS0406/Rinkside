#pragma once

#include <bit>
#include <cstdint>

namespace nhl::icing {

// The guest keeps its own synchronized forecasts. All distances are metres,
// all times are ticks relative to this update. No wall clock or host history.
enum class Decision { Stock, Pending, Wave, Icing };
constexpr uint32_t kRules = 0x83C85EE0;
constexpr uint32_t kPhase = kRules + 0x3D;
constexpr uint32_t kWorld = 0x83C1E89C;
constexpr uint32_t kGoalLine = 0x83C97D40;
constexpr uint32_t kPlayableHeightFeet = 0x83D095D8;
constexpr uint32_t kSkatingVtable = 0x822A3940;
constexpr uint32_t kForecastVtable = 0x822BD008;
constexpr uint32_t kPuckSamples = 150;
constexpr uint32_t kLastSkateSample = 59;
constexpr uint32_t kNever = 10000;
constexpr float kFoot = .3048f;
constexpr float kDotDistance = 20 * kFoot;

inline bool Valid(uint32_t p) { return p >= 0x10000 && p < 0xDFFF0000 && !(p & 3); }
inline float Square(float v) { return v * v; }

template <class Memory>
float Float(const Memory& mem, uint32_t address) {
  return std::bit_cast<float>(mem.Word(address));
}

// Follow the loose-puck samples from 835E1D00 through turns and board impacts.
// Use the skating model consumed by 835BC990. Momentum moves the centre of
// each reachable region. Its radius already accounts for making a pickup.
template <class Memory>
uint32_t Intercept(const Memory& mem, uint32_t path, uint32_t skate, float height, uint32_t best) {
  for (uint32_t t = 0; t < kPuckSamples && t <= best; ++t) {
    const uint32_t puck = path + 16 * t;
    const float y = Float(mem, puck + 4);
    if (!(y < height)) continue;
    const uint32_t i = t < kLastSkateSample ? t : kLastSkateSample;
    const uint32_t centre = skate + 16 * i;
    float radius = Float(mem, skate + 0x3C0 + 4 * i);
    if (t > i) radius += float(t - i) * Float(mem, skate + 0x5A0);
    const float distance2 = Square(Float(mem, puck) - Float(mem, centre)) +
                            Square(y - Float(mem, centre + 4)) +
                            Square(Float(mem, puck + 8) - Float(mem, centre + 8));
    if (radius > 0 && distance2 <= Square(radius)) return t;
  }
  return kNever;
}

struct Race {
  float x, z, goal;

  bool Ready(float player_x, float player_z) const {
    const float direction = z < 0 ? -1.f : 1.f;
    if (player_z * direction >= goal - kDotDistance) return true;
    // A rim that has come back up ice uses the same distance to the puck.
    return z * direction < goal &&
           Square(player_x - x) + Square(player_z - z) <= Square(kDotDistance);
  }
};

struct Leader {
  uint32_t tick = kNever;
  bool ready = false;
  bool eligible = false;
};

// If skating samples are unavailable, use the two selected guest pickup times
// with the same tie rule. Leave a missing or disabled race to the game.
template <class Memory>
Decision Compare(const Memory& mem, const Race& race, uint32_t attack, uint32_t ai,
                 uint32_t moves, float height) {
  Leader leaders[2];
  constexpr uint32_t kSlots = 7;
  for (uint32_t team = 0; team < 2; ++team) {
    Leader& leader = leaders[team];
    for (uint32_t slot = 0; slot < (moves ? kSlots : 1u); ++slot) {
      const uint32_t index = team * kSlots + slot;
      const uint32_t entry = moves ? ai + 0xF40 + 64 * index : mem.Word(ai + 8 + 4 * team);
      if (!Valid(entry) || !mem.Byte(entry + 0x34)) continue;
      const uint32_t player = mem.Word(entry + 4);
      if (!Valid(player) || mem.Byte(player + 0x30) != team || mem.Word(player + 0x28) == 1)
        continue;  // Goalies have a separate waiver.
      const uint32_t body = mem.Word(player + 0x20);
      if (!Valid(body)) continue;
      leader.eligible = true;

      const uint32_t native = mem.Word(entry + 0x30);
      uint32_t tick = native;
      if (moves) {
        const uint32_t skate = moves + 16 + index * 0x5E0;
        tick = Intercept(mem, ai + 0x30, skate, height, leader.tick);
        // Only the game's long-range estimate extends beyond the puck samples.
        if (tick == kNever && native >= kPuckSamples) tick = native;
      }
      if (tick >= kNever || tick > leader.tick) continue;
      const bool ready = race.Ready(Float(mem, body + 0x30), Float(mem, body + 0x38));
      // A faster teammate replaces the leader. Either of two co-leaders can
      // reach the dots first, regardless of which slot we encountered first.
      leader.ready = ready || (tick == leader.tick && leader.ready);
      leader.tick = tick;
    }
    if (!leader.eligible || (!moves && leader.tick == kNever)) return Decision::Stock;
  }
  if (leaders[0].tick == kNever && leaders[1].tick == kNever) return Decision::Stock;
  if (!leaders[0].ready && !leaders[1].ready) return Decision::Pending;
  return leaders[attack].tick < leaders[1 - attack].tick ? Decision::Wave : Decision::Icing;
}

template <class Memory>
Decision Decide(const Memory& mem) {
  const uint32_t attack = mem.Byte(kRules + 0x3C);
  if (attack > 1 || mem.Byte(kPhase) != 2) return Decision::Stock;

  const uint32_t world = mem.Word(kWorld);
  if (!Valid(world)) return Decision::Stock;
  const uint32_t manager = mem.Word(world + 0x1A8);
  if (!Valid(manager)) return Decision::Stock;
  const uint32_t ai = mem.Word(manager + 0x20);
  if (!Valid(ai) || mem.Word(ai) != kForecastVtable || mem.Byte(ai + 4)) return Decision::Stock;
  const Race race{Float(mem, ai + 0x30), Float(mem, ai + 0x38), Float(mem, kGoalLine)};
  // Reject uninitialized positions outside the rink, including NaNs.
  if (!(race.goal > 20 && race.goal < 35 && Square(race.z) < Square(34) &&
        Square(race.x) < Square(20)))
    return Decision::Stock;

  const float height = Float(mem, kPlayableHeightFeet) * kFoot;
  const uint32_t moves = mem.Word(manager + 0x1C);
  if (Valid(moves) && mem.Word(moves) == kSkatingVtable && !mem.Byte(moves + 4) && height > 0) {
    const Decision result = Compare(mem, race, attack, ai, moves, height);
    if (result != Decision::Stock) return result;
  }
  return Compare(mem, race, attack, ai, 0, height);
}

}  // namespace nhl::icing
