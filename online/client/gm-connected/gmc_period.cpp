// GM Connected: schedule periods longer than two weeks (documentation/online/gm-connected.md, 1.8a).
//
// "Schedule Period Length" (league setting gametimeticklength) is a number into the days table {3, 7, 14} at
// 0x8216BF04. An advance ends in sub_8316F098(r3 = the key dates, r4 = the league's info), which reads the settings
// (sub_83113590), refuses a number of 3 or more, and makes the next period: day by day from the end of the last one
// until that many days are in it or one of the league's key dates (the draft, the trade deadline, the season's start
// and end, ...) is reached. Playoff periods are a round each, whatever the setting.
//
// Three choices are added behind the game's own: 4 weeks, half a season and to the season's end. For them the settings
// read answers "2" with the table's third entry set to the choice's days, so the game's own loop makes the period. Half
// a season and to the season's end also pass the key dates in the middle of the season, which cut every period there;
// those outside it (the summer's, the season's start and its end) always end one.
//
// The setting itself is stored on the league service as 3, 4 or 5. A commissioner needs a game with this file to
// advance such a league; an older one fails the advance, which leaves the league as it was.

#include <algorithm>
#include <cstdint>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#endif

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"
#include "online/client/gm-connected/gmc_period.h"
#include "shared/runtime/guest_memory.h"

namespace {
constexpr uint32_t kSettingRow = 0x82052910;  // id, label, type, lowest, highest, default, count, labels
constexpr uint32_t kSettingId = 247;
constexpr uint32_t kDays = 0x8216BF04;           // 3, 7, 14
constexpr uint32_t kSummaryLabels = 0x83A8E84C;  // the same three labels, of the league's page (sub_831A7560)
constexpr uint32_t kCalendar = 0x83BDC000;       // -> the league's calendar: u32 +16 today
constexpr uint32_t kStock = 3, kLast = 2;        // the game's own choices, the last of them
constexpr uint32_t kResultDays = 28;             // of past games on the hub, with the longer periods
constexpr uint32_t kSeasonStart = 0, kSeasonEnd = 1;  // kinds of key date

struct Choice {
  const char* key;    // of its text: a text database may have it, else
  const char* label;  // the English one
  uint32_t days;
  bool past_dates;  // the key dates within the season do not end the period
};
constexpr Choice kAdded[] = {{"TXT_RS_PERIOD_4_WEEKS", "4 Weeks", 28, false},
                                {"TXT_RS_PERIOD_HALF_SEASON", "Half Season", 92, true},
                                {"TXT_RS_PERIOD_SEASON_END", "To Season End", 400, true}};
constexpr uint32_t kCount = kStock + uint32_t(std::size(kAdded));

uint32_t g_labels = 0;      // kCount text pointers
uint32_t g_dates = 0;       // the key dates a long period keeps: begin, end, then the dates
constexpr uint32_t kMaxDates = 64;
int32_t g_played = 0;       // days in the period the running advance has just played

// The table and the setting's row are in the image's read-only data.
void StoreImage(uint8_t* base, uint32_t va, uint32_t value) {
  uint8_t* p = base + va;
#ifdef _WIN32
  DWORD old = 0;
  const bool changed = VirtualProtect(p, 4, PAGE_READWRITE, &old) != 0;
#endif
  nhl::guest::StoreBE32(p, value);
#ifdef _WIN32
  if (changed) VirtualProtect(p, 4, old, &old);
#endif
}

const Choice* Added(uint32_t setting) {
  return g_labels && setting >= kStock && setting < kCount ? &kAdded[setting - kStock] : nullptr;
}

int32_t DayNumber(PPCContext& ctx, uint8_t* base, uint32_t year, uint32_t month, uint32_t day) {
  PPCContext call = ctx;
  call.r1.u32 -= 256;
  const uint32_t out = call.r1.u32 + 128;
  call.r3.u64 = out;
  call.r4.u64 = year;
  call.r5.u64 = month;
  call.r6.u64 = day;
  call.lr = 0;
  sub_82E27EC0(call, base);
  return int32_t(REX_LOAD_U32(out));
}

// The key dates (day number, kind) without those inside the season. 0: as the game has them.
uint32_t DatesOutsideSeason(uint8_t* base, uint32_t list) {
  const uint32_t begin = REX_LOAD_U32(list), end = REX_LOAD_U32(list + 4);
  if (!begin || end <= begin || (end - begin) / 8 > kMaxDates) return 0;
  uint32_t first = 0, last = 0;
  for (uint32_t at = begin; at < end; at += 8) {
    const uint32_t day = REX_LOAD_U32(at), kind = REX_LOAD_U32(at + 4);
    REXLOG_DEBUG("[gmc] period: key date {} on day {}", kind, day);
    if (kind == kSeasonStart) first = day;
    if (kind == kSeasonEnd) last = day;
  }
  if (!first || last <= first) return 0;
  if (!g_dates) g_dates = nhl::guest::GuestAlloc(8 + 8 * kMaxDates);
  if (!g_dates) return 0;
  uint32_t to = g_dates + 8;
  for (uint32_t at = begin; at < end; at += 8) {
    const uint32_t day = REX_LOAD_U32(at);
    if (day > first && day < last) continue;
    REX_STORE_U32(to, day);
    REX_STORE_U32(to + 4, REX_LOAD_U32(at + 4));
    to += 8;
  }
  REX_STORE_U32(g_dates, g_dates + 8);
  REX_STORE_U32(g_dates + 4, to);
  return g_dates;
}
}  // namespace

