// Native Metal counterpart of shared/performance/frame_pacing.cpp.
#include <chrono>
#include <cstdlib>
#include <thread>

#include "generated/default/nhllegacy_init.h"
#include <rex/hook.h>
#include <rex/logging.h>
#include "online/client/network/online.h"

namespace {
int OfflineCap() {
  static const int cap = [] {
    const char* option = std::getenv("RINKSIDE_FPS_CAP");
    if (!option || nhl::online::Enabled() || std::getenv("NHL_NETPLAY")) return 0;
    const long fps = std::strtol(option, nullptr, 10);
    return fps == -1 || (fps >= 30 && fps <= 240) ? int(fps) : 0;
  }();
  return cap;
}
}  // namespace

// As on PC, Uncapped leaves gameplay alone and limits menus to about 143 fps
// (7 ticks of the fast 1000 Hz guest clock). Preserve all other descriptor bits.
REX_EXTERN(__imp__sub_827F0D88);
REX_HOOK_RAW(sub_827F0D88) {
  constexpr uint32_t kIntervalMask = 0xF00;
  const uint32_t descriptor = ctx.r3.u32;
  if (OfflineCap() == -1 && ((descriptor & kIntervalMask) >> 8) > 1) {
    ctx.r3.u64 = (descriptor & ~kIntervalMask) | (7u << 8);
  }
  __imp__sub_827F0D88(ctx, base);
}

// Pace on the game thread at the same D3D Swap as the PC client. Waiting
// inside VdSwap instead blocks the GPU worker and can make audio stutter.
REX_EXTERN(__imp__sub_827F0F38);
REX_HOOK_RAW(sub_827F0F38) {
  using Clock = std::chrono::steady_clock;
  static const auto period = [] {
    const int fps = OfflineCap();
    if (fps <= 0)
      return std::chrono::nanoseconds::zero();
    REXLOG_INFO("[macOS] Offline frame cap {} fps", fps);
    return std::chrono::nanoseconds(1'000'000'000 / fps);
  }();
  if (period.count()) {
    thread_local Clock::time_point slot{};
    const auto now = Clock::now();
    if (now - slot > period) {
      slot = now;
    } else {
      slot += period;
      std::this_thread::sleep_until(slot);
    }
  }
  __imp__sub_827F0F38(ctx, base);
}

// As on PC, give the GPU worker a chance to catch up when D3D polls a
// pending fence. The guest's delay instructions compile away on this host.
// Preserve the original status and never delay a successful check.
REX_EXTERN(__imp__sub_827E2BC8);
REX_HOOK_RAW(sub_827E2BC8) {
  __imp__sub_827E2BC8(ctx, base);
  using Clock = std::chrono::steady_clock;
  thread_local Clock::time_point waiting_since{};
  if (!ctx.r3.u32) {
    waiting_since = {};
    return;
  }
  static const bool sleep_on = [] {
    const char* value = std::getenv("NHL_GPU_POLL_SLEEP");
    return !value || *value != '0';
  }();
  if (!sleep_on) return;

  const auto now = Clock::now();
  if (waiting_since == Clock::time_point{}) waiting_since = now;
  if (now - waiting_since >= std::chrono::microseconds(50)) {
    std::this_thread::sleep_for(std::chrono::microseconds(100));
  }
}
