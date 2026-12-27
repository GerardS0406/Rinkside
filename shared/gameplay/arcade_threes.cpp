// EASHL uses the joined game's replicated club format. Offline Threes
// activates these rules once both lineups are confirmed.
#include "shared/gameplay/arcade_threes.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include <rex/hook.h>
#include <rex/logging.h>

#include "generated/default/nhllegacy_init.h"
#include "offline/threes/lineup.h"
#include "shared/runtime/guest_memory.h"
#include "online/client/match/match_rules.h"
#include "online/client/netplay/sim_pass.h"
#include "online/client/diagnostics/trajectory_body.h"

REX_EXTERN(__imp__sub_83619A68);
REX_EXTERN(__imp__sub_8358C8C8);
REX_EXTERN(__imp__sub_83481520);
REX_EXTERN(__imp__sub_83486FD0);
REX_EXTERN(__imp__sub_833DBA28);
REX_EXTERN(__imp__sub_83405FD0);
REX_EXTERN(__imp__sub_8289F930);
REX_EXTERN(__imp__sub_833CFBE0);
REX_EXTERN(__imp__sub_83481038);
REX_EXTERN(__imp__sub_83409958);
REX_EXTERN(__imp__sub_83514D50);
REX_EXTERN(__imp__sub_83582C90);

