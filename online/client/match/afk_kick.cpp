#include "generated/default/nhllegacy_init.h"

#include "online/client/match/afk_kick.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <mutex>

#include <rex/logging.h>

#include "online/client/match/live_score.h"
#include "online/client/netplay/sim_pass.h"
#include "online/client/social/chat.h"
#include "shared/gameplay/skater_state.h"
#include "shared/input/pad_activity.h"

namespace nhl::afk_kick {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using std::chrono::seconds;

constexpr seconds kLimit{120}, kShootoutLimit{40}, kWarnBefore{30};  // Online Shootout: an attempt is 10 s, so two rounds
constexpr int kModeTeamPlay = 3, kModeClub = 5, kModeHut = 6, kModeShootout = 2;  // OSDK_gameMode
constexpr milliseconds kLongestStep{1000};  // a hang or a load between two ticks is not idle time

std::mutex g_mutex;
bool g_playing = false, g_warned = false, g_told = false, g_send = false, g_boxed = false;
int g_mode = -1;
uint32_t g_actions = 0;
milliseconds g_idle{0};
Clock::time_point g_last{};

seconds Limit() {
  static const seconds asked = [] {
    const char* v = std::getenv("NHL_AFK_SECONDS");
    return seconds(v && *v ? std::max(20, std::atoi(v)) : 0);
  }();
  return asked.count() ? asked : g_mode == kModeShootout ? kShootoutLimit : kLimit;
}

// The player this copy's user is held to serves a penalty: there is nothing to do with the controller. Their
// lineup entry has owner 0 on their own copy only (a remote human's is their slot << 8, a CPU's ~0). The game's own
// "local pro" (sub_834DC8A8) is the first controller's, the same player on every copy. An entry that holds
// nobody goes by its controller. Team games only: elsewhere a controller moves off a boxed player by itself.
bool InBox(uint8_t* base) {
  constexpr uint32_t kGameData = 0x83BFE99C, kControllers = 0x83C86230;
  const uint32_t gd = REX_LOAD_U32(kGameData);
  for (uint32_t team = 0; gd && team < 2; ++team) {
    const uint32_t lineup = REX_LOAD_U32(gd + 0x68 + 4 * team);
    for (uint32_t entry = 0; lineup && entry < 6; ++entry) {
      if (REX_LOAD_U32(lineup + 48 * entry) != 0) continue;
      int held = int32_t(REX_LOAD_U32(lineup + 48 * entry + 0x28));
      if (held < 0) {
        const int player = int8_t(REX_LOAD_U8(kControllers + 160 * (team * 6 + entry) + 2));
        held = player < 0 ? -1 : player % 20;
      }
      return held >= 0 && held < 20 && REX_LOAD_U8(skaters::Penalty(int(team), held) + 2) != 0;
    }
  }
  return false;
}

}  // namespace

void Tick(uint8_t* base, bool playing, int mode) {
  std::lock_guard lock(g_mutex);
  g_mode = mode;
  const auto now = Clock::now();
  const uint32_t actions = pad_activity::Count();
  if (!playing || !g_playing || actions != g_actions) {
    if (!playing || !g_playing) g_told = g_send = false;
    g_playing = playing;
    g_actions = actions;
    g_idle = milliseconds(0);
    g_warned = false;
    g_last = now;
    return;
  }
  const auto step = std::min(std::chrono::duration_cast<milliseconds>(now - g_last), kLongestStep);
  if (step.count() <= 0) return;
  g_last = now;
  if (g_told) return;
  // A shootout shows no scoreboard: its attempts are live play. In a team game's only a shooter and a goalie have something to do.
  const bool team = mode == kModeTeamPlay || mode == kModeClub;
  if (!live_score::Shown() && (team || !ReadPlayState(base).live())) return;
  const bool boxed = team && InBox(base);
  if (boxed != g_boxed) REXLOG_INFO("[afk] this player {} the penalty box", boxed ? "is in" : "left");
  g_boxed = boxed;
  if (boxed) {  // the full limit again once they are out
    g_idle = milliseconds(0);
    g_warned = false;
    return;
  }
  g_idle += step;
  const seconds limit = Limit(), warn = std::min(kWarnBefore, limit / 2);
  if (!g_warned && g_idle >= limit - warn) {
    g_warned = true;
    chat::PostMatchNotice("Are you still there?", "Move within " + std::to_string(warn.count()) +
                          (mode == kModeHut ? " seconds or you leave the match with a loss and no coins."
                               : " seconds or you leave the match with a loss."));
  }
  if (g_idle >= limit) {
    g_told = g_send = true;
    REXLOG_INFO("[afk] no controller action in {} s of play: telling the server", limit.count());
  }
}

std::optional<std::string> TakeOutgoing() {
  std::lock_guard lock(g_mutex);
  if (!g_send) return std::nullopt;
  g_send = false;
  return "afk";
}

// "out": this player was taken out; "gone\t<name>": another player was.
void Received(std::string_view text) {
  std::lock_guard lock(g_mutex);
  REXLOG_INFO("[afk] server: {}", text);
  if (text == "out") {
    chat::PostMatchNotice("Removed for inactivity",
                          g_mode == kModeHut ? "You were away from the controller. The match is a loss and pays no coins."
                                : "You were away from the controller. The match counts as a loss.");
  } else if (text.starts_with("gone\t")) {
    chat::PostMatchNotice("Player removed", std::string(text.substr(5)) + " was away from the controller.");
  }
}

}  // namespace nhl::afk_kick
