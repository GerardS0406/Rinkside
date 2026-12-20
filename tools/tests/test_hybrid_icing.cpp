// Controlled guest forecasts for races that are hard to stage with a controller.
// From the repo root in a VS developer prompt, see documentation/game/simulation-and-netplay.md.
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>

#include "shared/gameplay/hybrid_icing.h"

namespace {
using nhl::icing::Decision;
constexpr uint32_t kRules = 0x83C85EE0, kAI = 0xA0000000, kMoves = 0xA0100000;
constexpr uint32_t kManager = 0xAAA10000;
int checks = 0;

struct Fixture {
  std::unordered_map<uint32_t, uint8_t> bytes;
  uint8_t Byte(uint32_t a) const {
    auto it = bytes.find(a);
    return it == bytes.end() ? 0 : it->second;
  }
  uint32_t Word(uint32_t a) const {
    return (uint32_t(Byte(a)) << 24) | (Byte(a + 1) << 16) | (Byte(a + 2) << 8) | Byte(a + 3);
  }
  void Put(uint32_t a, uint32_t v) {
    for (int i = 0; i < 4; ++i) bytes[a + i] = uint8_t(v >> (24 - i * 8));
  }
  void Float(uint32_t a, float v) { Put(a, std::bit_cast<uint32_t>(v)); }

  explicit Fixture(uint8_t attack = 0) {
    bytes[kRules + 60] = attack;
    bytes[kRules + 61] = 2;
    Float(0x83C97D40, 27.1526f);
    Float(0x83D095D8, 1);
    Put(0x83C1E89C, 0xAAA00000);
    Put(0xAAA001A8, kManager);
    Put(kManager + 28, kMoves);
    Put(kManager + 32, kAI);
    Put(kAI, 0x822BD008);
    Put(kMoves, 0x822A3940);
    for (int t = 0; t < 150; ++t) Puck(t, 0, 0, 28);
  }

  void Puck(int t, float x, float y, float z) {
    uint32_t a = kAI + 48 + 16 * t;
    Float(a, x);
    Float(a + 4, y);
    Float(a + 8, z);
  }

  uint32_t Racer(uint32_t slot, float x, float z, float vz, float speed = 0) {
    uint32_t player = 0xA0200000 + slot * 4096, entry = kAI + 0xF40 + slot * 64;
    Put(entry + 4, player);
    Put(entry + 48, 42);
    bytes[entry + 52] = 1;
    Put(player + 32, player + 256);
    bytes[player + 48] = uint8_t(slot / 7);
    Float(player + 304, x);
    Float(player + 312, z);
    uint32_t skate = kMoves + 16 + slot * 0x5E0;
    for (int t = 0; t < 60; ++t) {
      Float(skate + 16 * t, x);
      Float(skate + 16 * t + 8, z + vz * t);
      Float(skate + 960 + 4 * t, 1);
    }
    Float(skate + 1440, speed);
    return entry;
  }

  void Check(const char* label, Decision expected) const {
    auto actual = nhl::icing::Decide(*this);
    if (actual != expected) {
      std::fprintf(stderr, "FAIL %s (case %d, expected %d, got %d)\n", label, checks + 1,
                   int(expected), int(actual));
      std::exit(1);
    }
    ++checks;
  }
};
}  // namespace