namespace nhl::online {

void AddGmcPeriods(uint8_t* base) {
  const uint32_t labels = REX_LOAD_U32(kSettingRow + 28);
  if (REX_LOAD_U32(kSettingRow) != kSettingId || REX_LOAD_U32(kSettingRow + 24) != kStock ||
      REX_LOAD_U32(kDays) != 3 || REX_LOAD_U32(kDays + 4) != 7 || REX_LOAD_U32(kDays + 8) != 14) {
    REXLOG_WARN("[gmc] period: the length setting is not where it was: no longer periods");
    return;
  }
  const uint32_t list = nhl::guest::GuestAlloc(4 * kCount + 32 * uint32_t(std::size(kAdded)));
  if (!list) return;
  for (uint32_t i = 0; i < kStock; ++i) REX_STORE_U32(list + 4 * i, REX_LOAD_U32(labels + 4 * i));
  for (uint32_t i = kStock; i < kCount; ++i) {
    const uint32_t text = list + 4 * kCount + 32 * (i - kStock);
    std::strncpy(reinterpret_cast<char*>(base + text), kAdded[i - kStock].key, 31);
    REX_STORE_U32(list + 4 * i, text);
  }
  StoreImage(base, kSettingRow + 28, list);
  StoreImage(base, kSettingRow + 24, kCount);
  StoreImage(base, kSettingRow + 16, kCount - 1);
  g_labels = list;
  REXLOG_INFO("[gmc] period: {} lengths to choose from", kCount);
}

}  // namespace nhl::online

// The league's settings, read into r5 (+8 = the period's length). The caller at 0x8316F0E0 is the end of an advance
// (sub_8316F098: r29 = the key dates, r31 = the league's info with the period just played at +76..+96).
REX_EXTERN(__imp__sub_83113590);
extern "C" REX_FUNC(sub_83113590) {
  const uint32_t settings = ctx.r5.u32, lr = uint32_t(ctx.lr);
  __imp__sub_83113590(ctx, base);
  if (lr != 0x8316F0E0 || !ctx.r3.u8) return;
  const uint32_t info = ctx.r31.u32;
  const auto day = [&](uint32_t at) {
    return DayNumber(ctx, base, REX_LOAD_U32(info + at + 8), REX_LOAD_U32(info + at + 4), REX_LOAD_U32(info + at));
  };
  g_played = day(88) - day(76) + 1;
  const uint32_t setting = REX_LOAD_U32(settings + 8);
  const Choice* choice = Added(setting);
  StoreImage(base, kDays + 4 * kLast, choice ? choice->days : 14);
  if (!choice) return;
  REX_STORE_U32(settings + 8, kLast);
  uint32_t dates = 0;
  if (choice->past_dates && (dates = DatesOutsideSeason(base, ctx.r29.u32))) ctx.r29.u64 = dates;
  const uint32_t calendar = REX_LOAD_U32(kCalendar);
  REXLOG_INFO("[gmc] period: the next one is \"{}\" (day {}, {} days played{})", choice->label,
              calendar ? int32_t(REX_LOAD_U32(calendar + 16)) : -1, g_played,
              dates ? ", past the season's key dates" : "");
}

