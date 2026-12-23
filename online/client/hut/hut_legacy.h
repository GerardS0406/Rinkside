#pragma once

#include <cstdint>

// Legacy cards play with the shipped game's ratings (hut_legacy.cpp).
namespace nhl::hut {

// Held by the team builder's hook (sub_82F82668, hut_boosts.cpp) while it runs on `entries`.
struct LegacyBuild {
  LegacyBuild(uint8_t* base, uint32_t entries);
  ~LegacyBuild();
};

}  // namespace nhl::hut
