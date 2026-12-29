// Offline skater overalls. Keep the guest's attribute selection and per-attribute
// weights, including changes made in Edit Player. Only the two six-part skater
// tables use this composition. No changes to worth2.brk or the online roster.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"

REX_EXTERN(__imp__sub_82A61210);
REX_EXTERN(__imp__sub_82A5D530);

namespace {
constexpr int kForward = 9, kDefense = 6;
constexpr int kHands = 1, kAwareness = 2, kSkating = 3;
constexpr int kForwardWeights[] = {20, 18, 20, 20, 8, 14};
constexpr int kDefenseWeights[] = {8, 14, 12, 14, 10, 42};
// Return addresses of the six calls in sub_82A61210, in category order.
constexpr uint32_t kReturns[] = {0x82A615C8, 0x82A615E8, 0x82A61608, 0x82A6163C, 0x82A6165C, 0x82A6167C};

bool Enabled() {
  static const bool enabled = [] {
    const char* online = std::getenv("NHL_ONLINE");
    const char* setting = std::getenv("NHL_SKATER_OVR");
    return !(online && *online && std::strcmp(online, "0") != 0) && !(setting && *setting == '0');
  }();
  return enabled;
}

struct Category {
  int sum, weight, score;
};

struct Calculation {
  int table;
  unsigned count = 0;
  std::array<Category, 6> parts{};
};

// The guest calls the scorer synchronously. Keep separate, nested frames so
// another thread or a nested calculation cannot contribute to this player.
thread_local Calculation* current = nullptr;

int Score(int table, int index, int sum, int weight, int original) {
  // Forward puck skills and offensive awareness start at 31 instead of 20.
  const bool rescale = table == kForward && (index == kHands || index == kAwareness);
  const int low = rescale ? 31 : 40;
  const int high = index == kSkating ? 93 : 94;
  const bool overflow = (index == kHands || index == kSkating) && sum > high * weight;
  if (!rescale && !overflow) return original;
  const int score = (sum - low * weight) * 1000 / ((high - low) * weight);
  return overflow ? score : std::clamp(score, 0, 999);
}

void Trace(const Calculation& calc, int tenths) {
  static const bool trace = [] {
    const char* value = std::getenv("NHL_SKATER_OVR_TRACE");
    return value && *value == '1';
  }();
  if (!trace) return;
  const auto& p = calc.parts;
  REXLOG_INFO("[skater-ovr] {} {}/{} {}/{} {}/{} {}/{} {}/{} {}/{} => {}", calc.table,
              p[0].sum, p[0].weight, p[1].sum, p[1].weight, p[2].sum, p[2].weight,
              p[3].sum, p[3].weight, p[4].sum, p[4].weight, p[5].sum, p[5].weight, tenths);
}
}  // namespace

REX_HOOK_RAW(sub_82A5D530) {
  auto* calc = current;
  if (!calc || calc->count >= calc->parts.size() || ctx.lr != kReturns[calc->count] ||
      ctx.r4.u8 != calc->table || ctx.r7.u32 != 6 || ctx.r8.u32 != 2 * calc->count || ctx.r6.s32 <= 0)
    return __imp__sub_82A5D530(ctx, base);

  const int sum = ctx.r5.s32, weight = ctx.r6.s32;
  __imp__sub_82A5D530(ctx, base);
  const int index = calc->count++;
  calc->parts[index] = {sum, weight, Score(calc->table, index, sum, weight, ctx.r3.s32)};
}

REX_HOOK_RAW(sub_82A61210) {
  const int table = ctx.r4.u8;
  const uint32_t breakdown = ctx.r8.u32;
  // r9 selects stored (offset by 36) or absolute attributes. The guest
  // converts either representation before the six scorer calls.
  const bool skater = (table == kForward || table == kDefense) && Enabled();
  Calculation calc{table};
  auto* outer = current;
  current = skater ? &calc : nullptr;
  __imp__sub_82A61210(ctx, base);
  current = outer;
  if (calc.count != calc.parts.size()) return;

  const auto* weights = table == kForward ? kForwardWeights : kDefenseWeights;
  int total = 0;
  for (unsigned i = 0; i < calc.parts.size(); ++i) {
    total += weights[i] * calc.parts[i].score;
    // Extra credit affects OVR only. Category display bytes stay in range.
    if (breakdown) REX_STORE_U8(breakdown + 1 + i, std::min(99, calc.parts[i].score / 10));
  }
  // The caller can request tenths. It takes the integer part for a card.
  const int tenths = std::clamp(total / 100, 360, 999);
  ctx.r3.u64 = tenths;
  if (breakdown) REX_STORE_U8(breakdown, tenths / 10);
  Trace(calc, tenths);
}