// The advance's daily upkeep of the clubs (sub_831723B8, r4 = days) is given the length of the setting, now the next
// period's. A long one gets the days that were played; the game's own two weeks stay as they are.
REX_EXTERN(__imp__sub_831723B8);
extern "C" REX_FUNC(sub_831723B8) {
  if (ctx.r4.s32 > 14) ctx.r4.s64 = std::clamp(g_played, 14, 400);
  __imp__sub_831723B8(ctx, base);
}

// The league's page prints the setting (r3 +536) from three labels.
REX_EXTERN(__imp__sub_831A7560);
extern "C" REX_FUNC(sub_831A7560) {
  const uint32_t setting = ctx.r3.u32 + 536;
  const uint32_t value = REX_LOAD_U32(setting);
  if (!Added(value)) return __imp__sub_831A7560(ctx, base);
  constexpr uint32_t kLabel = kSummaryLabels + 4 * kLast;
  const uint32_t label = REX_LOAD_U32(kLabel);
  REX_STORE_U32(kLabel, REX_LOAD_U32(g_labels + 4 * value));
  REX_STORE_U32(setting, kLast);
  __imp__sub_831A7560(ctx, base);
  REX_STORE_U32(setting, value);
  REX_STORE_U32(kLabel, label);
}

// The hub asks for the games of the last period (a data source's request 12: r5 +4 = the first day, +8 the last, the day
// before the current period). It takes the setting's days from a table of its own ({3, 7, 14} at 0x82174C9C) without a
// check: a number past it gave a first day centuries away and the hub never came up. r31 +3580 is the setting.
REX_EXTERN(__imp__sub_82C3EBA8);
extern "C" REX_FUNC(sub_82C3EBA8) {
  if (uint32_t(ctx.lr) == 0x831C1308 && ctx.r4.u32 == 12 && Added(REX_LOAD_U32(ctx.r31.u32 + 3580)))
    REX_STORE_U32(ctx.r5.u32 + 4, REX_LOAD_U32(ctx.r5.u32 + 8) + 1 - kResultDays);
  __imp__sub_82C3EBA8(ctx, base);
}

// The game's text lookup (r4 = the text's room, r5 = its key, r6 = the room's size): r3 = 0 and an empty text for a key
// its databases do not have.
REX_EXTERN(__imp__sub_8296B2A8);
extern "C" REX_FUNC(sub_8296B2A8) {
  constexpr char kPrefix[] = "TXT_RS_PERIOD_";
  const uint32_t out = ctx.r4.u32, key = ctx.r5.u32, size = ctx.r6.u32;
  __imp__sub_8296B2A8(ctx, base);
  if (ctx.r3.u8 || !out || !key || !size || std::strncmp(reinterpret_cast<const char*>(base + key), kPrefix, sizeof kPrefix - 1))
    return;
  for (const Choice& c : kAdded) {
    if (std::strcmp(reinterpret_cast<const char*>(base + key), c.key)) continue;
    const size_t n = std::min<size_t>(std::strlen(c.label), size - 1);
    std::memcpy(base + out, c.label, n);
    base[out + n] = 0;
    ctx.r3.u64 = 1;
    return;
  }
}
