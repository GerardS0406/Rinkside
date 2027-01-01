// Enable the native bench controls for player-locked NHL Moments Live skaters.
#include "generated/default/nhllegacy_init.h"
#include <rex/hook.h>
#include <rex/system/kernel_state.h>
#ifndef __APPLE__
#include <rex/system/xmemory.h>
#endif

namespace {
constexpr uint32_t kMoments = 66;
constexpr uint32_t kGameSetup = 0x83BFE99C;
constexpr uint32_t kModeManager = 0x83BCE468;

uint32_t MomentSkater(uint8_t* base) {
  const uint32_t manager = REX_LOAD_U32(kModeManager);
  if (!manager || REX_LOAD_U32(manager) != kMoments) return UINT32_MAX;
  const uint32_t setup = REX_LOAD_U32(kGameSetup);
  const uint32_t attributes = setup ? REX_LOAD_U32(setup + 24) : 0;
  if (!attributes) return UINT32_MAX;
  // Two 20-player rosters. Slots 18 and 19 on each side are goalies.
  const uint32_t slot = REX_LOAD_U32(attributes + 44);
  return slot < 40 && slot % 20 < 18 ? slot : UINT32_MAX;
}
}  // namespace

REX_EXTERN(__imp__sub_8297C958);
extern "C" REX_FUNC(sub_8297C958) {
  // Only the HUD constructor and the bench button check need career controls.
  // The constructor has already checked the scenario's player lock in r31.
  const bool hud = ctx.lr == 0x829BE140 && ctx.r31.u32 != 0;
  const bool buttons = ctx.lr == 0x829B40FC;
  if ((hud || buttons) && ctx.r3.u32 == kMoments && MomentSkater(base) != UINT32_MAX) {
    ctx.r3.u64 = 1;
    return;
  }
  __imp__sub_8297C958(ctx, base);
}

// The two branches in nhllegacy_functions.toml are local to the live snapshot
// in sub_83369108. The normal path requires a season and a scheduled game ID.
bool UseMomentShiftSimulation(PPCRegister&) {
  return MomentSkater(REX_KERNEL_MEMORY()->virtual_membase()) != UINT32_MAX;
}

// Moments have no career interface. Preserve the engine vtable load between
// the two career reads and request a stop when the locked skater is on the ice.
bool UseMomentShiftStop(PPCRegister& stop, PPCRegister& engine, PPCRegister& vtable) {
  uint8_t* base = REX_KERNEL_MEMORY()->virtual_membase();
  if (MomentSkater(base) == UINT32_MAX) return false;
  vtable.u64 = REX_LOAD_U32(engine.u32);
  stop.u64 = 1;
  return true;
}

REX_EXTERN(__imp__sub_82A3EF68);
extern "C" REX_FUNC(sub_82A3EF68) {
  // While building the two sim rosters, match the Moment's player instead
  // of the career save's player ID. +676 is home-first, +668 is away-first.
  if (ctx.lr == 0x82983804) {
    const uint32_t skater = MomentSkater(base);
    if (skater != UINT32_MAX) {
      const uint32_t team = ctx.r31.u32;
      ctx.r3.u64 = REX_LOAD_U32(team + 676) == skater / 20 &&
                   REX_LOAD_U32(team + 4) == skater % 20;
      return;
    }
  }
  __imp__sub_82A3EF68(ctx, base);
}

// The bench panel's career lookup defaults to the home club in Moments.
// Its constructor (sub_829F2F60) adds 20 to the local slot for away skaters.
bool UseMomentBenchPlayer(PPCRegister& side, PPCRegister& player) {
  uint8_t* base = REX_KERNEL_MEMORY()->virtual_membase();
  const uint32_t skater = MomentSkater(base);
  if (skater == UINT32_MAX) return false;
  side.u64 = skater / 20;
  REX_STORE_U32(player.u32, skater % 20);
  return true;
}
