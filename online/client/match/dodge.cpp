#include "online/client/match/dodge.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <vector>

#include <rex/logging.h>

#include "online/client/social/chat.h"

namespace nhl::dodge {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::seconds;

constexpr seconds kResultShown{12};
// The server says when a search ends; one that lost its connection is not told.
constexpr seconds kSearchShown{600};

enum class What { kNone, kWarning, kFined, kBanned };

std::mutex g_mutex;
What g_what = What::kNone;
bool g_hut = false, g_seen = false, g_send = false, g_connected = false;
int g_cost = 0, g_next = 0;     // coins, or the seconds of a ban
Clock::time_point g_until{};    // the card's end
Clock::time_point g_ban_end{};
// The search card, under any other: a dodger who searches again still reads what the dodge cost.
bool g_search_hut = false, g_search_seen = false;
int g_search_cost = 0;
Clock::time_point g_search_until{};

std::string Coins(int n) {
  std::string s = std::to_string(n);
  for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(size_t(i), ",");
  return s + (n == 1 ? " coin" : " coins");
}

std::string Time(int s) {
  const auto unit = [](int n, const char* name) { return std::to_string(n) + " " + name + (n == 1 ? "" : "s"); };
  if (s < 60) return unit(s, "second");
  return unit(s / 60, "minute") + (s % 60 ? " " + unit(s % 60, "second") : "");
}

std::vector<std::string> Fields(std::string_view text) {
  std::vector<std::string> out;
  for (size_t at = 0; at <= text.size();) {
    const size_t tab = std::min(text.find('\t', at), text.size());
    out.emplace_back(text.substr(at, tab - at));
    at = tab + 1;
  }
  return out;
}

std::optional<Card> Searching(Clock::time_point now) {
  if (now >= g_search_until) return std::nullopt;
  if (!g_search_seen) {
    g_search_seen = true;
    REXLOG_INFO("[dodge] search card shown: {} {}", g_search_cost, g_search_hut ? "coins" : "s ban");
  }
  return Card{"Only search if you can stay",
              "If you leave after an opponent is found and before the puck drops, " +
                  (g_search_hut ? "you lose " + Coins(g_search_cost) : "you can't search Ranked Versus for " + Time(g_search_cost)) + "."};
}

}  // namespace

std::optional<Card> Drawn() {
  const bool in_match = chat::InMatch();
  std::lock_guard lock(g_mutex);
  const auto now = Clock::now();
  if (g_what == What::kNone || now >= g_until) return in_match ? std::nullopt : Searching(now);
  switch (g_what) {
    case What::kWarning:
      if (in_match) return std::nullopt;
      if (!g_seen) {
        g_seen = g_send = true;
        REXLOG_INFO("[dodge] warning shown: {} {}", g_cost, g_hut ? "coins" : "s ban");
      }
      if (g_hut) return Card{"Leaving costs " + Coins(g_cost), "Leave before the puck drops and you lose " + Coins(g_cost) + ". It goes up with each match you dodge today."};
      return Card{"Leaving gets you a ban", "Leave before the puck drops and you can't search Ranked Versus for " + Time(g_cost) +
                                                ". It goes up with each match you dodge today."};
    case What::kFined:
      return Card{"You dodged a match", (g_cost ? "You lost " + Coins(g_cost) : std::string("You had no coins to lose")) + ". The next one today costs " + Coins(g_next) + "."};
    default: {
      const int left = int(std::chrono::ceil<seconds>(g_ban_end - now).count());
      if (left <= 0) return std::nullopt;
      return Card{"Banned from Ranked Versus", "You dodged a match. You can search again in " + Time(left) + "."};
    }
  }
}

void SetGame(bool connected) {
  std::lock_guard lock(g_mutex);
  if (g_connected && !connected && g_what == What::kWarning) g_what = What::kNone;
  g_connected = connected;
  if (!connected) g_send = false;
}

std::optional<std::string> TakeOutgoing() {
  std::lock_guard lock(g_mutex);
  if (!g_send) return std::nullopt;
  g_send = false;
  return "seen";
}

void Received(std::string_view text) {
  const auto f = Fields(text);
  const auto number = [&](size_t i) { return i < f.size() ? std::max(0, std::atoi(f[i].c_str())) : 0; };
  std::lock_guard lock(g_mutex);
  REXLOG_INFO("[dodge] server: {}", text);
  const auto now = Clock::now();
  if (f[0] == "search" && f.size() >= 3) {
    g_search_hut = f[1] == "hut";
    g_search_cost = number(2);
    g_search_until = now + kSearchShown;
    g_search_seen = false;
    if (g_what == What::kWarning) g_what = What::kNone;
  } else if (f[0] == "warn" && f.size() >= 4) {
    g_search_until = {};
    g_what = What::kWarning;
    g_hut = f[1] == "hut";
    g_cost = number(2);
    g_until = now + seconds(number(3));
    g_seen = g_send = false;
  } else if (f[0] == "over") {
    g_search_until = {};
    if (g_what == What::kWarning) g_what = What::kNone;
  } else if (f[0] == "fined" && f.size() >= 3) {
    g_what = What::kFined;
    g_cost = number(1);
    g_next = number(2);
    g_until = now + kResultShown;
  } else if (f[0] == "banned" && f.size() >= 2) {
    g_what = What::kBanned;
    g_ban_end = now + seconds(number(1));
    g_until = now + kResultShown;
  }
}

}  // namespace nhl::dodge
