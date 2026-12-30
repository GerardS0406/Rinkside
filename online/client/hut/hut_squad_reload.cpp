// HUT: the game reads its squad (squadLoadActive, 711) on entering the hub and My Team, keeps it in memory and saves it whole
// (squadSave, 708). A lineup changed on the website or in the F1 menu meanwhile makes the server refuse that save
// (documentation/servers/zamboni-hut.md, "The website's HUT tab"). The game then asks for its squad again by itself: its reply handler
// (sub_82FAB248) tells the open screens to draw the new one, as after the game's own load.
#include "online/client/hut/hut_squad_reload.h"

#include <atomic>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"

#include "online/client/match/session_state.h"
#include "online/client/social/chat.h"
#include "shared/runtime/guest_memory.h"

REX_EXTERN(__imp__sub_82FBAE98);
REX_EXTERN(__imp__sub_82FAB5A8);
REX_EXTERN(__imp__sub_82996650);

namespace {
std::atomic<bool> g_known{false};   // the game has read its squad this session: it has something to replace
std::atomic<bool> g_wanted{false};

constexpr uint32_t kOnline = 0x83BFDB70;  // the online services; [+4]() has the card manager at [+560]()

uint32_t VCall(PPCContext& ctx, uint8_t* base, uint32_t object, uint32_t offset) {
  if (!object) return 0;
  ctx.r3.u64 = object;
  const uint32_t fn = REX_LOAD_U32(REX_LOAD_U32(object) + offset);
  REX_CALL_INDIRECT_FUNC(fn);
  return ctx.r3.u32;
}

void Ask(PPCContext& from, uint8_t* base) {
  static const uint32_t own = nhl::guest::GuestAlloc(8);  // a squad id: -1 is the player's own active one
  if (!own) return;
  rex::CallFrame call(from);
  const uint32_t manager = VCall(call.ctx, base, VCall(call.ctx, base, REX_LOAD_U32(kOnline), 4), 560);
  if (!manager) return;
  REX_STORE_U64(own, ~0ull);
  call.ctx.r3.u64 = manager;
  call.ctx.r4.u64 = own;
  call.ctx.r5.u64 = 0;  // nobody waits for it
  call.ctx.r6.u64 = 0;
  __imp__sub_82FBAE98(call.ctx, base);
  // 16385: ten requests are under way already; the next step tries again.
  g_wanted = call.ctx.r3.u32 == 16385;
  REXLOG_INFO("[hut] the lineup changed outside the game: asked for it again ({:#x})", call.ctx.r3.u32);
}
}  // namespace

void nhl::hut_squad::Reload() { g_wanted = true; }

// LoadActiveSquad(card manager, squad id, callback, its argument).
extern "C" REX_FUNC(sub_82FBAE98) {
  g_known = true;
  g_wanted = false;
  __imp__sub_82FBAE98(ctx, base);
}

// squadSave's reply (reply, error, job, card manager).
extern "C" REX_FUNC(sub_82FAB5A8) {
  if (ctx.r4.u32) {
    REXLOG_INFO("[hut] the lineup wasn't saved ({:#x})", ctx.r4.u32);
    nhl::hut_squad::Reload();
  }
  __imp__sub_82FAB5A8(ctx, base);
}

// The menus' step: the thread their scripts load and save the squad on.
extern "C" REX_FUNC(sub_82996650) {
  if (g_wanted.load(std::memory_order_relaxed) && g_known && !nhl::chat::InMatch() && !nhl::online::detail::MatchActive()) Ask(ctx, base);
  __imp__sub_82996650(ctx, base);
}
