// Mid-match join, probe (documentation/online/mid-match-join.md "Not built" 2): NHL_MIDJOIN_PROBE=1 logs, at
// every FACEOFF enter and around every drop, the state a slot hand-back must set: the
// QueueManager's slot list and checker, the input system's flag entries, both lineups and the
// controllers. Off, nothing runs.
#include <cstdint>
#include <cstdlib>
#include <string>

#include <fmt/format.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"
#include "online/client/spectating/midjoin.h"

namespace {

constexpr uint32_t kGameData = 0x83BFE99C;     // u32: gd (+0x68 / +0x6C the lineups, +0xA4 local index)
constexpr uint32_t kFacade = 0x83C175CC;       // u32: the 'OnlineGame' facade (+0x10 QueueManager)
constexpr uint32_t kInputSystem = 0x83D18BE8;  // u32: NHLInputSystem
constexpr uint32_t kLocalSlot = 0x83D18BF1;    // u8

const bool g_on = [] {
  const char* v = std::getenv("NHL_MIDJOIN_PROBE");
  return v && *v == '1';
}();

std::string Hex(uint8_t* base, uint32_t at, uint32_t n) {
  std::string s;
  for (uint32_t i = 0; i < n; ++i) s += fmt::format("{:02x}", REX_LOAD_U8(at + i));
  return s;
}

}  // namespace

namespace nhl::midjoin {

void Dump(uint8_t* base, const char* why) {
  if (!g_on) return;
  const uint32_t facade = REX_LOAD_U32(kFacade);
  const uint32_t qm = facade ? REX_LOAD_U32(facade + 0x10) : 0;
  const uint32_t gd = REX_LOAD_U32(kGameData);
  const uint32_t nis = REX_LOAD_U32(kInputSystem);
  REXLOG_INFO("[midjoin] {}: facade {:08X} (+8 {}) qm {:08X} gd {:08X} local slot {} index {}", why, facade,
              facade ? REX_LOAD_U32(facade + 8) : 0, qm, gd, REX_LOAD_U8(kLocalSlot), gd ? REX_LOAD_U32(gd + 0xA4) : 0);
  if (qm) {
    std::string slots;
    for (uint32_t i = 0; i < 12; ++i) slots += fmt::format(" {}", int32_t(REX_LOAD_U32(qm + 0x4C + 4 * i)));
    REXLOG_INFO("[midjoin] {}: qm +4 {} +0x3C {} +0x40 {} +0x44 {} slots{} checker {} +0x88 {} +0x94 {} +0xD8C {}", why,
                REX_LOAD_U8(qm + 4), REX_LOAD_U32(qm + 0x3C), REX_LOAD_U8(qm + 0x40), REX_LOAD_U32(qm + 0x44), slots,
                int32_t(REX_LOAD_U32(qm + 0xD74)), Hex(base, qm + 0x88, 12), Hex(base, qm + 0x94, 12),
                REX_LOAD_U8(qm + 0xD8C));
    // The per-slot input queues (QM+8 + 4 x slot) and what they point at.
    for (uint32_t i = 0; i < 12; ++i) {
      const uint32_t q = REX_LOAD_U32(qm + 8 + 4 * i);
      if (!q) continue;
      const uint32_t vt = REX_LOAD_U32(q);
      REXLOG_INFO("[midjoin] {}: queue {} at {:08X}: {} vtable {:08X}: {}", why, i, q, Hex(base, q, 0x30), vt,
                  Hex(base, vt, 0x20));
      for (uint32_t at = 4; at <= 0x14; at += 4) {
        const uint32_t p = REX_LOAD_U32(q + at);
        if (p >= 0x80000000u && p < 0xFFF00000u) REXLOG_INFO("[midjoin] {}: queue {} +{:#x} -> {}", why, i, at, Hex(base, p, 0x20));
      }
    }
  }
  if (const uint32_t comm = Comm()) {
    std::string rows;
    for (uint32_t i = 0; i < 12; ++i)
      rows += fmt::format(" {}:{}/{}", i, int32_t(REX_LOAD_U32(comm + 0xC60 + 8 * i)), REX_LOAD_U8(comm + 0xC60 + 8 * i + 4));
    REXLOG_INFO("[midjoin] {}: comm {:08X} rows{} started {} {}", why, comm, rows, REX_LOAD_U8(comm + 3264),
                REX_LOAD_U8(comm + 3265));
  }
  if (nis) REXLOG_INFO("[midjoin] {}: input flags {} head {}", why, Hex(base, nis + 0x14, 96), Hex(base, nis, 0x14));
  if (gd) {
    REXLOG_INFO("[midjoin] {}: routing flags {} gd+0x60 {}", why, Hex(base, gd + 0xC, 0x8C), Hex(base, gd + 0x60, 0x50));
    for (uint32_t team = 0; team < 2; ++team) {
      const uint32_t lineup = REX_LOAD_U32(gd + 0x68 + 4 * team);
      if (lineup) REXLOG_INFO("[midjoin] {}: lineup {} at {:08X}: {}", why, team, lineup, Hex(base, lineup, 292));
    }
  }
  if (nis) {
    int n = 0;
    for (uint32_t c = REX_LOAD_U32(nis); c && n < 16; c = REX_LOAD_U32(c + 4), ++n)
      REXLOG_INFO("[midjoin] {}: controller {} at {:08X}: code {:08X} +0x10 {} +0xC4 {}", why, n, c, REX_LOAD_U32(c + 0x54),
                  Hex(base, c + 0x10, 0x50), REX_LOAD_U8(c + 0xC4));
  }
}

}  // namespace nhl::midjoin

