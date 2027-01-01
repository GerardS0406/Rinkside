// Live the Life saves the pro twice. Career Statistics follows the profile's
// league index, while the career tracker identifies the controlled player.
#include "generated/default/nhllegacy_init.h"
#include <rex/hook.h>
#include <rex/logging.h>
#include <cstring>

namespace {
constexpr uint32_t kPlayerSize = 556, kMaxPlayers = 6000;
constexpr uint32_t kIndex = 92, kGameId = 94, kHead = 98, kPosition = 121, kTable = 122;

bool SameName(uint8_t* base, uint32_t a, uint32_t b) {
  const auto* left = reinterpret_cast<const char*>(REX_RAW_ADDR(a));
  const auto* right = reinterpret_cast<const char*>(REX_RAW_ADDR(b));
  return std::strncmp(left, right, 25) == 0 && std::strncmp(left + 25, right + 25, 25) == 0;
}

// The league section has already built the player cache (sub_82A0DA68).
// Only use the tracker's exact, unambiguous created pro. Real players
// have a roster ID and generated prospects use a different table.
uint32_t CreatedPro(uint8_t* base, uint32_t key) {
  const uint32_t cache = REX_LOAD_U32(0x83BD7188);
  if (!cache || key >= kMaxPlayers) return 0;
  const uint32_t players = REX_LOAD_U32(cache + 8), count = REX_LOAD_U32(cache + 12);
  const uint32_t slots = REX_LOAD_U32(cache + 16);
  if (!players || !slots || !count || count > kMaxPlayers) return 0;
  const uint32_t slot = REX_LOAD_U16(slots + 2 * key);
  if (slot >= count) return 0;
  const uint32_t player = players + kPlayerSize * slot;
  if (REX_LOAD_U16(player + kIndex) != key || REX_LOAD_U16(player + kGameId) != 0xFFFF ||
      REX_LOAD_U8(player + kTable) != 1 || REX_LOAD_U8(player + kPosition) > 4 ||
      !REX_LOAD_U16(player + kHead) || !REX_LOAD_U8(player) || !REX_LOAD_U8(player + 25))
    return 0;

  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t other = players + i * kPlayerSize;
    if (other == player) continue;
    if (REX_LOAD_U16(other + kIndex) == key ||
        (REX_LOAD_U16(other + kGameId) == 0xFFFF && REX_LOAD_U8(other + kTable) == 1))
      return 0;
  }
  return player;
}
}  // namespace

// Section 20 follows section 8 (sub_82BE8358 copies the active player to
// profile + 51916). Repair in memory before the hub or an autosave sees it.
REX_EXTERN(__imp__sub_82BBAB08);
extern "C" REX_FUNC(sub_82BBAB08) {
  const uint32_t reader = ctx.r3.u32;
  __imp__sub_82BBAB08(ctx, base);
  if (ctx.r3.u32 != 6468) return;
  const uint32_t tracker = REX_LOAD_U32(reader + 44), profile = REX_LOAD_U32(0x83BC8564);
  if (!tracker || !profile) return;
  const uint32_t key = REX_LOAD_U32(tracker), active = profile + 51916;
  const uint32_t saved = REX_LOAD_U16(active + kIndex), head = REX_LOAD_U16(active + kHead);
  if (saved == key && head) return;

  const uint32_t player = CreatedPro(base, key);
  if (!player) {
    REXLOG_WARN("[beapro] active index {}, head {}, tracker {}. No unique created pro, leaving save alone",
                saved, head, key);
    return;
  }

  // A stale index alone must not replace edits or ratings. Only rebuild
  // the record when both the head and the equipment block are missing.
  const bool blank = !head && !REX_LOAD_U32(active + 436) && !REX_LOAD_U32(active + 440);
  const bool unnamed = !REX_LOAD_U8(active) && !REX_LOAD_U8(active + 25);
  if (!(blank && unnamed) && !SameName(base, active, player)) {
    REXLOG_WARN("[beapro] conflicting identities at indices {} and {}, leaving save alone", saved, key);
    return;
  }
  if (blank) {
    std::memcpy(REX_RAW_ADDR(active), REX_RAW_ADDR(player), kPlayerSize);
  } else {
    REX_STORE_U16(active + kIndex, key);
    if (!head) REX_STORE_U16(active + kHead, REX_LOAD_U16(player + kHead));
  }
  REXLOG_WARN("[beapro] restored {} from league player {} (previous index {}, head {})",
              blank ? "player record" : "player reference", key, saved, head);
}
