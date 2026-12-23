// Gameplay LCG draws per record (NHL_PROBE=1 and NHL_PROBE_LCG=1; documentation/online/mid-match-join.md, run
// 39): the AD LCG (state AD+0xAC, 0x83C875B4) is drawn by sub_8330C2C0 and inline in 16 more
// functions. Each call of those that moved the state is written to probe_lcg_<pid>.txt as
// "<stream index> <function> <caller LR> <state before> <state after>" (a nested call gives a
// line for each), so two copies' files can be compared at the first record whose seed differs
// (the probe digest's ad_ac column) to name the caller that drew once more on one of them.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <process.h>

#include <fmt/format.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"
#include "online/client/diagnostics/probe.h"

namespace {

// Read from the environment here, not from nhl::probe::g_on: another file's static.
const bool g_lcg_on = [] {
  const char* p = std::getenv("NHL_PROBE");
  const char* v = std::getenv("NHL_PROBE_LCG");
  return p && *p == '1' && v && *v == '1';
}();

constexpr uint32_t kState = 0x83C875B4;

std::mutex g_mutex;
FILE* g_file = nullptr;
uint32_t g_lines = 0;

void Line(uint32_t fn, uint32_t lr, uint32_t before, uint32_t after) {
  std::lock_guard lock(g_mutex);
  if (!g_file) g_file = std::fopen(fmt::format("probe_lcg_{}.txt", _getpid()).c_str(), "w");
  if (!g_file) return;
  std::fprintf(g_file, "%u %08X %08X %08X %08X\n", nhl::probe::StreamIndex(), fn, lr, before, after);
  if (++g_lines % 256 == 0) std::fflush(g_file);
}

}  // namespace

// The functions found by the multiplier 0xBB40E62D ("ori rX,rY,58925") in their code.
#define LCG_HOOK(addr)                                      \
  REX_EXTERN(__imp__sub_##addr);                            \
  extern "C" REX_FUNC(sub_##addr) {                         \
    if (!g_lcg_on) return __imp__sub_##addr(ctx, base);     \
    const uint32_t lr = uint32_t(ctx.lr);                   \
    const uint32_t before = REX_LOAD_U32(kState);           \
    __imp__sub_##addr(ctx, base);                           \
    const uint32_t after = REX_LOAD_U32(kState);            \
    if (after != before) Line(0x##addr, lr, before, after); \
  }

LCG_HOOK(8330C2C0)
LCG_HOOK(8330DBA8)
LCG_HOOK(8330ECD0)
LCG_HOOK(8330F218)
LCG_HOOK(8330F4B8)
LCG_HOOK(8330F6F8)
LCG_HOOK(8330FA40)
LCG_HOOK(83311CB8)
LCG_HOOK(83313118)
LCG_HOOK(83313E38)
LCG_HOOK(8331B8F0)
LCG_HOOK(8331BE60)
LCG_HOOK(8331CE08)
LCG_HOOK(83321B78)
LCG_HOOK(83324DF8)
LCG_HOOK(833291F8)
LCG_HOOK(83329AE8)

// NHL_PROBE_WATCH=1 (mid-match-join.md, run 44): the functions that store a byte at a player
// object's +0x22C, which the players' copies set to 1 on the joined skater after the hand-over and
// the joiner's copy leaves 0. A call that changed any of the 40 objects' byte is logged with the
// caller.
namespace {

const bool g_watch_on = [] {
  const char* v = std::getenv("NHL_PROBE_WATCH");
  return v && *v == '1';
}();

void Snapshot(uint8_t* base, uint8_t (&out)[40]) {
  for (uint32_t i = 0; i < 40; ++i) {
    const uint32_t o = REX_LOAD_U32(0x83C1D318 + 4 * i);
    out[i] = (o >= 0x40000000u && o < 0xFFFF0000u - 0x400) ? REX_LOAD_U8(o + 0x22C) : 0xEE;
  }
}

}  // namespace

#define WATCH_HOOK(addr)                                                                         \
  REX_EXTERN(__imp__sub_##addr);                                                                 \
  extern "C" REX_FUNC(sub_##addr) {                                                              \
    if (!g_watch_on) return __imp__sub_##addr(ctx, base);                                        \
    const uint32_t lr = uint32_t(ctx.lr), r3 = ctx.r3.u32, r4 = ctx.r4.u32, r5 = ctx.r5.u32;     \
    uint8_t before[40], after[40];                                                               \
    Snapshot(base, before);                                                                      \
    __imp__sub_##addr(ctx, base);                                                                \
    Snapshot(base, after);                                                                       \
    for (uint32_t i = 0; i < 40; ++i)                                                            \
      if (before[i] != after[i])                                                                 \
        REXLOG_INFO("[watch] record {} sub_" #addr " (LR {:08X}, r3 {:08X} r4 {:08X} r5 {:08X}): " \
                    "o{} +0x22C {:02X} -> {:02X}",                                               \
                    nhl::probe::StreamIndex(), lr, r3, r4, r5, i, before[i], after[i]);          \
  }

WATCH_HOOK(8345B7B0)
WATCH_HOOK(83506448)
WATCH_HOOK(8350F630)
WATCH_HOOK(8350F818)
WATCH_HOOK(83513DD0)
WATCH_HOOK(83521318)
WATCH_HOOK(83528C18)
