// A mid-match joiner's own player: his EASHL build, ratings and look, in place of the CPU skater he
// takes over (documentation/online/mid-match-join.md, "The joiner's own player"; midjoin_pro.cpp).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct PPCContext;

namespace nhl::midjoin {

// CreatedPlayer's player as the lobby's packets carry it (sub_83216E30).
constexpr size_t kProSize = 556;

// One player put in during the match: team, roster index in it, and the player.
struct SeatedPro {
  uint8_t team = 0, roster = 0;
  std::vector<uint8_t> player;
  bool operator==(const SeatedPro&) const = default;
};

// This copy's own player for lineup entry `entry` (C, RW, LW, RD, LD, G), from its signed-in
// profile; empty when it has none for it. Sim thread.
std::vector<uint8_t> OwnPro(PPCContext& ctx, uint8_t* base, uint32_t entry);
// The player `join` ("<team>:<lineup entry>:<gamertag>") brings, ahead of the hand-over. Any thread.
void KeepPro(const std::string& join, std::vector<uint8_t> player);
// The hand-over: his player becomes the position's first-line skater. Sim thread, same record on
// every copy.
void SeatPro(PPCContext& ctx, uint8_t* base, const std::string& join, uint32_t team, uint32_t entry);
// The players seated so far this match, for the faceoff checkpoint, by team and roster index.
std::vector<SeatedPro> SeatedPros();
// The checkpoint's: seats those this copy has not, or has differently.
void AgreePros(PPCContext& ctx, uint8_t* base, const std::vector<SeatedPro>& pros);
void ResetPros();

}  // namespace nhl::midjoin
