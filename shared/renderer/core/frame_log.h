// Frame times of the running game, whichever renderer draws it: the [nhl-vk-fps] line once a second, long frames as they
// happen, NHL_FRAME_CSV, and the numbers of the F1 menu. Used on the command processor's thread only.
#pragma once

#include <chrono>
#include <cstdint>
#include <vector>

namespace nhl::graphics {

class FrameLog {
 public:
  // Once per game frame, after it was handed over. True when a second is over and its line was written.
  bool Add(std::chrono::steady_clock::time_point now, uint32_t draws);
  uint64_t frames() const { return frames_; }

 private:
  bool started_ = false;
  uint64_t frames_ = 0, window_draws_ = 0;
  uint32_t last_draws_ = 0;
  std::chrono::steady_clock::time_point window_start_{}, last_{};
  std::vector<float> times_;  // Of the current second.
  double thread_ms_ = 0, process_ms_ = 0;
};

// Counts a game frame that is about to be handed to the presenter, and returns its number (see VkSwapCount).
uint64_t CountSwap();

}  // namespace nhl::graphics