int main() {
  using enum Decision;
  for (uint8_t team = 0; team < 2; ++team) {
    for (float end : {-1.f, 1.f}) {
      for (float x : {-6.f, 6.f}) {
        Fixture f(team);
        for (int t = 0; t < 150; ++t) f.Puck(t, x, 0, end * 28);
        uint32_t a = team * 7 + 1, d = (1 - team) * 7 + 1;
        f.Racer(d, x, end * 22, end * .2f);
        f.Racer(a, x, end * 21, end * .3f);
        f.Check("faster trailer 20 vs 25", Wave);
        f.Racer(a, x, end * 21, end * .25f);
        f.Check("one tick earlier", Wave);
        f.Racer(a, x, end * 22, end * .2f);
        f.Check("exact tie", Icing);
        f.Racer(a, x, end * 24, -end * .3f);
        f.Check("moving away", Icing);
        f.Racer(a + 5, x, end * 23, end * .25f);
        f.Check("sixth skater", Wave);
        auto goalie = f.Racer(d - 1, x, end * 27, 0);
        f.Put(f.Word(goalie + 4) + 40, 1);
        f.Check("goalie excluded", Wave);
        auto extra = f.Racer(d + 1, x, end * 26, end * .3f);
        f.Check("another defender wins", Icing);
        f.bytes[extra + 52] = 0;
        f.Check("inactive defender", Wave);
      }
    }
  }

  Fixture path;
  path.Racer(1, 5, 23, .2f);
  path.Racer(8, -5, 23, .2f);
  for (float wing : {-1.f, 1.f}) {
    for (int t = 0; t < 150; ++t) path.Puck(t, wing * std::min(5.f, t * .3f), 0, 28);
    path.Check("lateral motion", wing > 0 ? Wave : Icing);
  }
  for (int t = 0; t < 150; ++t) path.Puck(t, std::max(-5.f, 5.f - t * .5f), 0, 28);
  path.Check("changes corners", Icing);

  Fixture high;
  high.Racer(1, 0, 26, .3f);
  high.Racer(8, 0, 24, .25f);
  high.Check("playable", Wave);
  for (int t = 0; t < 12; ++t) high.Puck(t, 0, 1, 28);
  high.Check("overhead until defender arrives", Icing);

  Fixture dots;
  dots.Racer(1, 0, 20, .35f);
  dots.Racer(8, 0, 20, .25f);
  dots.Racer(2, 0, 22, .1f);
  dots.Check("slower teammate across dots", Pending);
  dots.Racer(2, 0, 22, .25f);
  dots.Check("co-leader across dots", Wave);
  dots.Racer(2, 0, 21.0566f, .35f);
  dots.Check("at dots", Wave);
  Fixture rim;
  rim.Racer(1, 0, 16, -.1f);
  rim.Racer(8, 0, 15, -.1f);
  for (int t = 0; t < 150; ++t) rim.Puck(t, 0, 0, 19 - .15f * t);
  rim.Check("returning rim", Wave);

  Fixture chase;
  auto a = chase.Racer(1, 0, 22, 0, .18f);
  chase.Check("missing defense", Stock);
  auto d = chase.Racer(8, 0, 23, 0, .06f);
  chase.Check("speed after tick 59", Wave);
  chase.Racer(1, 0, 22, 0);
  chase.Racer(8, 0, 23, 0);
  chase.Check("no intercept", Stock);
  chase.Put(a + 48, 150);
  chase.Put(d + 48, 151);
  chase.Check("beyond puck samples", Wave);
  chase.bytes[kMoves + 4] = 1;
  chase.Check("no selected pair", Stock);
  chase.Put(kAI + 8, a);
  chase.Put(kAI + 12, d);
  chase.Put(d + 48, 25);
  for (int lead = -1; lead <= 7; ++lead) {
    chase.Put(a + 48, 25 - lead);
    chase.Check("selected pair fallback", lead > 0 ? Wave : Icing);
  }
  chase.bytes[kAI + 4] = 1;
  chase.Check("disabled puck forecast", Stock);
  chase.bytes[kAI + 4] = 0;
  chase.bytes[kRules + 61] = 1;
  chase.Check("before confirmation", Stock);
  chase.bytes[kRules + 61] = 2;
  chase.bytes[kRules + 60] = 2;
  chase.Check("bad team", Stock);
  chase.bytes[kRules + 60] = 0;
  chase.Put(kManager + 32, 3);
  chase.Check("invalid forecast address", Stock);
  std::printf("PASS %d hybrid icing checks\n", checks);
}
