// GM Connected > join a league > Team Select: a team's panel loads soon after the last LT/RT
// (documentation/online/gm-connected.md, 1.16).
//
// The screen's action handler sub_831AAEA8(r3 = view, r4 = action) answers a scroll (39 / 40) by showing dashes,
// setting "load pending" (view+117) and starting a 200 ms timer (0x831AAFB4) in the league menus' timer list; a new
// scroll restarts it, and the timer loads the team (sub_831FA510). While the load is pending, A (7) does nothing. The
// frontend update sub_8299B4A8 counts those timers down by its own stopwatch, which it restarts in the middle of the
// same frame (0x8299B514, read at 0x8299B624): only the work between the two counts, in whole ms, 0 in most frames of a
// fast PC. So the 200 ms took 10 to 16 s.
//
// This screen's timer gets a deadline on the real clock here. A press of A while a load is pending makes it due, and
// the same frame's update loads the team where it always does; A works from the next press. The list's other timers
// (four other league screens) keep the game's count. A new league's Team Select (view+132 = 0) has no timer. All of
// it runs on the thread that runs the frontend update.

#include <chrono>
#include <cstdint>

#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"

namespace {
constexpr uint32_t kTimerVtable = 0x82175414;  // Team Select's timer handler, at view+112 (callback sub_831A4FF0)
constexpr uint32_t kHandlerInView = 112;
constexpr uint32_t kEntrySize = 16;  // i64 ms left, u32 event, u32 handler
constexpr uint32_t kActionSelect = 7;
constexpr std::chrono::milliseconds kDelay{500};

using Clock = std::chrono::steady_clock;
Clock::time_point g_scrolled, g_due;  // set whenever the timer starts, so never older than the entry in the list

bool IsTeamSelect(uint8_t* base, uint32_t entry) {
  const uint32_t handler = REX_LOAD_U32(entry + 12);
  return handler && REX_LOAD_U32(handler) == kTimerVtable;
}
}  // namespace

// Starts or restarts a timer: r3 = the list, r4 = the entry to copy.
REX_EXTERN(__imp__sub_82BEB4C0);
extern "C" REX_FUNC(sub_82BEB4C0) {
  if (IsTeamSelect(base, ctx.r4.u32)) {
    g_scrolled = Clock::now();
    g_due = g_scrolled + kDelay;
  }
  __imp__sub_82BEB4C0(ctx, base);
}

// Counts the timers down and runs the due ones: r3 = the list (first, end), r4 = ms to take off. The entry's time is
// set before the walk, because a timer that runs is erased and moves the rest.
REX_EXTERN(__imp__sub_82BEA798);
extern "C" REX_FUNC(sub_82BEA798) {
  const uint32_t end = REX_LOAD_U32(ctx.r3.u32 + 4);
  for (uint32_t entry = REX_LOAD_U32(ctx.r3.u32); entry != end; entry += kEntrySize) {
    if (!IsTeamSelect(base, entry)) continue;
    const auto now = Clock::now();
    const bool due = now >= g_due;
    REX_STORE_U64(entry, ctx.r4.u64 + (due ? 0 : 1));  // the walk takes r4 off: 0 left runs it, 1 waits
    if (due)
      REXLOG_INFO("[gmc] team select: loading team {} of the list, {} ms after the last scroll",
                  REX_LOAD_U32(REX_LOAD_U32(entry + 12) - kHandlerInView + 128),
                  std::chrono::duration_cast<std::chrono::milliseconds>(now - g_scrolled).count());
  }
  __imp__sub_82BEA798(ctx, base);
}

REX_EXTERN(__imp__sub_831AAEA8);
extern "C" REX_FUNC(sub_831AAEA8) {
  const uint32_t view = ctx.r3.u32;
  if (ctx.r4.u32 == kActionSelect && REX_LOAD_U32(view + 132) && REX_LOAD_U8(view + 117)) g_due = Clock::now();
  __imp__sub_831AAEA8(ctx, base);
}
