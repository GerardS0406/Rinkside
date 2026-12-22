// An event's listener that wants the menus, while the menus want to post an event.
//
// The game's event dispatcher (sub_82756448) calls its listeners holding its own lock. One of them, on the sim thread,
// hides an overlay through the menus' script engine (sub_82481620, lock 0x83D95390). The menu thread runs scripts
// holding that lock, and a script can post an event. Both at once waited for each other for good: no more frames, the
// player's game had to be killed (rig run fx1 2026-12-22, a player leaving by the pause menu as play stopped).
//
// Inside the dispatcher the script engine is asked for, not waited for: after a quarter of a second without it the
// call into the menus is left out and the dispatcher goes on, which lets the menu thread go on too. Presentation only.

#include <chrono>
#include <cstdint>
#include <thread>

#include <rex/hook.h>
#include <rex/logging.h>

#include "generated/default/nhllegacy_init.h"

REX_EXTERN(__imp__sub_82756448);
REX_EXTERN(__imp__sub_82481620);
REX_EXTERN(__imp__RtlTryEnterCriticalSection);
REX_EXTERN(__imp__RtlLeaveCriticalSection);

namespace {

constexpr uint32_t kMenuLock = 0x83D95390;
constexpr auto kLongest = std::chrono::milliseconds(250);
thread_local int t_posting = 0;

uint32_t LockCall(PPCContext& outer, uint8_t* base, void (*call)(PPCContext&, uint8_t*)) {
  PPCContext c = outer;
  c.r1.u64 = (outer.r1.u32 - 0x100) & ~0xFu;
  c.r3.u64 = kMenuLock;
  call(c, base);
  return c.r3.u32;
}

}  // namespace

extern "C" REX_FUNC(sub_82756448) {
  ++t_posting;
  __imp__sub_82756448(ctx, base);
  --t_posting;
}

extern "C" REX_FUNC(sub_82481620) {
  if (!t_posting) return __imp__sub_82481620(ctx, base);
  const auto since = std::chrono::steady_clock::now();
  while (!LockCall(ctx, base, __imp__RtlTryEnterCriticalSection)) {
    if (std::chrono::steady_clock::now() - since > kLongest) {
      REXLOG_WARN("[menu-lock] an event's listener (lr {:08X}) could not reach the menus: left out", uint32_t(ctx.lr));
      ctx.r3.u64 = 0;
      return;
    }
    std::this_thread::sleep_for(std::chrono::microseconds(500));
  }
  __imp__sub_82481620(ctx, base);  // takes it once more
  LockCall(ctx, base, __imp__RtlLeaveCriticalSection);
}
