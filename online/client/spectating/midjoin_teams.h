// The match's teams and jerseys, for copies that start from a checkpoint (midjoin_teams.cpp).
#pragma once

#include <array>
#include <cstdint>

struct PPCContext;

namespace nhl::midjoin {

struct MatchTeams {
  bool set = false;
  std::array<uint32_t, 2> team{}, uniform{};  // by side: home 0, away 1
};
// ION_GameSetup.SetTeam ran (its hook, team_source_guards.cpp).
void NoteTeam(uint32_t side, uint32_t team);
// A player's copy, as its match setup starts: what the side select screen set.
void NoteMatchTeams(PPCContext& ctx, uint8_t* base);
MatchTeams TeamsOfMatch();
// A copy that starts from the checkpoint, at the same point.
void TakeMatchTeams(PPCContext& ctx, uint8_t* base, const MatchTeams& teams);

}  // namespace nhl::midjoin
