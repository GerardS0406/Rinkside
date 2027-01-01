// HUT: a card's player plays with the card's ratings, not the current roster's.
//
// A HUT game's team builder sub_82F82668 looks each player of a lineup up by his id in the current
// roster, so a Legacy card (the 2014 player, or a legend) played with today's ratings (a card showing
// 89 could play as a 73), and every roster update changed the players of cards that do not change.
// Here his ratings are replaced as the builder loads them, before it adds the card's boosts
// (hut_boosts.cpp): a Legacy card's from hut_legacy_ratings.inc (the shipped game's), any other's from
// hut_ratings.inc (those of the day he was first carded). Both are made by tools/content/hut_cards.py, the
// same source as the card's own numbers.
//
// The builder's 20 entries (120 bytes, the player's id at +0) name no card, only its player: both
// makers of entries take sub_82F98DC8(card), the low 24 bits of the card's DBID. The whole DBID is the card's
// u32 at +616 (sub_82F991C8 fills in both). Bits 24 up are the card's variant: 0 a current player, 24 a Legacy
// card, 33-35 and 40 the legends (tools/content/hut_cards.py).
// - The local club: sub_82F82DE0 makes the entries from its cards and calls the builder.
// - The online opponent: his console sends his entries in the pre-game packet (sub_82F7B0E0(packet), the
//   entries at +364), and sub_82F82F48 gives them to the builder here. The sender marks a Legacy card in
//   the last of the entry's 36 boost bytes (+72), which the game sends as 0; the builder's hook takes the
//   mark off. Both consoles build both clubs, so both need this code: online play is for the newest
//   release only.
// - The ratings: the builder calls sub_82F7EA00(service, player id), then sub_82B387A8(roster, index,
//   record, 1), which fills the record: bytes 130 + slot, less 36 (hut_boosts.cpp has the slots' order).
#include <algorithm>
#include <cstdint>
#include <iterator>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "online/client/hut/hut_legacy.h"

namespace {
constexpr uint32_t kCardDbId = 616, kRecordRatings = 130, kPlayerBits = 0xFFFFFF;
constexpr uint32_t kEntrySize = 120, kPacketEntries = 364, kMark = 72 + 35;
constexpr uint8_t kLegacyMark = 0x4C;
constexpr int kLineup = 20, kSkaterRatings = 25, kGoalieRatings = 19;

struct Ratings {
  uint32_t player;
  bool goalie;
  uint8_t ratings[kSkaterRatings];  // slots 1 on
};
constexpr Ratings kLegacy[] = {
#include "online/client/hut/hut_legacy_ratings.inc"
};
constexpr Ratings kCurrent[] = {
#include "online/client/hut/hut_ratings.inc"
};

// A lineup's Legacy players, the player whose record the builder loads next, and how many had the cards' ratings (their sum and the roster's, for the log).
struct Players {
  uint32_t id[kLineup];
  int count = 0;
  void Add(uint32_t player) {
    if (count < kLineup) id[count++] = player;
  }
  bool Has(uint32_t player) const { return std::find(id, id + count, player) != id + count; }
};
thread_local bool t_reading_cards = false, t_building = false;
thread_local Players t_legacy;
thread_local uint32_t t_next = 0;
thread_local int t_replaced = 0, t_sum = 0, t_roster_sum = 0;

bool IsLegacy(uint32_t variant) { return variant == 24 || (variant >= 33 && variant <= 35) || variant == 40; }

template <size_t N>
const Ratings* Find(const Ratings (&all)[N], uint32_t player) {
  const auto* it = std::lower_bound(std::begin(all), std::end(all), player,
                                    [](const Ratings& r, uint32_t p) { return r.player < p; });
  return it != std::end(all) && it->player == player ? it : nullptr;
}
}  // namespace

nhl::hut::LegacyBuild::LegacyBuild(uint8_t* base, uint32_t entries) {
  for (int k = 0; entries && k < kLineup; ++k) {
    const uint32_t e = entries + k * kEntrySize;
    if (REX_LOAD_U8(e + kMark) != kLegacyMark) continue;
    REX_STORE_U8(e + kMark, 0);
    t_legacy.Add(REX_LOAD_U32(e));
  }
  t_building = entries != 0;
}

nhl::hut::LegacyBuild::~LegacyBuild() {
  if (t_replaced)
    REXLOG_INFO("[hut] {} of {} players play with their cards' ratings (total {}, the roster's {})", t_replaced, kLineup, t_sum, t_roster_sum);
  t_building = false;
  t_replaced = t_sum = t_roster_sum = 0;
  t_next = 0;
  t_legacy.count = 0;
}

REX_EXTERN(__imp__sub_82F82DE0);
REX_EXTERN(__imp__sub_82F7B0E0);
REX_EXTERN(__imp__sub_82F98DC8);
REX_EXTERN(__imp__sub_82F7EA00);
REX_EXTERN(__imp__sub_82B387A8);

// The local club's cards into entries, and the builder.
extern "C" REX_FUNC(sub_82F82DE0) {
  t_legacy.count = 0;
  t_reading_cards = true;
  __imp__sub_82F82DE0(ctx, base);
  t_reading_cards = false;
  t_legacy.count = 0;
}

// The local club's cards into the packet for the opponent.
extern "C" REX_FUNC(sub_82F7B0E0) {
  const uint32_t packet = ctx.r3.u32;
  t_legacy.count = 0;
  t_reading_cards = true;
  __imp__sub_82F7B0E0(ctx, base);
  t_reading_cards = false;
  for (int k = 0; k < kLineup; ++k) {
    const uint32_t e = packet + kPacketEntries + k * kEntrySize;
    if (t_legacy.Has(REX_LOAD_U32(e))) REX_STORE_U8(e + kMark, kLegacyMark);
  }
  t_legacy.count = 0;
}

extern "C" REX_FUNC(sub_82F98DC8) {
  const uint32_t card = ctx.r3.u32;
  __imp__sub_82F98DC8(ctx, base);
  if (!t_reading_cards || !card) return;
  const uint32_t id = REX_LOAD_U32(card + kCardDbId);
  if (IsLegacy(id >> 24)) t_legacy.Add(id & kPlayerBits);
}

extern "C" REX_FUNC(sub_82F7EA00) {
  if (t_building) t_next = ctx.r4.u32;
  __imp__sub_82F7EA00(ctx, base);
}

extern "C" REX_FUNC(sub_82B387A8) {
  const uint32_t record = ctx.r5.u32, player = t_next;
  __imp__sub_82B387A8(ctx, base);
  if (!player) return;
  t_next = 0;
  const bool legacy = t_legacy.Has(player);
  const Ratings* o = legacy ? Find(kLegacy, player) : Find(kCurrent, player);
  if (!o) return;
  const int n = o->goalie ? kGoalieRatings : kSkaterRatings;
  int before = 0, after = 0;
  for (int i = 0; i < n; ++i) {
    const uint32_t at = record + kRecordRatings + 1 + i;
    before += REX_LOAD_U8(at) + 36;
    after += o->ratings[i] + 36;
    REX_STORE_U8(at, o->ratings[i]);
  }
  ++t_replaced;
  t_sum += after;
  t_roster_sum += before;
  if (legacy) REXLOG_INFO("[hut] Legacy player {} plays with his original ratings (mean {:.1f}, the roster's {:.1f})", player,
              double(after) / n, double(before) / n);
}
