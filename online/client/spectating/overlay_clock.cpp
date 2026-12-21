// The countdown of an online overlay (the intermission's 30 s, a pause) on a copy that is still
// catching up. The game counts it on each copy's own clock from the moment its sim opens the
// overlay, and play goes on when every player's copy is ready: a joiner whose catch-up ran into
// an intermission 9 s late showed 30 beside the others' 21, and 8 when play went on (run w4p
// 2026-12-21). Such a copy counts from the relay's clock instead: the overlay opened on the tick
// its sim had reached, and the live tick says how long ago that was.
#include <algorithm>
#include <bit>
#include <cstdint>

#include <rex/chrono/clock.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"
#include "online/client/spectating/observer.h"

namespace {

constexpr uint32_t kElapsed = 112;  // the pause data's timer: s32 whole seconds, f32 the rest
constexpr double kMsPerTick = 1000.0 / 30;
constexpr uint32_t kLateTicks = 15;  // half a second: less than the countdown can show
bool g_late = false;                 // this countdown opened late
uint32_t g_opened = 0;               // the relay tick it opened on

}  // namespace

REX_EXTERN(__imp__sub_829EC9B8);

// Overlay update (r3 pause, r4 milliseconds since the last).
extern "C" REX_FUNC(sub_829EC9B8) {
  const uint32_t data = REX_LOAD_U32(ctx.r3.u32 + 4);
  if (nhl::observer::On() && data) {
    const double shown = 1000.0 * (int32_t(REX_LOAD_U32(data + kElapsed)) + std::bit_cast<float>(REX_LOAD_U32(data + kElapsed + 4)));
    const uint32_t live = nhl::observer::LiveTick();
    if (shown <= 0) {
      const uint32_t behind = nhl::observer::BehindTicks();
      g_late = behind > kLateTicks && live > behind;
      g_opened = live - behind;
      if (g_late) REXLOG_INFO("[observer] overlay opened {} ticks late: its countdown follows the live game", behind);
    }
    // Never slower than its own clock, which runs a little fast on every copy, except while the
    // catch-up speeds that clock up.
    const double due = std::clamp((live - g_opened) * kMsPerTick - shown, 0.0, 60000.0);
    const bool fast = rex::chrono::Clock::guest_time_scalar() > 2;
    if (g_late) ctx.r4.u64 = fast ? uint32_t(due) : std::max(ctx.r4.u32, uint32_t(due));
  }
  __imp__sub_829EC9B8(ctx, base);
}
