#pragma once

#include <cstdint>
#include <vector>

struct PPCContext;

namespace nhl::arcade {
// Metres. The decal and venue must use the same physical dimensions.
inline constexpr float kWidth = 22.86f, kLength = 51.816f;
inline constexpr float kLogoSize = 10.44f;

void BeginMatch(uint8_t* base);
bool UsePlayerBoards();
bool ResizePlayerBoards(std::vector<uint8_t>& bytes);
bool ResizeVenue(std::vector<uint8_t>& bytes, bool ice);
void LimitRestartMotion(PPCContext& ctx, uint8_t* base);
bool HoldingFormation(uint8_t* base);
bool Restart(PPCContext& ctx, uint8_t* base);
void Goal(uint8_t* base, uint32_t scorer);
void Penalty(PPCContext& ctx, uint8_t* base);
}  // namespace nhl::arcade
