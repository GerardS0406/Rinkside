// See gmc_perf.py. Run the actual recompiled loops. Only the surrounding services, JSON
// tokenizer, virtual dispatch and guest register save/restore are test doubles.
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <vector>
#include "generated/default/nhllegacy_init.h"
#include "online/client/gm-connected/gmc_perf.h"

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
#undef REX_CALL_INDIRECT_FUNC
#define REX_CALL_INDIRECT_FUNC(x) descriptor(ctx, base)
static void descriptor(PPCContext& ctx, uint8_t* base);
#include "guest.inc"

REX_EXTERN(__savegprlr_14) {}
REX_EXTERN(__restgprlr_14) {}
REX_EXTERN(__savegprlr_29) {}
REX_EXTERN(__restgprlr_29) {}
REX_EXTERN(sub_8289F2A0) {}
REX_EXTERN(sub_8283EC00) {}
REX_EXTERN(sub_8283EDA0) {}
REX_EXTERN(sub_8283F5E0) {}
REX_EXTERN(sub_8283ED60) {}
REX_EXTERN(sub_83352CA0) { CHECK(false); }
REX_EXTERN(sub_8289D930) { CHECK(false); }
REX_EXTERN(sub_8265CC90) { CHECK(false); }
REX_EXTERN(sub_825B5388) { CHECK(false); }
REX_EXTERN(sub_8265CC50) { CHECK(false); }
REX_EXTERN(sub_8289EA40) {
  std::memcpy(base + ctx.r3.u32, base + ctx.r4.u32, ctx.r5.u32);
}

// Compare every append, including truncation, the reported untruncated length,
// a new request reusing the same buffer, and appends to unrelated strings.
static void checkAppends(uint8_t* base) {
  constexpr uint32_t dst = 0x20000, ref = 0x40000, src = 0x60000;
  for (uint32_t cap : {0u, 1u, 16u, 511u, 65536u}) {
    std::memset(base + dst, 0, cap + 8);
    std::memset(base + ref, 0, cap + 8);
    nhl::gmc::writer = {dst, cap, 0};
    for (uint32_t i = 0; i < 1000; ++i) {
      const uint32_t n = i * 37 % 170;
      std::memset(base + src, 'a' + i % 26, n);
      base[src + n] = 0;
      PPCContext ctx{};
      ctx.r1.u64 = 0x80000;
      ctx.r3.u64 = ref;
      ctx.r4.u64 = src;
      ctx.r5.u64 = cap;
      auto fast = ctx;
      fast.r3.u64 = dst;
      original_8265D440(ctx, base);
      patched_8265D440(fast, base);
      CHECK(ctx.r3.u32 == fast.r3.u32 && !std::memcmp(base + dst, base + ref, cap + 8));
      if (i == 10) nhl::gmc::writer = {ref, cap, 0};
      if (i == 11) nhl::gmc::writer = {dst, cap, 0};
    }
  }
  nhl::gmc::writer = {};
}

constexpr uint32_t stack = 0x80000, request = 0x1000, lengthAt = 0x1100;
static int polls, elapsed, ready, status, phase;
REX_EXTERN(sub_83193850) { polls = elapsed = phase = 0; }
REX_EXTERN(sub_826708C8) {
  unsigned delay = REX_LOAD_U32(ctx.r3.u32);
  CHECK(delay > 0 && delay <= 16 && phase == 0);
  elapsed += delay;
  phase = 1;
}
REX_EXTERN(sub_83145A30) { CHECK(phase == 1); phase = 2; }
REX_EXTERN(sub_83145B10) {
  CHECK(phase == 2);
  phase = 0;
  if (++polls >= 2 && elapsed >= ready) {
    REX_STORE_U32(request + 12, status);
    REX_STORE_U32(request + 16, 1234);
  }
}

static int waitFor(uint8_t* base, auto fn, int ms) {
  PPCContext ctx{};
  ctx.r1.u64 = stack;
  ctx.r3.u64 = request;
  ctx.r9.u64 = lengthAt;
  ready = ms;
  status = ms == 15000 ? -2 : 0;
  REX_STORE_U32(lengthAt, 0);
  fn(ctx, base);
  CHECK(ctx.r3.s32 == status && REX_LOAD_U32(lengthAt) == 1234 && ctx.r1.u32 == stack);
  CHECK(REX_LOAD_U32(request + 12) == uint32_t(-4) && elapsed >= ready && polls >= 2);
  return elapsed;
}

