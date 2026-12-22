// Called on the guest network pump inside the Blaze lock.
#pragma once

#include <cstdint>
#include "generated/default/nhllegacy_init.h"

namespace nhl::registry {
inline constexpr uint32_t kPumpCaller = 0x83145B50;
inline constexpr uint32_t kHub = 0x83BFA1BC;

// r3 = vcall(object, offset, r4..r7).
inline uint32_t VirtualCall(PPCContext &ctx, uint8_t *base, uint32_t object, uint32_t offset, uint64_t r4 = 0,
                     uint64_t r5 = 0, uint64_t r6 = 0, uint64_t r7 = 0) {
  if (!object || !REX_LOAD_U32(object)) return 0;
  const uint32_t fn = REX_LOAD_U32(REX_LOAD_U32(object) + offset);
  if (!fn) return 0;
  PPCContext c = ctx;
  c.r3.u64 = object;
  c.r4.u64 = r4;
  c.r5.u64 = r5;
  c.r6.u64 = r6;
  c.r7.u64 = r7;
  {
    PPCContext &ctx = c;  // REX_CALL_INDIRECT_FUNC calls with `ctx`
    REX_CALL_INDIRECT_FUNC(fn);
  }
  return c.r3.u32;
}

// The Blaze game this console is in, 0 when there is none: the first game in
// the SDK GameManager's registry (gm = u32[vcall(hub, 192) + 1400]; 16-byte
// entries {u64 id, game*} from u32[gm + 452] to u32[gm + 456]). It lasts from
// the lobby until the game is left; the game-setup service the lobby UI uses
// (vcall(hub, 88)) is gone once the match is being played.
inline uint32_t CurrentGame(PPCContext &ctx, uint8_t *base, uint64_t *id = nullptr) {
  const uint32_t sdk = VirtualCall(ctx, base, REX_LOAD_U32(kHub), 192);
  const uint32_t manager = sdk ? REX_LOAD_U32(sdk + 1400) : 0;
  if (!manager) return 0;
  const uint32_t first = REX_LOAD_U32(manager + 452), end = REX_LOAD_U32(manager + 456);
  if (!first || end < first || end - first > 16 * 64) return 0;
  for (uint32_t entry = first; entry < end; entry += 16)
    if (const uint32_t game = REX_LOAD_U32(entry + 8)) {
      if (id) *id = REX_LOAD_U64(entry);
      return game;
    }
  return 0;
}

}  // namespace nhl::registry
