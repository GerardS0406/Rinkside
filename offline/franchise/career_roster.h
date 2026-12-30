#pragma once
#include <cstdint>

struct PPCContext;
namespace nhl::career {
void NewLeague();
void BeforeLeagueLoad(PPCContext& ctx, uint8_t* base);
}