// Inject key/integer token pairs, reusing the same key buffer for all names like a streaming reader.
constexpr uint32_t handler = 0x2000, parents = 0x2100, table = 0x4000, names = 0x10000;
constexpr uint32_t dest = 0x50000, key = 0x60000;
struct Field { uint32_t parent; std::string name; };
static std::vector<Field> fields;
static unsigned token, count;
static void descriptor(PPCContext& ctx, uint8_t* base) {
  constexpr uint32_t values[] = {0, table, 0, 0, 0};
  CHECK(ctx.ctr.u32 >= 1 && ctx.ctr.u32 <= 4);
  ctx.r3.u64 = ctx.ctr.u32 == 2 ? fields.size() + 1 : values[ctx.ctr.u32];
}
REX_EXTERN(sub_8283F670) {
  const unsigned i = token / 2;
  if (i && !(token & 1)) CHECK(REX_LOAD_U32(dest + 4 * ((i - 1) % fields.size())) == i);
  if (i == count) { ctx.r3.u64 = 8; return; }
  const auto& f = fields[i % fields.size()];
  if (token++ & 1) {
    REX_STORE_U64(ctx.r1.u32 + 240, i + 1);
    ctx.r3.u64 = 2;
  } else {
    std::memcpy(base + key, f.name.c_str(), f.name.size() + 1);
    REX_STORE_U32(parents, f.parent);
    REX_STORE_U32(ctx.r1.u32 + 248, key);
    ctx.r3.u64 = 11;
  }
}
static double readFields(uint8_t* base, auto fn, bool unknown) {
  PPCContext ctx{};
  ctx.r1.u64 = stack;
  ctx.r3.u64 = handler;
  ctx.r5.u64 = 200000;
  ctx.r6.u64 = 0x3000;
  REX_STORE_U32(handler + 4, parents);
  REX_STORE_U32(handler + 8, parents + 4);
  REX_STORE_U32(0x3000, 0x3100);
  for (unsigned i = 1; i <= 4; ++i) REX_STORE_U32(0x3100 + i * 4, i);
  CHECK(!fields.empty() && fields.size() < 1000);
  for (unsigned i = 0; i <= fields.size(); ++i) {  // duplicate the first entry last
    auto& f = fields[i % fields.size()];
    CHECK(f.name.size() < 256);
    std::memcpy(base + names + i * 256, f.name.c_str(), f.name.size() + 1);
    REX_STORE_U32(table + i * 24, f.parent);
    REX_STORE_U32(table + i * 24 + 4, names + i * 256);
    REX_STORE_U32(table + i * 24 + 8, dest + i * 4);
    REX_STORE_U32(table + i * 24 + 12, 7);
    REX_STORE_U32(table + i * 24 + 16, 1);
    REX_STORE_U32(dest + i * 4, 0);
  }
  token = 0;
  count = fields.size() * 50;
  if (unknown) fields.back().name += "_unknown";
  const auto start = std::chrono::steady_clock::now();
  fn(ctx, base);
  double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  CHECK(ctx.r3.u32 == (unknown ? 10000 : 0) && ctx.r1.u32 == stack);
  CHECK(token == (unknown ? fields.size() * 2 - 1 : count * 2));
  if (unknown) fields.back().name.resize(fields.back().name.size() - 8);
  return ms;
}

