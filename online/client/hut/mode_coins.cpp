#include "online/client/hut/mode_coins.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "online/client/hut/hut_coins.h"
#include "online/client/match/match_rules.h"
#include "online/client/social/chat.h"
#include "online/client/spectating/midjoin.h"
#include "online/client/spectating/observer.h"
#include "shared/input/pad_activity.h"

REX_EXTERN(__imp__sub_829FE888);
REX_EXTERN(__imp__sub_82A05B58);
REX_EXTERN(__imp__sub_829F7368);
REX_EXTERN(sub_83475E08);
REX_EXTERN(__imp__sub_82C360A0);

namespace nhl::mode_coins {
namespace {

constexpr uint32_t kMaxBalance = 10000;  // the server's MAX_BALANCE (hut/outside.rs)
// A whole match of 5 minute periods, win and loss; the server has the same.
constexpr double kOnline[2] = {1500, 1350}, kOffline[2] = {600, 500};
constexpr int kStep = 50, kPeriod = 1200;
constexpr int kModeHut = 6, kModeShootout = 2;  // OSDK_gameMode

constexpr uint32_t kProfile = 0x83BC8564, kBalance = 0x10000 - 9680;  // u32 balance, u32 the most it holds
constexpr uint32_t kTeamStats = 0x83C1D120, kTeamStatsSize = 1876;    // both teams' stats, home then away
constexpr uint32_t kRules = 0x83C1D218, kTicksPerSecond = 72;         // ticks (30 a real second) for a second of the clock

std::mutex g_mutex;
int g_last_clock = 1 << 30;
bool g_counted = false;   // this match's Game Awards were worked out
uint32_t g_actions = 0;   // pad_activity::Count() at its start
int g_added = 0;          // what it has put in the balance
int g_paid = -1;          // the server's answer; -1: none yet
bool g_connected = false, g_told = false, g_send = false;

void NewMatch() {
  g_counted = g_told = g_send = false;
  g_added = 0;
  g_paid = -1;
  g_actions = pad_activity::Count();
}

int Elapsed(PPCContext& ctx, uint8_t* base) {
  PPCContext c = ctx;
  sub_83475E08(c, base);
  return c.r3.s32;
}

int Goals(PPCContext& ctx, uint8_t* base, uint32_t side) {
  PPCContext c = ctx;
  c.r3.u64 = REX_LOAD_U32(kTeamStats) + side * kTeamStatsSize;
  c.r4.u64 = 0;
  __imp__sub_82C360A0(c, base);
  return c.r3.s32;
}

// Minutes of a period, from the clock's speed: 5 ticks is a 3 minute period, 7 or 8 a 5 minute one.
int Minutes(uint8_t* base) {
  const uint32_t rules = REX_LOAD_U32(kRules);
  const int ticks = rules ? int(REX_LOAD_U32(rules + kTicksPerSecond)) : 0;
  return (ticks * 2 + 1) / 3;
}

// The balance and the most it holds.
uint32_t Balance(uint8_t* base) {
  const uint32_t profile = REX_LOAD_U32(kProfile);
  return profile ? profile + kBalance : 0;
}

// Moves the balance from what this match has put in so far to `coins` (g_mutex held).
void Settle(uint8_t* base, int coins) {
  const uint32_t at = Balance(base);
  if (!at || coins == g_added) return;
  const int64_t now = int64_t(REX_LOAD_U32(at)) + coins - g_added;
  REX_STORE_U32(at, uint32_t(std::clamp<int64_t>(now, 0, kMaxBalance)));
  g_added = coins;
  REXLOG_INFO("[mode-coins] this match pays {}: {} coins to redeem", coins, REX_LOAD_U32(at));
}

int Worth(PPCContext& ctx, uint8_t* base, uint32_t side) {
  const int mode = online::OnlineGameMode();
  if (mode == kModeShootout || online::ClubPractice() || (observer::On() && !midjoin::Playing())) return 0;
  const bool arcade = online::ArcadeThrees(), online = mode > 0;
  const int whole = 3 * (arcade ? 180 : kPeriod), clock = Elapsed(ctx, base);
  const int goals = Goals(ctx, base, side), against = Goals(ctx, base, 1 - side);
  const auto played = hut_coins::MatchActivity(base, side == 0, g_actions);
  const int minutes = arcade ? 3 : Minutes(base);
  // A race to a number of goals ends Arcade Threes early: it pays for its part of the clock.
  double part = std::clamp(double(clock) / whole, 0.0, 1.0);
  if (!online && !arcade && clock < whole) part = 0;
  const double length = arcade ? 0.5 : std::min(minutes, 5) / 5.0;
  const double rate = (online ? kOnline : kOffline)[goals > against ? 0 : 1];
  const int coins = played.afk ? 0 : int(rate * length * part / kStep + 1e-6) * kStep;
  REXLOG_INFO("[mode-coins] match over: mode {}, {} - {}, clock {} of {}, {} min periods, {} passes, {} shots, {} actions, "
              "{:.0f}% repeated{}: {} coins", mode, goals, against, clock, whole, minutes, played.passes, played.shots,
              played.actions, 100 * played.repeated, played.afk ? " (away)" : "", coins);
  return coins;
}

}  // namespace

void Tick(PPCContext& ctx, uint8_t* base) {
  const int clock = Elapsed(ctx, base);
  std::lock_guard lock(g_mutex);
  // The clock goes back by a little in a match too (a replay, a review).
  if (clock < g_last_clock && (g_counted || clock + 60 < g_last_clock)) NewMatch();
  g_last_clock = clock;
  if (!g_connected || g_told || pad_activity::Count() - g_actions < hut_coins::kMinActions ||
      pad_activity::Repeated(g_actions) > hut_coins::kMaxRepeated)
    return;
  g_told = g_send = true;
}

void SetGame(bool connected) {
  std::lock_guard lock(g_mutex);
  if (connected && !g_connected) NewMatch();
  g_connected = connected;
}

std::optional<std::string> TakeOutgoing() {
  std::lock_guard lock(g_mutex);
  if (!g_send) return std::nullopt;
  g_send = false;
  return "played";
}

void Received(uint8_t* base, std::string_view text) {
  REXLOG_INFO("[mode-coins] server: {}", text);
  if (!text.starts_with("paid\t")) return;
  std::lock_guard lock(g_mutex);
  g_paid = std::max(0, std::atoi(std::string(text.substr(5)).c_str()));
  Settle(base, g_paid);
  if (!g_paid) return;
  const uint32_t at = Balance(base);
  const bool full = at && REX_LOAD_U32(at) >= kMaxBalance;
  chat::PostMatchNotice("+" + std::to_string(g_paid) + " HUT coins",
                        full ? "You can't hold any more. Redeem them from the main menu." : "Redeem them from the main menu.");
}

}  // namespace nhl::mode_coins

