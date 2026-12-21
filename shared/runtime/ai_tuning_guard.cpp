// The match load copies tuning values into each player's AI object (sub_8332AF40, 41 of them, called from
// sub_83403AE8). Twice in production (2026-12-14 log review) and once on the rig (a joiner loading, run m1
// 2026-12-21) one object held floats (0.9) where its pointers belong, and the store went to an unmapped
// address. What overwrites the object is not known: its words are logged and that object is skipped.
#include <atomic>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"

namespace {
// Guest heaps lie in here; every healthy load had A9xxxxxx (+64) and BFxxxxxx (the others).
bool Heap(uint32_t p) { return p >= 0x82000000 && p < 0xC0000000 && !(p & 3); }
}  // namespace

extern "C" REX_FUNC(__imp__sub_8332AF40);
extern "C" REX_FUNC(sub_8332AF40) {
  const uint32_t ai = ctx.r3.u32;
  if (Heap(ai) && Heap(REX_LOAD_U32(ai + 64)) && Heap(REX_LOAD_U32(ai + 68)) && Heap(REX_LOAD_U32(ai + 72)) &&
      Heap(REX_LOAD_U32(ai + 96)))
    return __imp__sub_8332AF40(ctx, base);
  static std::atomic<int> logged{0};
  if (logged++ >= 4) return;
  REXLOG_WARN("[crash-guard] AI object {:08X} damaged at the match load: tuning skipped", ai);
  for (uint32_t o = 0; Heap(ai) && o < 0x100; o += 16)
    REXLOG_WARN("[crash-guard]   +{:02X}: {:08X} {:08X} {:08X} {:08X}", o, REX_LOAD_U32(ai + o), REX_LOAD_U32(ai + o + 4),
                REX_LOAD_U32(ai + o + 8), REX_LOAD_U32(ai + o + 12));
}