static void weights(uint8_t* base) {
  REX_STORE_U32(1088, 2000);
  REX_STORE_U32(2004, 3000);
  REX_STORE_U32(2008, 4000);
  REX_STORE_U16(3014, 3);
  REX_STORE_U16(4006, 1);
  REX_STORE_U16(3010, 4);
  REX_STORE_U16(3012, 5);
  REX_STORE_U32(1044, 10);
  int cases = 0;
  for (int enabled : {0, 1}) for (int interval : {1, 2, 7, 60, 32767})
    for (int step : {-32768, -3, 0, 1, 5, 32767}) for (unsigned initial : {0u, 100u, 0x80000000u, 0xffffffffu})
      for (int time : {-1, 0, interval-1, interval, interval+1, 2*interval, 13*interval+1, 100000}) {
        REX_STORE_U8(1049, enabled);
        REX_STORE_U16(4010, interval);
        REX_STORE_U16(4012, step);
        PPCContext a{}, b{};
        a.r3.u64 = 1000;
        a.r5.u64 = initial;
        a.r6.s64 = time;
        b = a;
        original_82A5CBB0(a, base);
        patched_82A5CBB0(b, base);
        CHECK(a.r3.u64 == b.r3.u64 && a.r5.u64 == b.r5.u64 && a.r6.u64 == b.r6.u64);
        ++cases;
      }
  std::printf("%d player weight cases matched\n", cases);
  // Measure both the short path and a long run, with the same guest table reads.
  REX_STORE_U16(4010, 10);
  REX_STORE_U16(4012, 1);
  for (unsigned intervals : {2, 128}) {
    for (auto fn : {original_82A5CBB0, patched_82A5CBB0}) {
      PPCContext ctx{};
      const auto start = std::chrono::steady_clock::now();
      for (unsigned i = 0; i < 500000; ++i) {
        ctx.r3.u64 = 1000;
        ctx.r4.u64 = 0;
        ctx.r5.u64 = 100;
        ctx.r6.u64 = intervals * 10 + i % 10;
        fn(ctx, base);
      }
      const auto elapsed = std::chrono::steady_clock::now() - start;
      std::printf("500000 weights, %u intervals, %s %.2f ms\n", intervals,
                  fn == original_82A5CBB0 ? "original" : "patched", std::chrono::duration<double, std::milli>(elapsed).count());
    }
  }
}

int main() {
  auto base = static_cast<uint8_t*>(VirtualAlloc(nullptr, 1ull << 32, MEM_RESERVE, PAGE_READWRITE));
  CHECK(base && VirtualAlloc(base, 0x100000, MEM_COMMIT, PAGE_READWRITE));
  checkAppends(base);
  CHECK(VirtualAlloc(base + 0x82000000, 0x2000000, MEM_COMMIT, PAGE_READWRITE));
  weights(base);
  nhl::gmc::RequestPoll transfer;
  for (int i = 0; i < 50; ++i) transfer.Delay();
  CHECK(transfer.Delay() == 16);
  for (int i = 0; i < 80; ++i) {
    ++nhl::gmc::leagueTransfers;
    CHECK(transfer.Delay() == 1);
  }
  // With a busy league socket an advance can yield, but must never spin
  // indefinitely or keep yielding once a fragmented reply stalls.
  nhl::gmc::advancing = true;
  nhl::gmc::RequestPoll active;
  for (int i = 1; i <= 80; ++i) {
    ++nhl::gmc::leagueTransfers;
    CHECK(active.Delay() == (i % 8 == 0 ? 1 : 0));
  }
  CHECK(active.Delay() > 0);
  for (int i = 0; i < 50; ++i) active.Delay();
  CHECK(active.Delay() == 16);
  nhl::gmc::advancing = false;
  for (int i = 0; i < 50; ++i) transfer.Delay();
  CHECK(transfer.Delay() == 16);
  CHECK(nhl::gmc::RequestPoll{}.Delay() == 1);
  for (int ms : {0, 5, 20, 45, 100, 300, 15000, 0}) {
    int old = waitFor(base, original_83193BA0, ms);
    int limit = polls + 40;
    int fast = waitFor(base, patched_83193BA0, ms);
    CHECK(polls <= limit && fast <= ms + 16 && (ms != 0 || fast <= 4));
    std::printf("simulated ready %d ms, two pumps minimum: original %d ms, patched %d ms (%d polls)\n", ms, old, fast, polls);
  }
  std::ifstream in("fields.txt");
  Field f;
  while (in >> f.parent >> f.name) fields.push_back(f);
  double old = 0, fast = 0;
  for (int i = 0; i < 20; ++i) {
    std::reverse(fields.begin(), fields.end());
    old += readFields(base, original_8312D960, false);
    fast += readFields(base, patched_8312D960, false);
  }
  readFields(base, original_8312D960, true);
  readFields(base, patched_8312D960, true);
  std::printf("%u keys matched, original %.2f ms, patched %.2f ms\n", count * 20, old, fast);
}