// The balance's limits and rates, read before each use: 2,500 in the game.
extern "C" REX_FUNC(sub_829FE888) {
  const uint32_t at = ctx.r3.u32 + 12;
  __imp__sub_829FE888(ctx, base);
  if (const uint32_t balance = REX_LOAD_U32(at)) REX_STORE_U32(balance + 4, nhl::mode_coins::kMaxBalance);
}

// Works out the End Of Game Bonus once, for the Game Awards screen. r3: +4 the user's side (0 home), +8 the total,
// +32 and +44 its two parts, +48 their sum.
extern "C" REX_FUNC(sub_82A05B58) {
  using namespace nhl::mode_coins;
  const uint32_t bonus = ctx.r3.u32;
  __imp__sub_82A05B58(ctx, base);
  const uint32_t side = REX_LOAD_U32(bonus + 4);
  if (nhl::online::OnlineGameMode() == kModeHut || side > 1 || !REX_LOAD_U32(kTeamStats)) return;
  std::lock_guard lock(g_mutex);
  const int coins = g_paid >= 0 ? g_paid : Worth(ctx, base, side);
  g_counted = true;
  REX_STORE_U32(bonus + 32, coins);
  REX_STORE_U32(bonus + 44, 0);
  REX_STORE_U32(bonus + 48, coins);
  REX_STORE_U32(bonus + 8, coins);
}

// Puts that total in the balance (not after a HUT or a simulated game).
extern "C" REX_FUNC(sub_829F7368) {
  using namespace nhl::mode_coins;
  const uint32_t bonus = ctx.r3.u32, balance = REX_LOAD_U32(bonus + 0x10204);
  const uint32_t before = balance ? REX_LOAD_U32(balance) : 0;
  __imp__sub_829F7368(ctx, base);
  if (nhl::online::OnlineGameMode() == kModeHut || !balance) return;
  std::lock_guard lock(g_mutex);
  // The server's answer may have come first and be in already.
  REX_STORE_U32(balance, before);
  Settle(base, int(REX_LOAD_U32(bonus + 8)));
}
