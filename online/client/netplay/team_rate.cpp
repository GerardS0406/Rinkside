// Team matches of 9 to 12 players: controls sent 30 times a second, as in smaller matches
// (on by default, NHL_TEAM_FULL_RATE=0 off; documentation/online/client-online.md 7.3).
//
// sub_83211348 decides when this copy samples and sends its next input. Once per match it
// compares the player count with 8 (byte +0x21, latched by +0x20): up to 8 players it asks the
// send clock (InputCheck sub_82583C78, one input every 32 ms), above that it uses a timer of
// 66 ms instead. The relay runs 30 rounds a second whatever the player count, so in a big match
// every second round repeated each player's last input: production 2026-12-22 to 24, 41 matches,
// 75 of 150 rounds in every 5 s, for everyone in the match until it ended.
//
// Clearing the choice right after it is made leaves the send clock in charge. Only what this
// copy sends changes, not the wire format or what the relay hands out, so it is not Sim: copies
// with and without it share a match, and each player gains for their own controls. Matches that
// grew past 8 after the start already ran this way (5 of them in the same days, up to 11 players).

#include <cstdint>
#include <cstdlib>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"

REX_EXTERN(__imp__sub_83211348);

namespace {

constexpr uint32_t kChosen = 0x20;     // the player count was compared
constexpr uint32_t kSlowTimer = 0x21;  // more than 8 players: the 66 ms timer

bool FullRate() {
  static const bool on = [] {
    const char* v = std::getenv("NHL_TEAM_FULL_RATE");
    return !(v && v[0] == '0');
  }();
  return on;
}

}  // namespace

// sub_83211348(transport): 1 when an input is due.
extern "C" REX_FUNC(sub_83211348) {
  const uint32_t transport = ctx.r3.u32;
  __imp__sub_83211348(ctx, base);
  // The call that chose the timer only started it (0 ms gone, not due), so nothing was sent yet.
  if (!FullRate() || !REX_LOAD_U8(transport + kChosen) || !REX_LOAD_U8(transport + kSlowTimer)) return;
  REX_STORE_U8(transport + kSlowTimer, 0);
  REXLOG_INFO("[team-rate] more than 8 players: inputs at the full rate instead of every 66 ms");
}
