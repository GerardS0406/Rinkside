// Arcade Threes is a club match. The room chooses the search, but only the joined
// game's replicated format selects these rules on the simulation thread.
#include "shared/gameplay/arcade_threes.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <utility>

#include <rex/hook.h>
#include <rex/logging.h>

#include "generated/default/nhllegacy_init.h"
#include "online/client/match/match_rules.h"

REX_EXTERN(__imp__sub_83481520);
REX_EXTERN(__imp__sub_83486FD0);
REX_EXTERN(__imp__sub_833DBA28);
REX_EXTERN(__imp__sub_83405FD0);
REX_EXTERN(__imp__sub_833CFBE0);
REX_EXTERN(__imp__sub_83481038);

namespace {
constexpr float kWidth = 22.86f;  // 75 feet, keep the regulation goal lines and corner radius
constexpr uint32_t kSettings = 0x83C1D218;  // match-local, installed by 828AE490, freed by 8289F930
constexpr uint32_t kRules = 0x83C85EE0;
constexpr uint32_t kGame = 0x83C87508;
constexpr uint32_t kLastWhistle = 0x83C1D220 + 12;  // 83326280, 2 = goal
constexpr uint32_t kPuck = 0x83C1D274;
constexpr uint32_t kTeam = 48, kIndex = 57;
constexpr uint32_t kClubs = 0x83C1D26C;
constexpr uint32_t kDraw = kGame + 12;
bool opening = true;
int restart_team = -1;
int last_team = -1;

bool Attempt(uint8_t* base) {
  const uint32_t phase = REX_LOAD_U32(kGame + 432);
  return phase == 238 || phase == 255 || REX_LOAD_U8(kGame + 440);  // 83403848
}

uint32_t Slot(uint8_t* base, int team, int slot) {
  return REX_LOAD_U32(kGame + 216 + 4 * (6 * team + slot));
}

// The same position slots as overtime.cpp. The club may skate either handedness.
uint32_t Skater(uint8_t* base, int team, bool defence_first) {
  constexpr int defence[] = {1, 2, 4, 3, 5};  // LD, RD, C, LW, RW
  constexpr int forward[] = {4, 3, 5, 1, 2};
  for (int slot : (defence_first ? defence : forward)) {
    const uint32_t player = Slot(base, team, slot);
    if (player && REX_LOAD_U8(player + kTeam) == team && REX_LOAD_U8(player + kIndex) < 40) return player;
  }
  return 0;
}

// Penalty names in the guest table at 839C9A20. Obstruction variants have
// their own entries and are outside this format's four calls.
bool Allowed(int type) {
  return type == 7 || type == 17 || type == 24 || type == 26;  // delay, hook, slash, trip
}
}  // namespace

namespace nhl::arcade {
void Goal(uint8_t* base, uint32_t scorer) {
  const int team = REX_LOAD_U8(scorer + kTeam);
  if (team < 2) restart_team = 1 - team;
}

// Both ordinary calls (83485BD0) and the game's breakaway path (83481520)
// arrive with r4 offender, r5 victim, r6 penalty flags, r7 infraction.
// Use the native delayed-shot path. It handles advantage, the whistle, shooter
// control and the one-on-one play without adding a penalty to the box.
void Penalty(PPCContext& ctx, uint8_t* base) {
  const uint32_t offender = ctx.r4.u32;
  if (!offender || !Allowed(ctx.r7.s32) || REX_LOAD_U8(kRules + 68)) return;
  const int team = REX_LOAD_U8(offender + kTeam);
  if (team > 1 || Attempt(base)) return;
  // Delay of game has no victim. Use the opposing centre, then another skater.
  uint32_t shooter = ctx.r5.u32;
  if (!shooter || REX_LOAD_U8(shooter + kTeam) != 1 - team || REX_LOAD_U32(shooter + 40) != 0)
    shooter = Skater(base, 1 - team, false);
  if (!shooter) return;
  ctx.r5.u64 = shooter;
  ctx.r6.u64 = 0x80;  // shot only, as tested by 83487CC0
  REXLOG_INFO("[arcade] penalty {} on team {}, shot for player {}", ctx.r7.s32, team, unsigned(REX_LOAD_U8(shooter + kIndex)));
  __imp__sub_83481520(ctx, base);
  // 83488C00 normally ends a breakaway after one second outside the
  // scoring area. A stick foul can happen anywhere. Keep advantage until
  // 83487140 sees the offending team touch it (or play otherwise stops).
  REX_STORE_U32(kRules + 72, 0x7FFFFFFF);
}
}  // namespace nhl::arcade

