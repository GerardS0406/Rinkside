// Whether the player played a match or was away from the controller (the AFK signs in hut_coins.cpp).
#pragma once

#include <cstdint>

namespace nhl::hut_coins {

inline constexpr uint32_t kMinActions = 30;  // pad_activity: a press or push unlike the one before
inline constexpr float kMaxRepeated = 0.5f;  // pad_activity Repeated: a loop's share is near 1

struct Activity {
  int passes = 0, shots = 0;  // the user's team
  uint32_t actions = 0;
  float repeated = 0;
  bool macro = false, afk = false;
};
// `from`: pad_activity::Count() at the match's start.
Activity MatchActivity(uint8_t* base, bool home, uint32_t from);

}  // namespace nhl::hut_coins
