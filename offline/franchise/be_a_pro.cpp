// Live the Life saves the pro twice. Career Statistics follows the profile's
// league index, while the career tracker identifies the controlled player.
#include "generated/default/nhllegacy_init.h"
#include "online/client/gm-connected/gmc32.h"
#include "shared/rosters/guest_roster.h"
#include "shared/rosters/tdb.h"
#include <rex/hook.h>
#include <rex/logging.h>
#include <cstring>
#include <iterator>
#include <set>

namespace {
constexpr uint32_t kPlayerSize = 556, kMaxPlayers = 6000;
constexpr uint32_t kIndex = 92, kGameId = 94, kHead = 98, kTeam = 102, kJuniorTeam = 112;
constexpr uint32_t kPosition = 121, kTable = 122;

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

// A bio starts with these face settings (sub_82B229C0). The optional
// face table only overrides them (sub_82AFF878). A full table aborts
// sub_82B37120 after the custom remap but before the bio, AI and gear.
constexpr uint8_t kDefaultFace[] = {0, 0, 0, 9, 0, 0, 0, 0, 4, 0, 0};
constexpr const char* kFaceFields[] = {
    "xohz", "TpVs", "wFGt", "Gdzy", "lhIz", "bRvt", "eiVK", "NtOg", "gFSM", "isZW", "KYFD"};

bool Dense(nhl::tdb::View v) {
  return v.t && v.t->rec_len && !nhl::tdb::Be16(v.db->bytes->data() + v.t->start + 24);
}

// The profile's current team can be zero. Require the live lineup to
// corroborate its junior team, skipping the roster's deleted slots.
bool OnTeam(nhl::tdb::Db& db, uint32_t key, uint32_t team) {
  using namespace nhl::tdb;
  View roster{&db, db.find("rgQY")};
  if (!roster.t || roster.t->rec_len < 2 || !roster.t->fields.contains("TWSX") ||
      !roster.t->fields.contains("BSXd")) return false;
  auto* header = db.bytes->data() + roster.t->start;
  uint16_t slot = Be16(header + 26);
  std::set<uint16_t> deleted;
  for (int i = 0; i < Be16(header + 24); ++i) {
    if (slot >= roster.t->rows || !deleted.insert(slot).second) return false;
    slot = Be16(Rec(db, *roster.t, slot));
  }
  if (slot != 0xFFFF) return false;
  bool found = false;
  for (uint16_t i = 0; i < roster.t->rows; ++i) {
    if (deleted.contains(i) || roster.get(i, "TWSX") != key) continue;
    if (found || roster.get(i, "BSXd") != team) return false;
    found = true;
  }
  return found;
}

// Undo just the incomplete reservation in a private database copy. Reclaim
// one redundant face row so the normal registration can store the pro's face.
bool PrepareRegistration(nhl::tdb::Db& db, uint32_t key, uint32_t team, bool goalie) {
  using namespace nhl::tdb;
  View links{&db, db.find("kKzq")}, faces{&db, db.find("FekM")};
  if (!Dense(links) || !links.t->rows || !Dense(faces) || faces.t->rows != faces.t->room ||
      !links.t->fields.contains("qEfv") || !links.t->fields.contains("qFky") ||
      !faces.t->fields.contains("qEfv") || faces.t->fields.size() != 1 + std::size(kFaceFields) ||
      !OnTeam(db, key, team)) return false;
  for (auto field : kFaceFields)
    if (!faces.t->fields.contains(field)) return false;

  // Only the last link may reference the created pro (raw game ID 0).
  for (uint32_t i = 0; i < links.t->rows; ++i) {
    const bool last = i + 1 == links.t->rows;
    if ((links.get(i, "qEfv") == 0) != last || (links.get(i, "qFky") == key) != last)
      return false;
  }
  for (auto tag : {"MMxP", "wiLv", "kPCA", "CwnF", "lqNn"}) {
    View v{&db, db.find(tag)};
    if (!Dense(v) || !v.t->fields.contains("qEfv")) return false;
    const bool bio = v.t->tag == "MMxP";
    const bool goalieTable = v.t->tag == "kPCA" || v.t->tag == "lqNn";
    if ((bio || goalieTable == goalie) && v.t->rows == v.t->room) return false;
    if (bio && v.t->rows != key) return false;
    for (uint32_t i = 0; i < v.t->rows; ++i) {
      uint32_t id = v.get(i, "qEfv");
      if (id == key || (bio && id != i)) return false;
    }
  }

  uint32_t spare = faces.t->rows;
  for (uint32_t i = 0; i < faces.t->rows; ++i) {
    if (!faces.get(i, "qEfv")) return false;
    bool redundant = true;
    for (size_t j = 0; j < std::size(kFaceFields); ++j) {
      if (faces.get(i, kFaceFields[j]) != kDefaultFace[j]) redundant = false;
    }
    if (redundant) spare = i;
  }
  if (spare == faces.t->rows) return false;
  auto* row = Rec(db, *faces.t, spare);
  std::memmove(row, row + faces.t->rec_len, (faces.t->rows - spare - 1) * faces.t->rec_len);
  --faces.t->rows;
  --links.t->rows;
  Seal(db);
  return true;
}

void RestoreLeaguePro(PPCContext& ctx, uint8_t* base, uint32_t key, uint32_t active) {
  const uint32_t cache = REX_LOAD_U32(0x83BD7188);
  if (!cache || !key || key >= kMaxPlayers || REX_LOAD_U16(active + kGameId) != 0xFFFF ||
      REX_LOAD_U8(active + kTable) != 1 || REX_LOAD_U8(active + kPosition) > 4 ||
      !REX_LOAD_U8(active) || !REX_LOAD_U8(active + 25) ||
      !std::memchr(REX_RAW_ADDR(active), 0, 25) || !std::memchr(REX_RAW_ADDR(active + 25), 0, 25))
    return;
  const uint32_t slots = REX_LOAD_U32(cache + 16);
  if (!slots || !REX_LOAD_U32(cache + 8) || REX_LOAD_U32(cache + 12) != key ||
      REX_LOAD_U16(slots + 2 * key) != 0xFFFF) return;

  const uint32_t team = REX_LOAD_U16(active + kJuniorTeam);
  const auto original = nhl::rosters::ExportDynasty(ctx, base);
  auto edited = original;
  nhl::tdb::Db db;
  if (!nhl::tdb::Parse(edited, db, nullptr) || !nhl::tdb::ChainOk(db) ||
      !PrepareRegistration(db, key, team, REX_LOAD_U8(active + kPosition) == 4) ||
      !nhl::rosters::ImportDynasty(ctx, base, edited)) {
    REXLOG_WARN("[beapro] cannot verify missing league player {}", key);
    return;
  }

  // Register a scratch copy. The game initializes career fields in place.
  rex::CallFrame call(ctx);
  auto& c = call.ctx;
  c.r1.u32 = (c.r1.u32 & ~15u) - 832;
  const uint32_t writer = c.r1.u32 + 128, player = writer + 64;
  std::memcpy(REX_RAW_ADDR(player), REX_RAW_ADDR(active), kPlayerSize);
  REX_STORE_U16(player + kTeam, team);
  c.r3.u32 = writer;
  sub_82B27270(c, base);
  c.r3.u32 = writer;
  c.r4.u32 = player;
  c.r5.u32 = key;
  c.r6.s32 = -1;
  c.r7.u32 = 1;
  sub_82B37120(c, base);
  const bool ok = c.r3.u8 != 0;
  c.r3.u32 = writer;
  sub_82B272D0(c, base);
  auto rebuild = [&] {
    c.r3.u32 = cache;
    sub_82A0DA68(c, base);
  };
  if (ok) rebuild();
  const uint32_t restored = ok ? CreatedPro(base, key) : 0;
  if (!restored || !SameName(base, active, restored) ||
      REX_LOAD_U16(restored + kTeam) != team ||
      REX_LOAD_U16(restored + kHead) != REX_LOAD_U16(active + kHead)) {
    if (nhl::rosters::ImportDynasty(ctx, base, original)) rebuild();
    REXLOG_WARN("[beapro] failed to restore league player {}", key);
    return;
  }
  REXLOG_WARN("[beapro] restored league player {} from the active pro", key);
}
}  // namespace

// Reserve space for actual face overrides during offline roster creation.
// A created pro (ID -1) always needs a row for subsequent edits.
REX_EXTERN(__imp__sub_82B027F0);
extern "C" REX_FUNC(sub_82B027F0) {
  const uint32_t player = ctx.r4.u32;
  if (nhl_gmc32_offline && ctx.r5.s32 >= 0 && player &&
      !std::memcmp(REX_RAW_ADDR(player + 421), kDefaultFace, 7) &&
      !std::memcmp(REX_RAW_ADDR(player + 429), kDefaultFace + 7, 4)) {
    ctx.r3.u32 = 1;
    return;
  }
  __imp__sub_82B027F0(ctx, base);
}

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
  if (saved == key && head) {
    RestoreLeaguePro(ctx, base, key, active);
    return;
  }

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