extern "C" REX_FUNC(sub_83481520) {
  if (nhl::online::ArcadeThrees()) return nhl::arcade::Penalty(ctx, base);
  __imp__sub_83481520(ctx, base);
}

// Faceoff rules reset. Use the game's Off settings for both AI and officials,
// including its hybrid icing path. This is the match's copy, not the profile.
extern "C" REX_FUNC(sub_83486FD0) {
  if (nhl::online::ArcadeThrees()) {
    if (!opening && !Attempt(base)) {
      // Centre indices into the horizontal and longitudinal spot tables.
      REX_STORE_U32(kDraw + 52, 1);
      REX_STORE_U32(kDraw + 56, 2);
    }
    if (const uint32_t settings = REX_LOAD_U32(kSettings)) {
      REX_STORE_U32(settings + 12, 0);  // 834877D8, offside
      REX_STORE_U32(settings + 16, 0);  // 834874C0, icing
    }
  }
  __imp__sub_83486FD0(ctx, base);
}

// Preserve the last possession across the whistle. A goal takes precedence.
// On a cover the attacking side gets the puck back at centre.
extern "C" REX_FUNC(sub_83481038) {
  if (nhl::online::ArcadeThrees()) {
    if (const uint32_t puck = REX_LOAD_U32(kPuck)) {
      const uint32_t owner = REX_LOAD_U32(puck + 180);
      if (owner < 40) last_team = owner / 20;
    }
  }
  __imp__sub_83481038(ctx, base);
}

// Phase 1 uses the same placement routine for each on-ice player. Supply
// the formation before the guest commits trajectories and animation poses.
extern "C" REX_FUNC(sub_833CFBE0) {
  const uint32_t draw = ctx.r3.u32, player = ctx.r4.u32, pos = ctx.r5.u32;
  __imp__sub_833CFBE0(ctx, base);
  if (!nhl::online::ArcadeThrees() || opening || draw != kDraw || Attempt(base)) return;
  const int team = REX_LOAD_U8(player + kTeam);
  if (team > 1) return;
  const uint32_t club = REX_LOAD_U32(kClubs + 4 * team);
  if (!club) return;
  const float attack = std::bit_cast<float>(REX_LOAD_U32(club + 196));
  if (std::abs(attack) != 1.f) return;
  if (player == Slot(base, team, 0)) {
    // Skipping a goal cut-in can leave the goalie on the dot until this
    // placement. Use the regular centre-draw crease depth in that case.
    const float depth = std::bit_cast<float>(REX_LOAD_U32(pos + 8));
    if (-attack * depth < 20.f) {
      REX_STORE_U32(pos, 0);
      REX_STORE_U32(pos + 8, std::bit_cast<uint32_t>(-attack * 25.2349f));
    }
    return;
  }
  const bool defence = player == Slot(base, team, 1) || player == Slot(base, team, 2);
  const bool centre = player == Slot(base, team, 4);
  const bool wing = player == Slot(base, team, 3);
  if (!defence && !centre && !wing && player != Slot(base, team, 5)) return;
  const bool left = wing || (centre && !Slot(base, team, 3));
  const float side = defence ? 0.f : (left ? -1.f : 1.f) * attack * (kWidth / 2 - 1.5f);
  REX_STORE_U32(pos, std::bit_cast<uint32_t>(side));
  REX_STORE_U32(pos + 8, std::bit_cast<uint32_t>(-attack * (defence ? 6.f : 1.5f)));
}

