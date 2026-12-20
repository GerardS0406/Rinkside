// Metal uses a native chat window. Keep the same Blaze session, rule and
// simulation boundaries that the Windows chat, observer and probe hooks own.
#include <atomic>
#include <cstdlib>
#include "online/client/netplay/sim_pass.h"
#include <rex/hook.h>
#include <rex/logging.h>
#include "online/client/network/game_registry.h"
#include "online/client/network/online.h"
#include "online/client/diagnostics/probe.h"
#include "online/client/social/chat.h"
#include "online/client/spectating/observer.h"

namespace {
std::atomic<uint64_t> game_id{0};
std::atomic<uint16_t> relay_port{0};
thread_local bool in_sim_pass = false;
std::atomic<uint32_t> input_index{0};
}

namespace nhl::chat {
uint64_t GameId() { return game_id.load(); }
}

// The native launcher only joins as a player.
namespace nhl::observer {
bool On() { return false; }
uint16_t RelayPort() { return relay_port.load(); }
void OnGame(uint32_t game, const std::function<std::string(const char*)>& attribute) {
  // Windows derives the per-match simulation seed from this Blaze attribute,
  // including the zero fallback for a game without a relay.
  const std::string relay = game ? attribute("RSREL") : "";
  const auto colon = relay.rfind(':');
  relay_port.store(colon == std::string::npos ? 0 : uint16_t(std::atoi(relay.c_str() + colon + 1)));
}
}

namespace nhl::probe {
uint32_t StreamIndex() { return input_index.load(); }
void SetStreamIndex(uint32_t index) { input_index.store(index); }
}

REX_EXTERN(__imp__sub_82E972E8);
REX_HOOK_RAW(sub_82E972E8) {
  const auto caller = uint32_t(ctx.lr);
  __imp__sub_82E972E8(ctx, base);
  if (caller != nhl::registry::kPumpCaller || !nhl::online::Enabled()) return;
  uint64_t id = 0;
  const uint32_t game = nhl::registry::CurrentGame(ctx, base, &id);
  const auto previous = game_id.exchange(id);
  if (previous != id) {
    if (previous) REXLOG_INFO("[match] left game {} at input record {}", previous, input_index.load());
    if (id) REXLOG_INFO("[match] joined game {}", id);
  }
  nhl::online::SetInGame(game != 0);
  nhl::online::UpdateMatchRules(ctx, base, game);
}

void CamGateMatchStart();
void StoryBarrierMatchStart(uint8_t* base);
REX_EXTERN(__imp__sub_8313E798);
REX_HOOK_RAW(sub_8313E798) {
  nhl::det::SimRngStartMatch();
  CamGateMatchStart();
  StoryBarrierMatchStart(base);
  if (game_id.load()) REXLOG_INFO("[match] starting game {}, team play {}", game_id.load(), nhl::online::TeamPlayGame());
  __imp__sub_8313E798(ctx, base);
}

REX_EXTERN(__imp__sub_8360E098);
REX_HOOK_RAW(sub_8360E098) {
  input_index.store(0);
  nhl::det::ScriptClockMatchStart();
  __imp__sub_8360E098(ctx, base);
}

// Same as probe.cpp. Count a record when its last frame is consumed, never
// on a render or a poll of an empty queue.
REX_EXTERN(__imp__sub_8313A8B8);
REX_HOOK_RAW(sub_8313A8B8) {
  const uint32_t inner = REX_LOAD_U32(ctx.r3.u32 + 0xC);
  const uint32_t read = inner ? REX_LOAD_U32(REX_LOAD_U32(inner + 8)) : 0;
  const bool removes = inner && read != REX_LOAD_U32(inner + 0x18) &&
      REX_LOAD_U8(REX_LOAD_U32(inner + 4) + read * 0xFC + 3) == 1;
  __imp__sub_8313A8B8(ctx, base);
  if (removes) {
    const auto index = input_index.fetch_add(1) + 1;
    if ((index == 1 || index % 300 == 0) && game_id.load())
      REXLOG_INFO("[match] game {} consumed input record {}", game_id.load(), index);
  }
}

// The Windows timing probe and camera director own these entry points there.
// The shared camera gate must distinguish simulation reads from render reads.
bool InSimPass() { return in_sim_pass; }
REX_EXTERN(__imp__sub_828ADFD8);
REX_HOOK_RAW(sub_828ADFD8) {
  const bool previous = in_sim_pass;
  in_sim_pass = true;
  __imp__sub_828ADFD8(ctx, base);
  in_sim_pass = previous;
}

REX_EXTERN(__imp__sub_8340A670);
REX_HOOK_RAW(sub_8340A670) {
  OnATick();
  __imp__sub_8340A670(ctx, base);
  static thread_local uint64_t live_game = 0;
  const uint64_t id = game_id.load();
  if (id && id != live_game && ReadPlayState(base).live()) {
    live_game = id;
    REXLOG_INFO("[match] game {} reached live play at input record {}", id, input_index.load());
  }
}

void CamGateCutIn(PPCContext&, uint8_t*);
void CamGateCutInKill(PPCContext&, uint8_t*);
void CamGateReset(PPCContext&, uint8_t*);
REX_HOOK_RAW(sub_834677A0) { CamGateCutIn(ctx, base); }
REX_HOOK_RAW(sub_83467988) { CamGateCutInKill(ctx, base); }
REX_HOOK_RAW(sub_83454748) { CamGateReset(ctx, base); }
