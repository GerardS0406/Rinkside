// NHL Moments Live records a cumulative award per difficulty. Route new
// completions through the same offline balance as the End of Game Bonus.
#include "generated/default/nhllegacy_init.h"
#include <rex/hook.h>
#include <rex/logging.h>
#include <algorithm>

namespace {
constexpr uint32_t kProfile = 0x83BC8564;
constexpr uint32_t kScenarios = 55828;  // sub_829425C0
constexpr uint32_t kWallet = 55856;     // sub_829425D0

// Same map lookup as sub_83176450. The node has a key at +16, a copy
// of the ID at +20, four coin amounts at +24 and four claim flags at +40.
uint32_t FindScenario(uint8_t* base, uint32_t profile, uint32_t id) {
  uint32_t node = REX_LOAD_U32(profile + kScenarios + 12);
  while (node) {
    const uint32_t key = REX_LOAD_U32(node + 16);
    if (id == key) return node;
    node = REX_LOAD_U32(node + (id < key ? 4 : 0));
  }
  return 0;
}

uint32_t BestReward(uint8_t* base, uint32_t node) {
  if (!node) return 0;
  for (int i = 3; i >= 0; --i) {
    const uint32_t coins = REX_LOAD_U32(node + 24 + 4 * i);
    if (coins != UINT32_MAX) return coins;
  }
  return 0;
}
}  // namespace

REX_EXTERN(__imp__sub_831D92A0);
extern "C" REX_FUNC(sub_831D92A0) {
  const uint32_t profile = REX_LOAD_U32(kProfile);
  const uint32_t id = REX_LOAD_U32(ctx.r3.u32 + 8);
  const uint32_t previous = profile ? BestReward(base, FindScenario(base, profile, id)) : 0;

  // Let the game decide whether the objective and profile qualify.
  __imp__sub_831D92A0(ctx, base);
  if (!profile || profile != REX_LOAD_U32(kProfile)) return;
  const uint32_t node = FindScenario(base, profile, id);
  const uint32_t earned = BestReward(base, node);
  const uint32_t wallet = profile + kWallet;
  const uint32_t balance = REX_LOAD_U32(wallet);
  const uint32_t cap = REX_LOAD_U32(wallet + 4);
  REXLOG_INFO("[moments] {} previous {} earned {} balance {} cap {}", id, previous, earned, balance, cap);
  if (!node) return;
  // Mark completed tiers accounted for, as in ClearEarnedScenarioRewards.
  // Keep the amounts intact for medals and future difficulty upgrades.
  for (int i = 0; i < 4; ++i) {
    if (REX_LOAD_U32(node + 24 + 4 * i) != UINT32_MAX)
      REX_STORE_U8(node + 40 + i, 1);
  }
  if (earned <= previous || balance >= cap) return;
  const uint32_t credit = std::min(earned - previous, cap - balance);
  REX_STORE_U32(wallet, balance + credit);
  REXLOG_INFO("[moments] {} added {} offline coins, balance {}", id, credit, balance + credit);
}