// Only the opener goes through the referee drop and centre contest.
extern "C" REX_FUNC(sub_833DBA28) {
  if (nhl::online::ArcadeThrees() && !Attempt(base)) {
    opening = false;
    REXLOG_INFO("[arcade] opening faceoff");
  }
  __imp__sub_833DBA28(ctx, base);
}

// Run from the existing 833DEAE0 hook, before the guest can hand the puck
// to the official (8330C108), queue his drop, or lock the centres together.
// Preserve the phase-1 checkpoint used by the relay and spectator restore.
bool nhl::arcade::Restart(PPCContext& ctx, uint8_t* base) {
  if (!nhl::online::ArcadeThrees() || opening || Attempt(base)) return false;
  const uint32_t draw = ctx.r3.u32;
  if (draw != kDraw) return false;
  const uint32_t phase = REX_LOAD_U32(draw + 60);
  if (phase == 0) {
    REX_STORE_U32(draw + 60, 1);
    sub_82DC7488(ctx, base);
    REX_STORE_U32(draw + 36, ctx.r3.u32);
    sub_833FCF40(ctx, base);
    sub_833FCF80(ctx, base);
    return true;
  }
  const uint32_t puck = REX_LOAD_U32(kPuck);
  if (!puck) return false;
  const int conceding = std::exchange(restart_team, -1);
  const int other = last_team < 0 ? 0 : 1 - last_team;
  const int team = conceding >= 0 && REX_LOAD_U32(kLastWhistle) == 2 ? conceding : other;
  const uint32_t player = Skater(base, team, true);
  if (!player) return false;
  last_team = team;
  // Reset the rules and line state even when presentation skipped to
  // a later phase. The normal setup also sends a centre matchup event
  // and moves the referee to the dot. Neither belongs on a free start.
  REX_STORE_U32(draw + 40, uint32_t(-1));
  REX_STORE_U32(draw + 44, uint32_t(-1));
  REX_STORE_U32(draw + 48, uint32_t(-1));
  sub_834096A0(ctx, base);
  sub_835841D0(ctx, base);
  sub_83486FD0(ctx, base);
  ctx.r3.u64 = 1;
  sub_83528DC8(ctx, base);
  const uint32_t world = REX_LOAD_U32(0x83C1E89C);
  const uint32_t official = world ? REX_LOAD_U32(world + 164) : 0;
  if (official) {
    ctx.r3.u64 = official;
    ctx.f1.f64 = kWidth / 2 - 1.f;
    ctx.f2.f64 = 7.f;
    sub_833B7428(ctx, base);
  }
  for (int side = 0; side < 2; ++side) {
    for (int slot = 0; slot <= 5; ++slot) {
      if (const uint32_t skater = Slot(base, side, slot)) {
        ctx.r3.u64 = draw;
        ctx.r4.u64 = skater;
        sub_833CFFF8(ctx, base);
      }
    }
  }
  for (int side = 0; side < 2; ++side) {
    ctx.r3.u64 = REX_LOAD_U32(kClubs + side * 4);
    sub_8339DE28(ctx, base);
  }
  ctx.r3.u64 = 0;
  sub_8337DC88(ctx, base);
  ctx.r3.u64 = draw;
  // Native free play releases every skater from the faceoff state and
  // resets their actions. GAME_ON alone leaves the players locked.
  sub_833CDC10(ctx, base);

  // Set current and previous position and clear velocity before pickup.
  // An ownership change alone leaves the physical puck at centre.
  const uint32_t body = REX_LOAD_U32(player + 32);
  const float z = std::bit_cast<float>(REX_LOAD_U32(body + 56));
  ctx.r3.u64 = puck;
  ctx.f1.f64 = std::bit_cast<float>(REX_LOAD_U32(body + 48));
  ctx.f2.f64 = z - std::copysign(0.75f, z);
  sub_833B7428(ctx, base);
  REX_STORE_U8(puck + 240, 0);
  REX_STORE_U32(puck + 44, 0);
  ctx.r3.u64 = player;
  sub_83312A48(ctx, base);
  REXLOG_INFO("[arcade] restart team {} player {} owner {}", team, unsigned(REX_LOAD_U8(player + kIndex)),
              REX_LOAD_U32(puck + 180));
  return true;
}

