// Counts what the player does with a controller (shared/input/pad_activity.h).
#include "shared/input/pad_activity.h"

#include <atomic>
#include <cmath>

namespace nhl::pad_activity {
namespace {

std::atomic<uint32_t> g_count{0};
std::atomic<uint32_t> g_last[4]{};  // each pad's last state, packed: buttons, triggers, stick directions
std::atomic<uint32_t> g_counted[4]{};  // the last state that was an action

// 0 near the middle, else 1-4: right, up, left, down. Four wide directions, so a stick resting at a
// slant or a worn one that trembles does not count again and again.
uint32_t Direction(int16_t x, int16_t y) {
  const int ax = std::abs(int(x)), ay = std::abs(int(y));
  if (ax < 20000 && ay < 20000) return 0;
  if (ax >= ay) return x > 0 ? 1 : 3;
  return y > 0 ? 2 : 4;
}

}  // namespace

void Sample(uint32_t pad, uint16_t buttons, uint8_t lt, uint8_t rt, int16_t lx, int16_t ly, int16_t rx, int16_t ry) {
  if (pad >= 4) return;
  const uint32_t now = uint32_t(buttons) | (lt > 128 ? 1u << 16 : 0) | (rt > 128 ? 1u << 17 : 0) |
                       Direction(lx, ly) << 18 | Direction(rx, ry) << 21;
  const uint32_t was = g_last[pad].exchange(now, std::memory_order_relaxed);
  if (now == was) return;
  const uint32_t pressed = (now & 0x3FFFF) & ~(was & 0x3FFFF);
  const auto stick = [&](int shift) { const uint32_t d = now >> shift & 7; return d && d != (was >> shift & 7); };
  if (!pressed && !stick(18) && !stick(21)) return;
  if (g_counted[pad].exchange(now, std::memory_order_relaxed) != now) g_count.fetch_add(1, std::memory_order_relaxed);
}

uint32_t Count() { return g_count.load(std::memory_order_relaxed); }

}  // namespace nhl::pad_activity
