// HUT: an online game's Game Awards screen shows what the club is paid. The servers pay an online
// game its Game Awards total x hut-config.yml Values[1] % (200: ZamboniUltimateTeam's online
// multiplier); the screen works its lines out itself from getConfig's award rates, so without this
// it showed the offline amount. Here every award rate the screen reads is scaled for an online game,
// so each line, the total and the playGame CRED it sends are the real amount (the servers pay an
// online CRED as sent, docs/servers/zamboni-hut.md).
//
// - The percent: getConfig's CFGL slot 1 (the servers send Values[1] there; 0 from an older server:
//   nothing is scaled). The game keeps CFGL as an array of 64-bit ints, slot i at +8i, in the
//   object sub_82FEB640 reads it from (u32[0x83BFDB70], vcall +4, then vcall +488 on what that gives).
// - Online: latched at each HUT game's start, matchRegisterStart (CardHouse 1000, RPC stub
//   sub_82FA7F80), from the Blaze game this console is in (OSDK_gameMode 6, HUT;
//   online/client/match/match_rules.h OnlineGameMode). An offline game (no Blaze game) clears it.
// - The rates: sub_82FDFC50(manager, award, field) reads award 0..11's rate (field 0) or cap
//   (field 1) from the table sub_82FEB640 / sub_82FEAA28 fill at getConfig. Field 0 is scaled.
//   The Fan Appreciation base (CFGL 138) is not a rate here and stays as sent.
#include <atomic>
#include <cstdint>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "online/client/match/match_rules.h"

namespace {
constexpr uint32_t kConfigOwner = 0x83BFDB70;
constexpr uint32_t kPercentSlot = 1;
constexpr int kHutMode = 6;

std::atomic<int> g_percent{100};
std::atomic<bool> g_online{false};

uint32_t VirtualCall(PPCContext& ctx, uint8_t* base, uint32_t object, uint32_t offset) {
  if (!object || !REX_LOAD_U32(object)) return 0;
  const uint32_t fn = REX_LOAD_U32(REX_LOAD_U32(object) + offset);
  if (!fn) return 0;
  PPCContext c = ctx;
  c.r3.u64 = object;
  {
    PPCContext& ctx = c;  // REX_CALL_INDIRECT_FUNC calls with `ctx`
    REX_CALL_INDIRECT_FUNC(fn);
  }
  return c.r3.u32;
}
}  // namespace

REX_EXTERN(__imp__sub_82FEB640);
REX_EXTERN(__imp__sub_82FA7F80);
REX_EXTERN(__imp__sub_82FDFC50);

// getConfig's award table: also the online percent from CFGL slot 1.
extern "C" REX_FUNC(sub_82FEB640) {
  const uint32_t owner = REX_LOAD_U32(kConfigOwner);
  const uint32_t first = owner ? VirtualCall(ctx, base, owner, 4) : 0;
  const uint32_t config = first ? VirtualCall(ctx, base, first, 488) : 0;
  if (config) {
    const int64_t sent = static_cast<int64_t>(REX_LOAD_U64(config + 8 * kPercentSlot));
    const int percent = sent > 0 && sent <= 1000 ? static_cast<int>(sent) : 100;
    if (g_percent.exchange(percent) != percent)
      REXLOG_INFO("[hut-coins] online games pay {}% of their Game Awards (CFGL slot {})", percent, kPercentSlot);
  }
  __imp__sub_82FEB640(ctx, base);
}

// matchRegisterStart: online or not, for this game's Game Awards.
extern "C" REX_FUNC(sub_82FA7F80) {
  const bool online = nhl::online::OnlineGameMode() == kHutMode;
  if (g_online.exchange(online) != online || online)
    REXLOG_INFO("[hut-coins] HUT game start: {}", online ? "online" : "offline");
  __imp__sub_82FA7F80(ctx, base);
}

// An award's rate or cap; an online game's rates are scaled.
extern "C" REX_FUNC(sub_82FDFC50) {
  const uint32_t field = ctx.r5.u32;
  __imp__sub_82FDFC50(ctx, base);
  const int percent = g_percent.load();
  if (field != 0 || percent == 100 || !g_online.load()) return;
  const int64_t rate = static_cast<int32_t>(ctx.r3.u32);
  ctx.r3.u64 = static_cast<uint32_t>(static_cast<int32_t>(rate * percent / 100));
}
