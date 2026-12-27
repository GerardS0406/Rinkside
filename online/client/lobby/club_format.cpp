// EASHL club matches: 5 on 5, 3 on 3 or Arcade Threes (documentation/online/eashl-3v3.md "Club matches").
//
// The club dressing room's scripts (tools/content/ui_patch.py) keep the room's format with the
// natives of the captain's matchup options, as setting 101, which the game does not have:
//   ION_OnlineSession.SetClubMatchupSetting(club game type, setting, value)  sub_832F4870
//   ION_OnlineSession.GetClubMatchupSetting(club game type, setting) -> int sub_832F4808
// Every member's copy sets it (on entering a dressing room and whenever the captain changes it),
// so it is the room's, whatever the club game type; 5 on 5 until then.
//
// The club quick match is sub_82EFCA60(clubs game room, club, playgroup, ...): it makes the
// matchmaking rules the server pairs clubs by (OSDK_clubIdInverse, OSDK_ChlngrClubId,
// OSDK_clubLeagueId, OSDK_clubPlaygroupSize), each one sub_82E8FDB8(name, 0), a value through its
// vtable +40, then sub_82E7CA00(the search's rules, rule). A 3 on 3 search gets one more, Skaters
// "3" or "3A": the server pairs it only with another club's, and the game it makes carries it as its
// Skaters attribute (UpdateMatchRules, online/client/match/match_rules.cpp). A 5 on 5 search says
// nothing, as older builds do. Club practice and challenges do not come this way: always 5 on 5.

#include <atomic>
#include <cstdint>
#include <cstring>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"
#include "shared/runtime/guest_memory.h"

namespace {

constexpr int32_t kFormatSetting = 101;  // Numeric room formation. Older packs used bool setting 100.
enum class Format { Five, Three, Arcade };
std::atomic<Format> g_format{Format::Five};
thread_local Format g_rule_due = Format::Five;

const char* Name(Format format) {
  return format == Format::Arcade ? "Arcade Threes" : format == Format::Three ? "3 on 3" : "5 on 5";
}

// An argument of the script's call, as the natives read it.
int32_t IntArg(PPCContext &ctx, uint8_t *base, uint32_t index) {
  ctx.r3.u64 = index;
  sub_82465270(ctx, base);
  sub_8247AE78(ctx, base);
  return ctx.r3.s32;
}
bool BoolArg(PPCContext &ctx, uint8_t *base, uint32_t index) {
  ctx.r3.u64 = index;
  sub_82465270(ctx, base);
  sub_8247B078(ctx, base);
  return (ctx.r3.u32 & 0xFF) != 0;
}

}  // namespace

REX_EXTERN(__imp__sub_832F4808);
extern "C" REX_FUNC(sub_832F4808) {
  const int setting = IntArg(ctx, base, 1);
  if (setting != kFormatSetting && setting != 100) return __imp__sub_832F4808(ctx, base);
  const Format format = g_format.load();
  if (setting == 100) {
    ctx.r3.u64 = format == Format::Three;
    return sub_82464AA0(ctx, base);
  }
  ctx.r3.u64 = static_cast<unsigned>(format);
  sub_82478EB8(ctx, base);  // integer Apt value
}

REX_EXTERN(__imp__sub_832F4870);
extern "C" REX_FUNC(sub_832F4870) {
  const int setting = IntArg(ctx, base, 1);
  if (setting != kFormatSetting && setting != 100) return __imp__sub_832F4870(ctx, base);
  const int value = setting == 100 ? int(BoolArg(ctx, base, 2)) : IntArg(ctx, base, 2);
  const Format format = value == 2 ? Format::Arcade : value == 1 ? Format::Three : Format::Five;
  if (g_format.exchange(format) != format) REXLOG_INFO("[club-format] dressing room: {}", Name(format));
  sub_826EAE78(ctx, base);  // undefined, as the native returns
}

REX_EXTERN(__imp__sub_82EFCA60);
extern "C" REX_FUNC(sub_82EFCA60) {
  g_rule_due = g_format.load();
  REXLOG_INFO("[club-format] club search: {}", Name(g_rule_due));
  __imp__sub_82EFCA60(ctx, base);
  g_rule_due = Format::Five;
}

REX_EXTERN(__imp__sub_82E7CA00);
extern "C" REX_FUNC(sub_82E7CA00) {
  const uint32_t rules = ctx.r3.u32;
  __imp__sub_82E7CA00(ctx, base);
  const Format format = g_rule_due;
  if (format == Format::Five) return;
  g_rule_due = Format::Five;
  // "Skaters\0" "3\0" "3A\0": the rule may keep the name, so it is never freed.
  static const uint32_t text = [&] {
    const uint32_t p = nhl::guest::GuestAlloc(16);
    if (p) std::memcpy(base + p, "Skaters\0003\0003A", 13);
    return p;
  }();
  if (!text) return;
  const PPCContext saved = ctx;
  ctx.r3.u64 = text;
  ctx.r4.u64 = 0;
  sub_82E8FDB8(ctx, base);
  if (const uint32_t rule = ctx.r3.u32) {
    ctx.r4.u64 = text + (format == Format::Arcade ? 10 : 8);
    REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(REX_LOAD_U32(rule) + 40));
    ctx.r3.u64 = rules;
    ctx.r4.u64 = rule;
    __imp__sub_82E7CA00(ctx, base);
  }
  ctx = saved;
}
