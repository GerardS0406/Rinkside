#pragma once

#include <cstdint>

struct PPCContext;

namespace nhl::team_play {
bool TeamPlayLines();
// The roster player a mid-match joiner at a lineup entry (C, RW, LW, RD, LD, G) plays as from the next whistle, `held`
// the one he has now.
uint32_t PositionPlayer(uint32_t entry, uint32_t held);
// Called after each simulation A tick, before the ice trace.
void UpdateLines(PPCContext& ctx, uint8_t* base);
}  // namespace nhl::team_play
