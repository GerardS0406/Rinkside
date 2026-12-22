// The calling guest thread is inside a sim pass (sub_828ADFD8, online/client/netplay/sim_sync_jobs.cpp).
#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <cstring>

bool InSimPass();

// Live play versus stoppage, read at the end of an A tick (after AI0's SITCOM update).
// SITCOM state: SitcomData 0x83C1D220 +0, u32, index into the table at 0x83AA5B20 where 4 is
// GAME_ON (entered at the puck drop by sub_83323B10, left at a whistle by sub_83326280).
// Sub-state: the current game *0x83BFE998 +0x2C, 1 = play (physics only steps in 1).
struct PlayState {
  uint32_t sitcom, substate;
  bool live() const { return sitcom == 4 && substate == 1; }
};
inline PlayState ReadPlayState(const uint8_t* base) {
  auto u32 = [base](uint32_t a) {
    uint32_t v;
    std::memcpy(&v, base + a, 4);
    return std::byteswap(v);
  };
  const uint32_t game = u32(0x83BFE998);
  return {u32(0x83C1D220), game ? u32(game + 0x2C) : ~0u};
}

// AI0's update (sub_8340A670, hooked in online/client/netplay/sim_sync_jobs.cpp) ran an A tick. The tick
// clock (online/client/netplay/det_clock.cpp) starts on the first one after a match load.
void OnATick();
struct PPCContext;
// After AI0's update: NHL_3V3_TRACE's on-ice snapshots (shared/gameplay/overtime.cpp).
void OvertimeAfterATick(PPCContext& ctx, uint8_t* base);
// shared/gameplay/overtime.cpp: a team short a skater takes a human who joined mid-match into its lines.
void LinesForNewHuman(PPCContext& ctx, uint8_t* base, int team);

// Online matches: the main RNG re-seeded at every A tick from shared values (online/client/netplay/sim_rng.cpp).
namespace nhl::det {
void SimRngStartMatch();   // the netcode's StartMatch, every copy
void ScriptClockMatchStart();  // StartMatch's input queue install: script time from index 0 (det_clock.cpp)
void SimRngBeforeATick();  // start of an A tick (AI0's Module::Update)
// The main RNG as the copies agree on it at a faceoff: the A ticks counted since StartMatch, which
// seed every later tick, and the generator's words. A tick count of 0: not running.
struct SimRngState {
  uint32_t ticks = 0;
  std::array<uint32_t, 6> words{};
};
SimRngState SimRngNow(const uint8_t* base);
void SimRngTake(uint8_t* base, const SimRngState& state);
}  // namespace nhl::det
