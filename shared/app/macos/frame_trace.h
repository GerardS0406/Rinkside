#pragma once

#include <atomic>
#include <cstdlib>

namespace nhl::mac::frame_trace {
inline bool Enabled() {
  static const bool enabled = [] {
    const char* value = std::getenv("RINKSIDE_FRAME_TIMES");
    return value && value[0] == '1' && !value[1];
  }();
  return enabled;
}

// Only the simulation thread reads guest state. The swap hook samples its
// latest classification without synchronizing the two threads.
inline std::atomic<bool> live_play{false};
}  // namespace nhl::mac::frame_trace