namespace {
// 170 by 75 feet. Move both nets and boards 15 feet toward centre.
using nhl::arcade::kWidth;
using nhl::arcade::kLength;
constexpr float kSideInset = (25.908f - kWidth) / 2;
constexpr float kEndInset = (60.96f - kLength) / 2;

// The guest statically initializes separate copies of the end plane and goal
// line per translation unit (e.g. 8384B830 and 8384B870). The live rink
// builder alone doesn't update the copies read by physics, AI and officials.
constexpr uint32_t kEnds[] = {
    0x83BB871C, 0x83BE0010, 0x83BE0014, 0x83C1E964, 0x83C308D0, 0x83C624B8, 0x83C70F84,
    0x83C72958, 0x83C85BB8, 0x83C8A16C, 0x83C92818, 0x83C95324, 0x83CB5860,
    // Skater and hit reactions, corner geometry (8359E7F0), movement
    // (835CF688), pathing and board occlusion (83658D50 and 83665BC0).
    0x83CBDBC4, 0x83CC88A8, 0x83CD22FC, 0x83CD3E1C, 0x83CD542C, 0x83CE14A4,
    0x83CF3D5C, 0x83CF652C, 0x83D24F84, 0x83D254D4, 0x83D25968, 0x83D2FD88, 0x83D3083C};
constexpr uint32_t kGoals[] = {
    0x83BC42D0, 0x83BEEE78, 0x83C21854, 0x83C2F30C, 0x83C41F34, 0x83C6C3DC,
    0x83C77AA8, 0x83C826F4, 0x83C8801C, 0x83C8F28C, 0x83C9323C, 0x83C97D40,
    0x83CA9E84, 0x83CB3EA0, 0x83CB953C, 0x83CC211C, 0x83CC6AB4, 0x83CCE838,
    0x83CD341C, 0x83CDC754, 0x83CEF324, 0x83CF4C14, 0x83CF8494, 0x83D25028};
constexpr uint32_t kLengthPreset = 0x83AC8AA4;
std::array<uint32_t, std::size(kEnds) + std::size(kGoals) + 1> saved{};
// 8383D818 initializes gDisableStickBoards. 83412C40 uses the live byte
// to mask out stick contact with the boards, independently of body contact.
constexpr uint32_t kDisableStickBoards = 0x83C90290 + 29;
uint8_t saved_stick_setting = 0;
bool resized = false;

void Resize(PPCContext& ctx, uint8_t* base, bool arcade) {
  if (resized == arcade) return;
  size_t i = 0;
  auto set = [&](uint32_t addr, float distance) {
    if (arcade) saved[i] = REX_LOAD_U32(addr);
    REX_STORE_U32(addr, arcade ? std::bit_cast<uint32_t>(distance) : saved[i]);
    ++i;
  };
  if (arcade) saved_stick_setting = REX_LOAD_U8(kDisableStickBoards);
  REX_STORE_U8(kDisableStickBoards, arcade ? 0 : saved_stick_setting);
  set(kLengthPreset, kLength);
  for (auto addr : kEnds) set(addr, kLength / 2);
  for (auto addr : kGoals) set(addr, 27.1526f - kEndInset);
  // Rebuild the rectangles around the goal mouth, the net anchor (used
  // by 83510DB8) and goalie target from the new lines. These initializers
  // write only their own caches. The net's local vertices stay unchanged.
  PPCContext scratch = ctx;
  for (auto init : {sub_83833650, sub_83833678, sub_838336A0, sub_838336D0, sub_838336E8,
                    sub_83833700, sub_83833728, sub_838337C8, sub_838337E8, sub_83833818,
                    sub_8389FC60, sub_8389FC80, sub_838CC810})
    init(scratch, base);
  resized = arcade;
}
constexpr uint32_t kSettings = 0x83C1D218;  // match-local, installed by 828AE490, freed by 8289F930
// The style tables (8331BA24) index High Impact, Simulation and Hardcore
// Simulation in that order. Offline only, use the picker skill (8331B890).
// Online skill comes from the session. Never write either to the profile.
void ApplyMatchRules(uint8_t* base) {
  if (const uint32_t settings = REX_LOAD_U32(kSettings)) {
    if (nhl::threes::Active()) REX_STORE_U32(settings, nhl::threes::Difficulty());
    REX_STORE_U32(settings + 348, 0);  // High Impact
    REX_STORE_U32(settings + 12, 0);   // 834877D8, offside
    REX_STORE_U32(settings + 16, 0);   // 834874C0, icing
  }
}

constexpr uint32_t kRules = 0x83C85EE0;
constexpr uint32_t kGame = 0x83C87508;
constexpr uint32_t kLastWhistle = 0x83C1D220 + 12;  // 83326280, 2 = goal
constexpr uint32_t kPuck = 0x83C1D274;
constexpr uint32_t kTeam = 48, kIndex = 57;
constexpr uint32_t kPlayers = 0x83C1D318;  // indexed by playback object ID
constexpr uint32_t kClubs = 0x83C1D26C;
constexpr uint32_t kDraw = kGame + 12;
// +432 is the period ID. Penalty shots temporarily replace it with a
// special value, so only a completed regular draw consumes an opener.
uint32_t lastDrawPeriod = ~0u;
bool PeriodOpener(uint8_t* base) {
  return REX_LOAD_U32(kGame + 432) != lastDrawPeriod;
}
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

// The team line-change query also controls the fatigue model. 83386B98
// passes the fixed-line flag to both energy drain (8350BD80) and recovery
// (8350B960), including the native no-line-change multiplier while resting.
extern "C" REX_FUNC(sub_83514D50) {
  if (nhl::online::ArcadeThrees()) {
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_83514D50(ctx, base);
}

// Match the native fixed-line path in 833A91C0. Suppress the change
// decision itself, before the outgoing skater starts toward the bench.
extern "C" REX_FUNC(sub_83409958) {
  if (!nhl::online::ArcadeThrees()) __imp__sub_83409958(ctx, base);
}

namespace {
float ReadFloat(uint8_t* base, uint32_t addr) {
  return std::bit_cast<float>(REX_LOAD_U32(addr));
}

void WriteFloat(uint8_t* base, uint32_t addr, float value) {
  REX_STORE_U32(addr, std::bit_cast<uint32_t>(value));
}

constexpr float kCornerRadius = 8.5344f;  // 28 ft
constexpr float kSide = kWidth / 2 - kCornerRadius;
constexpr float kEnd = kLength / 2 - kCornerRadius;

float ContactRadius(float dz) {
  return kCornerRadius - (0.78f + 0.20f * std::min(1.f, std::abs(dz) / kCornerRadius));
}

// A pin can release several successive animation samples towards centre.
// Measure from the previous contact, not the proposed endpoint. Bound just
// the separating component so a skater can still carry speed along the wall.
struct BoardRelease {
  static constexpr float kRange = 5.f;
  float nx = 0, nz = 0, clearance = kCornerRadius, maxStep = 0;

  BoardRelease(uint8_t* base, uint32_t body) {
    const float x = ReadFloat(base, body + 64), z = ReadFloat(base, body + 72);
    const float dx = x - std::clamp(x, -kSide, kSide), dz = z - std::clamp(z, -kEnd, kEnd);
    const float d2 = dx * dx + dz * dz;
    constexpr float edge = kCornerRadius - kRange;
    if (d2 <= edge * edge) return;
    const float distance = std::sqrt(d2);
    nx = dx / distance;
    nz = dz / distance;
    clearance = kCornerRadius - distance;
    // v² = v0² + 2as, in metres per 30 Hz tick. Allow a small bounce
    // (2.4 m/s) and a full skating stride as the player leaves the wall.
    const float gap = std::max(0.f, ContactRadius(dz) - distance);
    maxStep = std::sqrt(0.08f * 0.08f + 2.f * 0.014f * gap);
  }

  bool Limit(uint8_t* base, uint32_t addr, float originX = 0, float originZ = 0) const {
    const float vx = ReadFloat(base, addr), vz = ReadFloat(base, addr + 8);
    const float excess = (originX - vx) * nx + (originZ - vz) * nz - maxStep;
    if (!(excess > 0)) return false;
    WriteFloat(base, addr, vx + nx * excess);
    WriteFloat(base, addr + 8, vz + nz * excess);
    return true;
  }
};

// SetVelocity also recomputes horizontal speed and heading.
void RefreshVelocity(PPCContext& ctx, uint8_t* base, uint32_t body) {
  PPCContext scratch = ctx;
  scratch.r3.u64 = body;
  scratch.r4.u64 = body + nhl::trajectory::kVelocity;
  sub_8358CAC8(scratch, base);
}

// The skater's contact radius includes room to lean. Project both animation
// samples onto the rounded rink and remove only the outward component of
// motion. Otherwise the next stride can reuse the pre-contact speed.
void ConstrainSkater(PPCContext& ctx, uint8_t* base, uint32_t body) {
  for (const uint32_t offset : {0x30u, 0x40u}) {
    const uint32_t pos = body + offset;
    const float x = ReadFloat(base, pos), z = ReadFloat(base, pos + 8);
    const float dx = x - std::clamp(x, -kSide, kSide), dz = z - std::clamp(z, -kEnd, kEnd);
    const float limit = ContactRadius(dz);
    const float squared = dx * dx + dz * dz;
    if (!(squared > limit * limit)) continue;
    const float distance = std::sqrt(squared);
    const float nx = dx / distance, nz = dz / distance;
    const float push = distance - limit;
    WriteFloat(base, pos, x - nx * push);
    WriteFloat(base, pos + 8, z - nz * push);
    if (offset != nhl::trajectory::kPosition) continue;
    const uint32_t vel = body + nhl::trajectory::kVelocity;
    const float vx = ReadFloat(base, vel), vz = ReadFloat(base, vel + 8);
    const float outward = vx * nx + vz * nz;
    if (outward <= 0) continue;
    WriteFloat(base, vel, vx - nx * outward);
    WriteFloat(base, vel + 8, vz - nz * outward);
    RefreshVelocity(ctx, base, body);
  }
}
// The draw holds the formation before the skating jobs run. Discard
// motion accumulated by those jobs too. 833B7730 stamps the release tick
// in draw+40. Ramp to skating speed over the first strides after release.
void LimitStride(PPCContext& ctx, uint8_t* base, uint32_t body, float maximum) {
  const float vx = ReadFloat(base, body + 80), vz = ReadFloat(base, body + 88);
  const float speed2 = vx * vx + vz * vz;
  if (speed2 > maximum * maximum) {
    const float ratio = maximum / std::sqrt(speed2);
    WriteFloat(base, body + 80, vx * ratio);
    WriteFloat(base, body + 88, vz * ratio);
    RefreshVelocity(ctx, base, body);
  }
  const float x = ReadFloat(base, body + 64), z = ReadFloat(base, body + 72);
  const float dx = ReadFloat(base, body + 48) - x, dz = ReadFloat(base, body + 56) - z;
  const float step2 = dx * dx + dz * dz;
  if (step2 > maximum * maximum) {
    const float ratio = maximum / std::sqrt(step2);
    WriteFloat(base, body + 48, x + dx * ratio);
    WriteFloat(base, body + 56, z + dz * ratio);
  }
}

void ResolveSkater(PPCContext& ctx, uint8_t* base, uint32_t body, uint32_t animationVelocity = 0) {
  const BoardRelease release(base, body);
  if (release.clearance < BoardRelease::kRange) {
    release.Limit(base, body + 48, ReadFloat(base, body + 64), ReadFloat(base, body + 72));
    if (release.Limit(base, body + 80)) RefreshVelocity(ctx, base, body);
    // A stale velocity can be restored even when the pose didn't move.
    if (animationVelocity) release.Limit(base, animationVelocity);
  }
  ConstrainSkater(ctx, base, body);
  if (release.clearance < 1.5f) LimitStride(ctx, base, body, 0.50f);
}

bool OnIceSkater(uint8_t* base, uint32_t body) {
  if (REX_LOAD_U32(body) != nhl::trajectory::kSkelVtable) return false;
  const uint32_t player = REX_LOAD_U32(body + 0xC0);
  if (!player || REX_LOAD_U8(player + kIndex) >= 40) return false;
  const unsigned team = REX_LOAD_U8(player + kTeam);
  if (team > 1) return false;
  const uint32_t club = REX_LOAD_U32(kClubs + 4 * team);
  for (int slot = 1; club && slot < 7; ++slot)
    if (REX_LOAD_U32(club + 424 + 4 * slot) == player) return true;
  return false;
}

// Playback can already have the uncorrected release queued. During separation
// keep its root between the two physical samples along the normal. Leave the
// interpolation along the wall and the relative bone transforms alone.
void AlignRelease(uint8_t* base, unsigned id, uint32_t root, float& tx, float& tz) {
  const uint32_t player = REX_LOAD_U32(kPlayers + 4 * id);
  const uint32_t body = player ? REX_LOAD_U32(player + 32) : 0;
  if (!body || !OnIceSkater(base, body)) return;
  const BoardRelease wall(base, body);
  if (wall.clearance >= BoardRelease::kRange) return;
  auto separation = [&](uint32_t pos) {
    return (ReadFloat(base, body + 64) - ReadFloat(base, pos)) * wall.nx +
           (ReadFloat(base, body + 72) - ReadFloat(base, pos + 8)) * wall.nz;
  };
  const float step = separation(body + 48);
  if (step < 0) return;
  const float visual = separation(root);
  const float excess = visual - std::clamp(visual, -0.02f, step + 0.02f);
  tx = excess * wall.nx;
  tz = excess * wall.nz;
}

}  // namespace

// Both the collision job (8342CAE8) and animation update (83357F60)
// publish a copy of the pose root through SetPosition. Waiting for AI0
// leaves the pose outside the wall and feeds that error into recovery.
extern "C" REX_FUNC(sub_8358C8C8) {
  const uint32_t body = ctx.r3.u32;
  __imp__sub_8358C8C8(ctx, base);
  if (!resized) return;
  const bool animation = ctx.lr == 0x83357F64;
  if (!animation && ctx.lr != 0x8342CAEC) return;
  if (!ReadPlayState(base).live() || Attempt(base) || !OnIceSkater(base, body)) return;

  // Each caller copies translation from its root transform at +32.
  // The remaining joints are local to it. Preserve height and rotation.
  const uint32_t root = (animation ? ctx.r30.u32 : ctx.r31.u32) + 32;
  const uint32_t animationVelocity = animation ? REX_LOAD_U32(ctx.r31.u32 + 64) + 1408 : 0;
  ResolveSkater(ctx, base, body, animationVelocity);
  const float x = ReadFloat(base, body + 48), z = ReadFloat(base, body + 56);
  if (x == ReadFloat(base, root) && z == ReadFloat(base, root + 8)) return;
  WriteFloat(base, root, x);
  WriteFloat(base, root + 8, z);

  // 8342CCA4 derives the recovery velocity from the two trajectory samples.
  // 83357F80 instead restores it from the animation cache immediately after
  // this call. Give that restore the corrected displacement as well.
  if (animationVelocity) {
    WriteFloat(base, animationVelocity, x - ReadFloat(base, body + 64));
    WriteFloat(base, animationVelocity + 8, z - ReadFloat(base, body + 72));
  }
}

// Playback can have a complete world-space pose queued before SetPosition
// runs. Keep that pose inside the same boards too. As in Jailbreak, the
// skinning job retains the matrix pointer, so use persistent guest storage
// and return the original records to playback immediately after submission.
extern "C" REX_FUNC(sub_83619A68) {
  if (!nhl::online::ArcadeThrees() || !ReadPlayState(base).live())
    return __imp__sub_83619A68(ctx, base);
  const uint32_t service = REX_LOAD_U32(0x83B6DDE8);
  if (!service) return __imp__sub_83619A68(ctx, base);

  constexpr unsigned bones = 174, bytes = bones * 64;
  static uint32_t scratch = 0;
  std::array<uint32_t, 40> originals{};
  for (unsigned id = 0; id < originals.size(); ++id) {
    if (id % 20 >= 18) continue;
    const uint32_t record = service + 10256 + 144 * id;
    if (REX_LOAD_U32(record + 12) != 2) continue;
    const uint32_t pose = REX_LOAD_U32(record + 128);
    if (!pose) continue;

    // Root, pelvis and both shoulders. Move the whole pose, stick included,
    // by one translation so a leaning or falling skater stays articulated.
    float tx = 0, tz = 0;
    if (!Attempt(base)) AlignRelease(base, id, pose + 64 + 48, tx, tz);
    for (unsigned joint : {1u, 2u, 80u, 111u}) {
      const uint32_t at = pose + 64 * joint + 48;
      const float x = ReadFloat(base, at) + tx, z = ReadFloat(base, at + 8) + tz;
      const float dx = x - std::clamp(x, -kSide, kSide), dz = z - std::clamp(z, -kEnd, kEnd);
      const float radius = kCornerRadius - (joint == 1 ? 0.78f : 0.28f);
      const float dist2 = dx * dx + dz * dz;
      if (!(dist2 > radius * radius)) continue;
      const float scale = radius / std::sqrt(dist2) - 1;
      tx += dx * scale;
      tz += dz * scale;
    }
    if (tx == 0 && tz == 0) continue;
    if (!scratch) scratch = nhl::guest::GuestAlloc(bytes * originals.size());
    if (!scratch) break;
    const uint32_t copy = scratch + bytes * id;
    std::memcpy(base + copy, base + pose, bytes);
    for (unsigned joint = 1; joint < bones; ++joint) {
      const uint32_t at = copy + 64 * joint + 48;
      WriteFloat(base, at, ReadFloat(base, at) + tx);
      WriteFloat(base, at + 8, ReadFloat(base, at + 8) + tz);
    }
    originals[id] = pose;
    REX_STORE_U32(record + 128, copy);
  }
  __imp__sub_83619A68(ctx, base);
  for (unsigned id = 0; id < originals.size(); ++id)
    if (originals[id]) REX_STORE_U32(service + 10256 + 144 * id + 128, originals[id]);
}

namespace nhl::arcade {
void ResolveBoardContact(PPCContext& ctx, uint8_t* base) {
  if (!resized || Attempt(base)) return;
  const auto state = ReadPlayState(base);
  const bool hold = state.sitcom == 3 && REX_LOAD_U32(kDraw + 60) == 2 && !PeriodOpener(base);
  if (!state.live() && !hold) return;
  const uint32_t age = REX_LOAD_U32(kGame + 168) - REX_LOAD_U32(kDraw + 40);
  // The contested drop clears last_team. Only possession restarts use
  // the acceleration limit, in metres per tick at 30 simulation Hz.
  const bool start = state.live() && age < 30 && last_team >= 0;
  for (int team = 0; team < 2; ++team) {
    const uint32_t club = REX_LOAD_U32(kClubs + 4 * team);
    for (int slot = 1; club && slot < 7; ++slot) {
      const uint32_t player = REX_LOAD_U32(club + 424 + 4 * slot);
      const uint32_t body = player ? REX_LOAD_U32(player + 32) : 0;
      if (!body || REX_LOAD_U32(body) != nhl::trajectory::kSkelVtable) continue;
      if (hold || start) {
        LimitStride(ctx, base, body, hold ? 0.f : 0.014f * age);
      }
      ResolveSkater(ctx, base, body);
    }
  }
}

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
  // scoring area. Keep advantage until a touch (83487140) or whistle.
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
    if (!Attempt(base)) {
      // Centre indices into the horizontal and longitudinal spot tables.
      REX_STORE_U32(kDraw + 52, 1);
      REX_STORE_U32(kDraw + 56, 2);
    }
    ApplyMatchRules(base);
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
    // Any whistle ends advantage. 83485F90 emits its own reason 4
    // whistle. Let that single call through without awarding twice.
    if (ctx.r4.u32 != 4 && REX_LOAD_U8(kRules + 68) && !Attempt(base)) {
      const uint32_t offender = REX_LOAD_U32(kRules + 80), shooter = REX_LOAD_U32(kRules + 84);
      const int type = REX_LOAD_U8(kRules + 67);
      if (offender && shooter && Allowed(type)) {
        REXLOG_INFO("[arcade] whistle {} ends advantage for penalty {}", ctx.r4.u32, type);
        ctx.r4.u64 = offender;
        ctx.r5.u64 = shooter;
        ctx.r6.u64 = type;
        return sub_83485F90(ctx, base);
      }
    }
  }
  __imp__sub_83481038(ctx, base);
}

// Phase 1 uses the same placement routine for each on-ice player. Supply
// the formation before the guest commits trajectories and animation poses.
extern "C" REX_FUNC(sub_833CFBE0) {
  const uint32_t draw = ctx.r3.u32, player = ctx.r4.u32, pos = ctx.r5.u32;
  __imp__sub_833CFBE0(ctx, base);
  if (!nhl::online::ArcadeThrees() || draw != kDraw || Attempt(base)) return;
  const int team = REX_LOAD_U8(player + kTeam);
  if (team > 1) return;
  const uint32_t club = REX_LOAD_U32(kClubs + 4 * team);
  if (!club) return;
  const float attack = std::bit_cast<float>(REX_LOAD_U32(club + 196));
  if (std::abs(attack) != 1.f) return;
  if (player == Slot(base, team, 0)) {
    // Centre draws use a fixed formation, even when the goal planes move.
    // Start in front of the new net on the opener and after every whistle.
    REX_STORE_U32(pos, 0);
    REX_STORE_U32(pos + 8, std::bit_cast<uint32_t>(-attack * (25.2349f - kEndInset)));
    return;
  }
  if (PeriodOpener(base)) return;
  const bool defence = player == Slot(base, team, 1) || player == Slot(base, team, 2);
  const bool centre = player == Slot(base, team, 4);
  const bool wing = player == Slot(base, team, 3);
  if (!defence && !centre && !wing && player != Slot(base, team, 5)) return;
  const bool left = wing || (centre && !Slot(base, team, 3));
  const float side = defence ? 0.f : (left ? -1.f : 1.f) * attack * (kWidth / 2 - 1.5f);
  REX_STORE_U32(pos, std::bit_cast<uint32_t>(side));
  REX_STORE_U32(pos + 8, std::bit_cast<uint32_t>(-attack * (defence ? 6.f : 1.5f)));
}

// Use the game's skip request only from the broadcast readiness check.
// Leave the goal story to normal replay playback and controller skips.
REX_EXTERN(__imp__sub_8330C9B0);
extern "C" REX_FUNC(sub_8330C9B0) {
  if (ctx.lr == 0x834D536C && nhl::online::ArcadeThrees()) {
    const auto state = REX_LOAD_U32(0x83C1D220);
    if (state == 1 || (state == 10 && REX_LOAD_U32(kLastWhistle) != 2)) {
      ctx.r3.u64 = 1;
      return;
    }
  }
  __imp__sub_8330C9B0(ctx, base);
}

// One referee drop and centre contest at the start of each period.
extern "C" REX_FUNC(sub_833DBA28) {
  if (nhl::online::ArcadeThrees() && !Attempt(base)) {
    lastDrawPeriod = REX_LOAD_U32(kGame + 432);
    restart_team = last_team = -1;
    if (const uint32_t st = REX_LOAD_U32(kSettings))
      REXLOG_INFO("[arcade] style {} skill {}", REX_LOAD_U32(st + 348), REX_LOAD_U32(st));
    REXLOG_INFO("[arcade] opening faceoff for period {}", lastDrawPeriod);
  }
  __imp__sub_833DBA28(ctx, base);
}

// The draw animation advances every tick, even while the clock is stopped.
// Hold the same skating pose and zero its trajectory through the camera cut.
static void PlaceFormation(PPCContext& ctx, uint8_t* base, uint32_t draw) {
  for (int side = 0; side < 2; ++side) {
    for (int slot = 0; slot <= 5; ++slot) {
      if (const uint32_t skater = Slot(base, side, slot)) {
        if (slot) {
          REX_STORE_U32(skater + 144, 0);
          ctx.r3.u64 = skater;
          sub_835CD258(ctx, base);
        }
        // 8358C840 resets the vectors, but 8358C9A0 immediately rebuilds
        // them from cached speed when 833CFFF8 sets the new heading.
        const uint32_t body = REX_LOAD_U32(skater + 32);
        if (body) REX_STORE_U32(body + 144, 0);
        ctx.r3.u64 = draw;
        ctx.r4.u64 = skater;
        sub_833CFFF8(ctx, base);
      }
    }
  }
}

// Run from the existing 833DEAE0 hook, before the guest can hand the puck
// to the official (8330C108), queue his drop, or lock the centres together.
// Preserve the phase-1 checkpoint used by the relay and spectator restore.
bool nhl::arcade::Restart(PPCContext& ctx, uint8_t* base) {
  if (!nhl::online::ArcadeThrees() || Attempt(base) || PeriodOpener(base)) return false;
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
  const int other = last_team < 0 ? 0 : 1 - last_team;
  const int team = restart_team >= 0 && REX_LOAD_U32(kLastWhistle) == 2 ? restart_team : other;
  const uint32_t player = Skater(base, team, true);
  if (!player) return false;
  if (phase == 2) {
    // One second of simulation time for the camera cut. Phase two and
    // the draw timestamp travel in the guest checkpoint with the lineup.
    // 8335EF88 drains a skipped draw synchronously without advancing time.
    const bool drain = uint32_t(ctx.lr) == 0x8335EFAC;
    PlaceFormation(ctx, base, draw);
    if (!drain && REX_LOAD_U32(kGame + 168) - REX_LOAD_U32(draw + 36) < 30) return true;
    restart_team = -1;
    last_team = team;
    ctx.r3.u64 = 0;
    sub_8337DC88(ctx, base);
    ctx.r3.u64 = draw;
    sub_833CDC10(ctx, base);
    ctx.r3.u64 = player;
    sub_83312A48(ctx, base);
    REXLOG_INFO("[arcade] restart team {} player {} owner {}", team, unsigned(REX_LOAD_U8(player + kIndex)),
                REX_LOAD_U32(puck + 180));
    return true;
  }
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
  PlaceFormation(ctx, base, draw);
  for (int side = 0; side < 2; ++side) {
    ctx.r3.u64 = REX_LOAD_U32(kClubs + side * 4);
    sub_8339DE28(ctx, base);
  }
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
  REX_STORE_U32(draw + 60, 2);
  REX_STORE_U32(draw + 36, REX_LOAD_U32(kGame + 168));
  REXLOG_INFO("[arcade] formation ready for team {}", team);
  return true;
}

// Restore even if the online session was cleared before the match destructor.
extern "C" REX_FUNC(sub_8289F930) {
  const bool match = REX_LOAD_U32(ctx.r3.u32 + 64) != 0;
  __imp__sub_8289F930(ctx, base);
  if (match) Resize(ctx, base, false);
}

// The rink builder derives board planes, rounded corners and AI limits from
// the selected preset. Restore the width presets immediately after the build.
extern "C" REX_FUNC(sub_83405FD0) {
  lastDrawPeriod = ~0u;
  last_team = -1;
  restart_team = -1;
  Resize(ctx, base, nhl::online::ArcadeThrees());
  if (!resized) return __imp__sub_83405FD0(ctx, base);
  ApplyMatchRules(base);
  constexpr uint32_t nhl = 0x83AC8A9C, international = 0x83AC8AA0;
  const uint32_t normal = REX_LOAD_U32(nhl), wide = REX_LOAD_U32(international);
  REX_STORE_U32(nhl, std::bit_cast<uint32_t>(kWidth));
  REX_STORE_U32(international, std::bit_cast<uint32_t>(kWidth));
  __imp__sub_83405FD0(ctx, base);
  REX_STORE_U32(nhl, normal);
  REX_STORE_U32(international, wide);
  REXLOG_INFO("[arcade] rink width {} m length {} m goal line {} m", std::bit_cast<float>(REX_LOAD_U32(0x83AC8A28)),
              2 * std::bit_cast<float>(REX_LOAD_U32(0x83C84984)), std::bit_cast<float>(REX_LOAD_U32(0x83C97D40)));
}

// The follow camera clamps its target before smoothing it and computing
// the eye and angles. Presets have independent, sometimes reversed, limits
// in feet. Keep their original distance from each end wall. The caller's
// output is in metres and the camera handles mirroring for the next period.
REX_EXTERN(__imp__sub_8343B6D0);
extern "C" REX_FUNC(sub_8343B6D0) {
  const uint32_t preset = ctx.r4.u32;
  __imp__sub_8343B6D0(ctx, base);
  if (!nhl::online::ArcadeThrees()) return;
  const auto read = [&](uint32_t p) { return std::bit_cast<float>(REX_LOAD_U32(p)); };
  const float a = read(preset + 24) * 0.3048f, b = read(preset + 28) * 0.3048f;
  const float lower = std::min(a, b) + kEndInset, upper = std::max(a, b) - kEndInset;
  if (!(lower < 0.f && upper > 0.f)) return;
  const uint32_t z = ctx.r3.u32 + 8;
  const float original = read(z);
  const float target = std::clamp(original, lower, upper);
  REX_STORE_U32(z, std::bit_cast<uint32_t>(target));
  static const bool trace = [] {
    const char* value = std::getenv("NHL_CAM_PROBE");
    return value && *value && *value != '0';
  }();
  if (trace) {
    static thread_local int last = -2;
    const int edge = original < lower ? -1 : original > upper ? 1 : 0;
    if (edge != last)
      REXLOG_INFO("[cam-probe] Threes limits {:.2f}..{:.2f}, target {:.2f} -> {:.2f}",
                  lower, upper, original, target);
    last = edge;
  }
}

// 83591970 places the bench and 835A3020 updates it during play. Both
// ask for the same seat vector as the animation system (8332F850).
// Move the row with the side boards, preserving the pose and goalie offsets.
extern "C" REX_FUNC(sub_83582C90) {
  const uint32_t seat = ctx.r6.u32;
  __imp__sub_83582C90(ctx, base);
  if (seat >= 14 || !nhl::online::ArcadeThrees()) return;
  const uint32_t pos = ctx.r3.u32;
  const float x = std::bit_cast<float>(REX_LOAD_U32(pos));
  REX_STORE_U32(pos, std::bit_cast<uint32_t>(x - kSideInset));
}

// Transform the in-memory copy of the venue's RW4 geometry. Positions
// are big-endian float3 in centimetres, with Z across the ice. Carry the
// corners in with the boards and taper the displacement out into the stands.
bool nhl::arcade::ResizeVenue(std::vector<uint8_t>& bytes, bool ice) {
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
    // The centre square and its narrow crossing strip have distinct UVs.
    // Identify by extent, since the piece order varies between ice meshes.
    constexpr float halfLogo = kLogoSize * 50.f;
    float extentX = 0, extentZ = 0;
    if (ice && (stride == 44 || stride == 52)) {
      for (size_t j = 0; j < count; ++j) {
        const size_t p = start + stride*j;
        extentX = std::max(extentX, std::abs(std::bit_cast<float>(word(p))));
        extentZ = std::max(extentZ, std::abs(std::bit_cast<float>(word(p+8))));
      }
    }
    const bool logo = extentX > 0 && extentX <= halfLogo && extentZ <= halfLogo;
    for (size_t j = 0; j < count; ++j) {
      const size_t p = start + stride*j;
      const auto put = [&](size_t offset, float f) {
        const uint32_t value = std::bit_cast<uint32_t>(f);
        for (int b = 0; b < 4; ++b) bytes[p+offset+b] = uint8_t(value >> (24 - 8*b));
      };
      const float x = std::bit_cast<float>(word(p)), y = std::bit_cast<float>(word(p+4));
      const float z = std::bit_cast<float>(word(p+8));
      if (!(std::abs(x) < 4000 && std::abs(z) < 1900 && y < 550 && y > -1000)) continue;
      // Translate each corner as a unit, tapering outside the glass.
      const float fade = std::min({1.f, (1900 - std::abs(z)) / 450, (4000 - std::abs(x)) / 750, (550 - y) / 200});
      // Keep full seat spacing and both doors within 35 ft of centre.
      // Shorten the straight runs between the benches and the corner arcs.
      constexpr float benchEnd = 1066.8f, cornerStart = 2194.56f;
      const float shift = std::clamp((std::abs(x) - benchEnd) / (cornerStart - benchEnd), 0.f, 1.f);
      const float nx = x - std::copysign(kEndInset * 100 * fade * shift, x);
      // Keep the badge round on the narrower ice. Take the width
      // out between the badge and the side boards, leaving corners intact.
      const float side = ice && std::abs(x) <= benchEnd
          ? std::clamp((std::abs(z) - halfLogo) / 600.f, 0.f, 1.f)
          : std::min(std::abs(z) / 442.f, 1.f);
      const float nz = z - std::copysign(kSideInset * 100 * fade * side, z);
      put(0, nx);
      put(8, nz);
      // UV3 samples the badge or sheet. UV4 carries the crossing stripe.
      // Leave the reflection and lightmap coordinates alone.
      if (ice && (stride == 36 || stride == 44 || stride == 52)) {
        const float u = std::clamp(0.5f - nx / (kLength * 100), 0.001f, 0.999f);
        const float v = std::clamp(0.5f - nz / (kWidth * 100), 0.001f, 0.999f);
        put(12, v);
        put(16, u);
        if (logo) {
          put(36, 0.5f - nx / (2 * halfLogo));
          put(40, 0.5f - nz / (2 * halfLogo));
          if (stride == 52) put(48, v);
        } else if (stride >= 44) {
          put(36, v);
          put(40, u);
        }
      }
      changed = true;
    }
  }
  if (changed) REXLOG_INFO("[arcade] adjusted {} geometry", ice ? "ice" : "stadium");
  return changed;
}