// NHL_MIDJOIN_TEST_LINEUP=1 (rig only): at the second faceoff of the match every copy gives
// team 0's second lineup entry to game index 3, a player who is not there, by the stock lineup
// write the drop uses (sub_82C37508, type 5). Shows whether a lineup entry can be handed to a
// new owner mid-match on every copy alike (the copies' digests stay equal) and what the game
// builds for it (the dumps before and after, and at the next faceoff).
namespace {

const bool g_test_lineup = [] {
  const char* v = std::getenv("NHL_MIDJOIN_TEST_LINEUP");
  return v && *v == '1';
}();
int g_faceoffs = 0;

}  // namespace

namespace nhl::midjoin {

void OnFaceoff(PPCContext& ctx, uint8_t* base) {
  Dump(base, "faceoff");
  if (!g_test_lineup || ++g_faceoffs != 2) return;
  const uint32_t gd = REX_LOAD_U32(kGameData);
  const uint32_t lineup = gd ? REX_LOAD_U32(gd + 0x68) : 0;
  if (!lineup) return;
  PPCContext c = ctx;
  c.r1.u64 = (ctx.r1.u32 - 0x400) & ~0xFu;
  REX_STORE_U32(c.r1.u32, ctx.r1.u32);
  const uint32_t buf = c.r1.u32 + 0x80;
  for (uint32_t i = 0; i < 292; ++i) REX_STORE_U8(buf + i, REX_LOAD_U8(lineup + i));
  for (uint32_t i = 0; i < 48; ++i) REX_STORE_U8(buf + 48 + i, REX_LOAD_U8(lineup + i));
  REX_STORE_U32(buf + 48, 0x300);
  const char name[] = "Player3";
  for (uint32_t i = 0; i < sizeof name; ++i) REX_STORE_U8(buf + 48 + 4 + i, uint8_t(name[i]));
  REX_STORE_U8(buf + 48 + 0x1D, 6);
  c.r3.u64 = gd;
  c.r4.u64 = 0;
  c.r5.u64 = 5;
  c.r6.u64 = buf;
  c.r7.u64 = 292;
  sub_82C37508(c, base);
  REXLOG_INFO("[midjoin] test: team 0 entry 1 given to index 3 (flag {:02x})", REX_LOAD_U8(gd + 0xC + 5 * 0x14));
  // Setup state 3's controller pass (sub_83217878 calls it once): for every lineup entry with an
  // owner it sets the owner's input flags 1 and 2, which makes its controller (sub_8360E9F0 ->
  // sub_8360E0F8), then applies the entry's settings to it.
  c = ctx;
  c.r1.u64 = (ctx.r1.u32 - 0x400) & ~0xFu;
  REX_STORE_U32(c.r1.u32, ctx.r1.u32);
  sub_8313D6F0(c, base);
  Dump(base, "after lineup");
}

}  // namespace nhl::midjoin
