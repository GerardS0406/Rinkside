// The two teams of a match, for a copy that starts from the players' checkpoint.
//
// A player's copy loads both teams' data from the picks on its side select screen: as the game starts, the
// screen sets each side's team and jersey (ION_GameSetup.SetTeam / SetUniform). A mid-match joiner or a
// spectator never has that screen, so it played with whatever two teams its copy had last: other names,
// logos, jerseys and CPU players than the players saw, and other ratings, which took it out of step. The
// checkpoint now names the teams and jerseys, and a starting copy sets them the same way before its match setup
// (sub_83216400) reads the team data.
#include "online/client/spectating/midjoin_teams.h"

#include <atomic>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"
#include "shared/runtime/guest_call.h"

namespace nhl::midjoin {
namespace {

constexpr uint32_t kGameSetup = 0x83D94190;  // u32: ION_GameSetup's service
constexpr uint32_t kSetTeam = 16, kSetUniform = 24;  // its virtuals (side, id)

std::array<std::atomic<uint32_t>, 2> g_team{}, g_uniform{};  // by side: the last SetTeam, SetUniform
MatchTeams g_teams;                             // this match's (game thread)

PPCContext Frame(PPCContext& ctx, uint8_t* base) {
  PPCContext c = ctx;
  c.r1.u64 = (ctx.r1.u32 - 0x200) & ~0xFu;
  REX_STORE_U32(c.r1.u32, ctx.r1.u32);
  return c;
}

}  // namespace

void NoteTeam(uint32_t side, uint32_t team) {
  if (side < 2) g_team[side] = team;
}

// The service's own getters are no use here: GetUniform still answers the team's default jersey when the
// captain picked another (run arr: 1806 for a match in 1807).
void NoteMatchTeams() {
  for (uint32_t side = 0; side < 2; ++side) {
    g_teams.team[side] = g_team[side];
    g_teams.uniform[side] = g_uniform[side];
  }
  g_teams.set = true;
  REXLOG_INFO("[teams] this match: {} in jersey {} at {} in jersey {}", g_teams.team[1], g_teams.uniform[1],
              g_teams.team[0], g_teams.uniform[0]);
}

MatchTeams TeamsOfMatch() { return g_teams; }

void TakeMatchTeams(PPCContext& ctx, uint8_t* base, const MatchTeams& teams) {
  const uint32_t setup = REX_LOAD_U32(kGameSetup);
  if (!teams.set || !setup) {
    REXLOG_WARN("[teams] the checkpoint does not name the match's teams: this copy keeps the two it has");
    return;
  }
  PPCContext c = Frame(ctx, base);
  for (uint32_t side = 0; side < 2; ++side) {
    nhl::guest::VCall(c, base, setup, kSetTeam, side, teams.team[side]);
    nhl::guest::VCall(c, base, setup, kSetUniform, side, teams.uniform[side]);
  }
  REXLOG_INFO("[teams] from the players: {} in jersey {} at {} in jersey {}", teams.team[1], teams.uniform[1],
              teams.team[0], teams.uniform[0]);
  g_teams = teams;
}

}  // namespace nhl::midjoin

// ION_GameSetup.SetUniform (r4 side, r5 jersey id).
REX_EXTERN(__imp__sub_82ACEED8);
extern "C" REX_FUNC(sub_82ACEED8) {
  if (ctx.r4.u32 < 2) nhl::midjoin::g_uniform[ctx.r4.u32] = ctx.r5.u32;
  __imp__sub_82ACEED8(ctx, base);
}
