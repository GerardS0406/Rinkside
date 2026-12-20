#include <rex/hook.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"
#include "shared/gameplay/hybrid_icing.h"

namespace {
struct Guest {
  uint8_t* base;
  uint8_t Byte(uint32_t address) const { return REX_LOAD_U8(address); }
  uint32_t Word(uint32_t address) const { return REX_LOAD_U32(address); }
};
}  // namespace

// The call at 834877B0 is already gated on Hybrid, icing eligibility and
// goal-line crossing. Keep the guest's signals, whistle and faceoff handling.
REX_EXTERN(__imp__sub_83487298);
REX_HOOK_RAW(sub_83487298) {
  using nhl::icing::Decision;
  const auto decision = nhl::icing::Decide(Guest{base});
  if (decision == Decision::Stock) return __imp__sub_83487298(ctx, base);

  rex::CallFrame call(ctx);
  call.ctx.r1.u32 -= 0x70;
  if (decision == Decision::Icing) return sub_83484AA0(call.ctx, base);

  if (decision == Decision::Wave) REX_STORE_U8(nhl::icing::kPhase, 0);
  call.ctx.r3.u64 = 1;
  call.ctx.r4.u64 = decision == Decision::Pending;
  sub_83484E60(call.ctx, base);
}
