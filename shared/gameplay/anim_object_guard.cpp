// A skater with no animation object at a faceoff placement (2026-12-21, online HUT tournament game
// with NHL_TEST_EVENTS "end"): both copies died at once with "Call to invalid or unregistered
// function at guest address 0x00000000" from sub_83355BE8 (reached from the faceoff placement
// sub_833DEAE0). sub_83355BE8 makes the skater's animation object when it has none (+3404):
// sub_8332D5D0 picks the kind into +7360 (0 normal, 1 bench, 3 fighter, 4 ragdoll; it writes 8
// first and keeps it when no case fits) and sub_83354100 makes that kind's object. For 8 (or 4
// with ragdolls off) sub_83354100 makes nothing, and sub_83355BE8 then calls through the null
// object's vtable.
//
// Guard: when sub_83354100, called from that site, leaves +3404 empty, the skater gets the normal
// object (kind 0, sub_83354070, the original's own path for 0). Every copy runs the same game
// state, so every copy takes it alike. NHL_ANIM_GUARD=0 turns it off.

#include <atomic>
#include <cstdint>
#include <cstdlib>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"

REX_EXTERN(__imp__sub_83354100);
REX_EXTERN(__imp__sub_83354070);

namespace {
constexpr uint32_t kAnimObject = 3404;    // u32: the skater's animation object
constexpr uint32_t kAnimKind = 7360;      // u32: the kind sub_83354100 makes
constexpr uint32_t kFromEnsure = 0x83355C24;  // return address of sub_83355BE8's call

bool On() {
  static const bool on = [] {
    const char* v = std::getenv("NHL_ANIM_GUARD");
    return !(v && *v == '0');
  }();
  return on;
}
}  // namespace

extern "C" REX_FUNC(sub_83354100) {
  const uint32_t skater = ctx.r3.u32;
  const uint32_t from = uint32_t(ctx.lr);
  __imp__sub_83354100(ctx, base);
  if (from != kFromEnsure || !skater || !On() || REX_LOAD_U32(skater + kAnimObject) != 0) return;
  const uint32_t kind = REX_LOAD_U32(skater + kAnimKind);
  static std::atomic<int> logged{0};
  if (logged.fetch_add(1) < 8)
    REXLOG_WARN("[anim-guard] skater {:08X} had no animation object (kind {}): normal one made", skater, kind);
  REX_STORE_U32(skater + kAnimKind, 0);
  PPCContext c = ctx;
  c.r3.u64 = skater;
  c.lr = kFromEnsure;
  __imp__sub_83354070(c, base);
}