// The rink builder derives board planes, rounded corners and AI limits from
// the selected preset. Restore the input constants immediately after the build.
extern "C" REX_FUNC(sub_83405FD0) {
  opening = true;
  last_team = -1;
  restart_team = -1;
  if (!nhl::online::ArcadeThrees()) return __imp__sub_83405FD0(ctx, base);
  constexpr uint32_t nhl = 0x83AC8A9C, international = 0x83AC8AA0;
  const uint32_t normal = REX_LOAD_U32(nhl), wide = REX_LOAD_U32(international);
  REX_STORE_U32(nhl, std::bit_cast<uint32_t>(kWidth));
  REX_STORE_U32(international, std::bit_cast<uint32_t>(kWidth));
  __imp__sub_83405FD0(ctx, base);
  REX_STORE_U32(nhl, normal);
  REX_STORE_U32(international, wide);
  REXLOG_INFO("[arcade] rink width {} m", std::bit_cast<float>(REX_LOAD_U32(0x83AC8A28)));
}

// Transform the in-memory copy of the venue's RW4 geometry. Positions
// are big-endian float3 in centimetres, with Z across the ice. Carry the
// corners in with the boards and taper the displacement out into the stands.
bool nhl::arcade::NarrowRink(std::vector<uint8_t>& bytes, bool ice) {
  if (bytes.size() < 72 || std::memcmp(bytes.data(), "\x89RW4xb2\0", 8)) return false;
  const auto word = [&](size_t p) {
    return (uint32_t(bytes[p]) << 24) | (uint32_t(bytes[p+1]) << 16) |
           (uint32_t(bytes[p+2]) << 8) | uint32_t(bytes[p+3]);
  };
  const size_t table = word(48), entries = word(32), data = word(68);
  if (table > bytes.size() || entries > (bytes.size() - table) / 24 || data > bytes.size()) return false;
  bool changed = false;
  for (size_t i = 1; i < entries; ++i) {
    const size_t entry = table + 24 * i;
    // Vertex buffer, preceding resource and referenced vertex declaration.
    if (word(entry+20) != 0x20005 || word(entry-4) != 0x10031) continue;
    const size_t desc = word(entry);
    if (desc > bytes.size()-44 || word(entry+8) < 44) continue;
    const size_t stride = word(desc+32) >> 16, count = word(desc+36), index = word(desc+40);
    if (index >= entries || stride < 12) continue;
    const size_t decl = table + 24 * index, fmt = word(decl);
    if (word(decl+20) != 0x20004 || fmt > bytes.size()-24 || word(fmt+16) != 0 || word(fmt+20) != 0x002A23B9)
      continue;
    const size_t start = data + word(entry-24), size = word(entry-16);
    if (start > bytes.size() || size > bytes.size()-start || count > size/stride) continue;
    for (size_t j = 0; j < count; ++j) {
      const size_t p = start + stride*j + 8;
      const float z = std::bit_cast<float>(word(p)), y = std::bit_cast<float>(word(p-4));
      const float distance = std::abs(z);
      if (!std::isfinite(z) || !std::isfinite(y) || distance > 1900 || y > 550) continue;
      // Leave the separate centre logo and ad quads in place.
      if (ice && count <= 6 && distance < 1050) continue;
      constexpr float inset = (25.908f - kWidth) * 50;
      const float fade = std::min({1.f, distance / 442, (1900 - distance) / 450, (550 - y) / 200});
      const uint32_t value = std::bit_cast<uint32_t>(z - std::copysign(inset * fade, z));
      for (int b = 0; b < 4; ++b) bytes[p+b] = uint8_t(value >> (24 - 8*b));
      changed = true;
    }
  }
  if (changed) REXLOG_INFO("[arcade] adjusted {} geometry", ice ? "ice" : "stadium");
  return changed;
}
