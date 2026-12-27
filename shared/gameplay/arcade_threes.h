#pragma once

#include <cstdint>
#include <vector>

struct PPCContext;

namespace nhl::arcade {
bool ResizeVenue(std::vector<uint8_t>& bytes, bool ice);
void ResolveBoardContact(PPCContext& ctx, uint8_t* base);
bool Restart(PPCContext& ctx, uint8_t* base);
void Goal(uint8_t* base, uint32_t scorer);
void Penalty(PPCContext& ctx, uint8_t* base);
}  // namespace nhl::arcade
