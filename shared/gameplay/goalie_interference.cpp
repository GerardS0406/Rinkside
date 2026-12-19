// Goalie interference is penalized only if the offender's team scores, for humans as for CPU players.
//
// The game can hold a goalie interference (penalty type 13) as a potential penalty: sub_8331B1B0 posts
// GameEvent::PotentialPenalty, its caller sub_83485BD0 calls nothing, and sub_83310E68 calls the penalty when a goal
// follows. It held every CPU offender's (tunable gPotentialPenaltiesAlwaysCPU, read as offender byte +556 >= 128) but
// a human's only in a few puck-control cases, so a goalie who bumped a human skater got that skater a penalty with no
// goal. shared/gameplay/goalie_interference.gen.cpp (tools/codegen/goalie_interference_gen.py) holds every type 13
// call. Same code on every copy, so online games stay in step.

#include <cstdint>

#include <rex/logging.h>

#include "generated/default/nhllegacy_init.h"

// Called from sub_8331B1B0 for a type 13 call; `stock` is the game's own answer. Answers 1: held.
extern "C" uint32_t nhl_goalie_interference_hold(uint8_t* base, uint32_t offender, uint32_t stock) {
  const bool cpu = REX_LOAD_U8(offender + 556) >= 128;
  const int team = int8_t(REX_LOAD_U8(offender + 57));
  REXLOG_INFO("[goalie interference] team {} {} offender: held until a goal (game: {})", team, cpu ? "CPU" : "human",
              stock ? "held" : "penalty now");
  return 1;
}
