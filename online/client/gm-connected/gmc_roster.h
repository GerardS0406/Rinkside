#pragma once

#include "generated/default/nhllegacy_init.h"
#include "online/client/gm-connected/gmc32.h"

namespace nhl::gmc {
// One bit per club whose GM gets to resolve a new excess after this advance.
// The caller has loaded rosters and members. Use the same cached GM lookup
// as the lines object (+452), and the same healthy counts as roster cleanup.
inline uint32_t RosterGrace(PPCContext& ctx, uint8_t* base) {
  if (!nhl_gmc32 || nhl_gmc32_offline) return 0;
  PPCContext call = ctx;
  call.r1.u64 = ctx.r1.u32 - 256;
  const uint32_t roster = call.r1.u32 + 96;
  sub_82AF8BF0(call, base);
  const uint32_t calendar = call.r3.u32;
  if (!calendar || REX_LOAD_U8(calendar + 96)) return 0;
  sub_82975100(call, base);
  if (!call.r3.u8) return 0;

  const uint32_t salaries = REX_LOAD_U32(0x83BDC414);
  uint32_t eligible = 0;
  for (uint32_t team = 0; team < 32; ++team) {
    call.r3.u64 = calendar;
    call.r4.u64 = team;
    call.r5.u64 = 0;
    sub_82B28010(call, base);
    if (!call.r3.u8) continue;

    call.r3.u64 = roster;
    call.r4.u64 = team;
    call.r5.u64 = 41;
    call.r6.u64 = 0;
    call.r7.u64 = 1;
    sub_82B93C58(call, base);
    call.r3.u64 = roster;
    sub_82B94260(call, base);
    const int goalies = call.r3.s32;
    call.r3.u64 = roster;
    sub_82B94200(call, base);
    const int skaters = call.r3.s32;
    call.r3.u64 = roster;
    sub_82B8C780(call, base);
    if (goalies > 2 || skaters + goalies > 23) continue;

    if (salaries) {
      call.r3.u64 = salaries;
      call.r4.u64 = team;
      sub_82B5F560(call, base);
      call.r3.u64 = salaries;
      call.r4.u64 = team;
      sub_82B5F9B0(call, base);
      if (call.r3.u32 == 1) continue;  // already above the cap
    }
    eligible |= 1u << team;
  }
  return eligible;
}
}  // namespace nhl::gmc
