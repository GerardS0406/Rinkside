#pragma once

#include <cstdint>
#include <vector>

struct PPCContext;

namespace nhl::arcade {
bool NarrowRink(std::vector<uint8_t>& bytes, bool ice);
bool Restart(PPCContext& ctx, uint8_t* base);
void Goal(uint8_t* base, uint32_t scorer);
void Penalty(PPCContext& ctx, uint8_t* base);
}  // namespace nhl::arcade
