// The collision engine's contact stack: {u32 count, u32 capacity, u32 records}, 256 records of 0x50 bytes, made by
// sub_834D54A0. Its eight contact finders (a table by pair of shapes) add a record per contact and never look at the
// capacity. One body with a position that is not a number is enough to fill it: "too far apart?" is never true of
// it, so each of its corners is a contact. The records then ran over what lies behind, the allocator at BDC60000 (its
// header held 0x50-byte records with NaN floats; one kept count was 0x13A, 314), the match went on, and the next
// one crashed as it loaded, on every copy: they compute the same. 18 reports, 0.31-0.33.15.
//
// The stack is made with room for 64 more than it says, and a finder that is called with a full stack adds to one
// nobody reads. Below 256 contacts nothing changes, so copies stay in step.
//
// NHL_TEST_CONTACTS=<n> (rigs, every copy): the stack is full at n records.

#include <atomic>
#include <cstdint>
#include <cstdlib>

#include <rex/logging.h>

#include "generated/default/nhllegacy_init.h"

namespace {

constexpr uint32_t kRecords = 256, kSpare = 64, kRecordSize = 0x50;

bool Full(uint8_t* base, uint32_t stack) {
  static const uint32_t most = [] {
    const char* v = std::getenv("NHL_TEST_CONTACTS");
    const int n = v ? std::atoi(v) : 0;
    return n > 0 && n < int(kRecords) ? uint32_t(n) : kRecords;
  }();
  return REX_LOAD_U32(stack + 4) == kRecords && REX_LOAD_U32(stack) >= most;
}

// A stack of this thread's own, empty at each call.
uint32_t Spare(uint8_t* base) {
  static thread_local uint32_t stack = 0;
  if (!stack) stack = REX_KERNEL_MEMORY()->SystemHeapAlloc(16 + (kRecords + kSpare) * kRecordSize);
  if (stack) {
    REX_STORE_U32(stack, 0);
    REX_STORE_U32(stack + 4, kRecords);
    REX_STORE_U32(stack + 8, stack + 16);
  }
  return stack;
}

void Find(PPCContext& ctx, uint8_t* base, void (*finder)(PPCContext&, uint8_t*)) {
  if (Full(base, ctx.r3.u32)) {
    static std::atomic<uint32_t> times{0};
    const uint32_t n = times.fetch_add(1, std::memory_order_relaxed);
    if (n < 4 || n % 10000 == 0)
      REXLOG_WARN("[contacts] the contact stack is full ({} records): contacts left out ({})", REX_LOAD_U32(ctx.r3.u32), n + 1);
    if (const uint32_t spare = Spare(base)) ctx.r3.u64 = spare;
    else return;
  }
  finder(ctx, base);
}

}  // namespace

REX_EXTERN(__imp__sub_834C57E0);
// ContainerLib::Stack's resize (r3 the stack, r4 its capacity).
extern "C" REX_FUNC(sub_834C57E0) {
  const uint32_t stack = ctx.r3.u32;
  if (ctx.r4.u32 != kRecords) return __imp__sub_834C57E0(ctx, base);
  ctx.r4.u64 = kRecords + kSpare;
  __imp__sub_834C57E0(ctx, base);
  REX_STORE_U32(stack + 4, kRecords);
}

#define CONTACT_FINDER(address)                       \
  REX_EXTERN(__imp__sub_##address);                   \
  extern "C" REX_FUNC(sub_##address) { Find(ctx, base, __imp__sub_##address); }

CONTACT_FINDER(834CEF18)
CONTACT_FINDER(834CF618)
CONTACT_FINDER(834CF8A8)
CONTACT_FINDER(834CFB40)
CONTACT_FINDER(834CFE88)
CONTACT_FINDER(834D0010)
CONTACT_FINDER(834D01D0)
CONTACT_FINDER(834D0340)
