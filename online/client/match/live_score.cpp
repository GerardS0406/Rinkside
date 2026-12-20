// The live score of an online game (online/client/match/live_score.h).

#include "online/client/match/live_score.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <map>
#include <mutex>
#include <thread>

#include <fmt/format.h>
#include <rex/logging.h>

#include "online/client/profile/account.h"
#include "online/client/social/discord_presence.h"
#include "online/client/network/online.h"

namespace nhl::live_score {
namespace {

using Clock = std::chrono::steady_clock;
constexpr auto kFresh = std::chrono::milliseconds(1500);  // a box not drawn for this long is gone
constexpr auto kSendEvery = std::chrono::seconds(5);       // the clock changes every second
constexpr auto kResendEvery = std::chrono::seconds(20);    // the same board, so the server knows it's live
constexpr float kRowTolerance = 10;                        // boxes of one row, in screen pixels

std::atomic<int> g_side{-1};  // SetSide(): 0 home, 1 away, -1 unknown

struct Box {
  Kind kind = Kind::kStock;
  std::string text;
  float x = 0, y = 0;
  Clock::time_point at;
};

std::mutex g_mutex;
// By position (a few pixels' buckets): a box is redrawn every frame at the same place.
std::map<std::pair<int, int>, Box> g_boxes;

bool LogOn() {
  static const bool on = [] {
    const char* v = std::getenv("NHL_LIVE_SCORE_LOG");
    return v && *v && *v != '0';
  }();
  return on;
}

bool Digits(const std::string& s, size_t most) {
  return !s.empty() && s.size() <= most && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); });
}

// A team's short name: "VAN", an EASHL club's abbreviation, or "(A)" / "(H)" when both
// sides play the same team.
bool Team(const std::string& s) {
  return !s.empty() && s.size() <= 5 &&
         std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '(' || c == ')'; }) &&
         std::any_of(s.begin(), s.end(), [](unsigned char c) { return std::isalpha(c); });
}

// "1st", "2nd", "3rd", "OT", "2OT", "SO", "Final"...: short, letters in it, no clock.
bool Period(const std::string& s) {
  return !s.empty() && s.size() <= 6 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c); }) &&
         std::any_of(s.begin(), s.end(), [](unsigned char c) { return std::isalpha(c); });
}

// "12:34", or "45.3" in a period's last minute.
bool GameClock(const std::string& s) {
  const auto colon = s.find(':'), dot = s.find('.');
  if (colon != std::string::npos) return Digits(s.substr(0, colon), 2) && Digits(s.substr(colon + 1), 2) && s.size() - colon == 3;
  if (dot != std::string::npos) return Digits(s.substr(0, dot), 2) && Digits(s.substr(dot + 1), 1);
  return false;
}

// "2ND" as the stock scorebug writes it, "2nd" (forfeit.cpp, the server and the website read it).
std::string StockPeriod(std::string p) {
  if (p.size() == 3 && std::isdigit(uint8_t(p[0])))
    for (size_t i = 1; i < p.size(); ++i) p[i] = char(std::tolower(uint8_t(p[i])));
  if (p == "FINAL") p = "Final";
  return p;
}

// The score box nearest right of `team` in its row; -1 when none.
int ScoreRightOf(const std::vector<Box>& boxes, const Box& team) {
  int score = -1;
  float best = 1e9f;
  for (const Box& b : boxes)
    if (b.kind == Kind::kScore && Digits(b.text, 2) && std::fabs(b.y - team.y) < kRowTolerance && b.x > team.x &&
        b.x - team.x < best) {
      best = b.x - team.x;
      score = std::atoi(b.text.c_str());
    }
  return score;
}

// The Classic Broadcast scorebug (live_score.h): two team boxes, one over the other at the same x,
// each with a score box right of it (other team-sized boxes, such as the power play header's
// team, have none), away on top; and the period and clock boxes.
std::optional<Board> Classic(const std::vector<Box>& boxes) {
  std::vector<std::pair<const Box*, int>> teams;  // with its score
  const Box *period = nullptr, *clock = nullptr;
  for (const Box& b : boxes) {
    if (b.kind == Kind::kTeam && Team(b.text))
      if (const int score = ScoreRightOf(boxes, b); score >= 0) teams.push_back({&b, score});
    if (b.kind == Kind::kPeriod && Period(b.text)) period = &b;
    if (b.kind == Kind::kClock && GameClock(b.text)) clock = &b;
  }
  if (!period) return std::nullopt;
  std::sort(teams.begin(), teams.end(), [](const auto& a, const auto& b) { return a.first->y < b.first->y; });
  for (size_t i = 0; i < teams.size(); ++i)
    for (size_t j = i + 1; j < teams.size(); ++j) {
      const Box &top = *teams[i].first, &bottom = *teams[j].first;
      // A box and its drop shadow, a pixel or two apart, are one box: the pair is two rows.
      if (bottom.y - top.y < kRowTolerance || std::fabs(bottom.x - top.x) > 4) continue;
      Board board;
      board.away = top.text;
      board.away_score = teams[i].second;
      board.home = bottom.text;
      board.home_score = teams[j].second;
      board.period = StockPeriod(period->text);
      if (clock) board.clock = clock->text;
      return board;
    }
  return std::nullopt;
}

// NHL_LIVE_SCORE_LOG=1: when no board reads, the scorebug-sized boxes on screen (every 10 s).
void LogUnread(const std::vector<Box>& boxes) {
  static std::mutex mutex;  // Shown() runs on the render thread too
  static auto last = Clock::now() - std::chrono::seconds(10);
  if (!LogOn() || boxes.empty()) return;
  std::lock_guard lock(mutex);
  if (Clock::now() - last < std::chrono::seconds(10)) return;
  last = Clock::now();
  std::string list;
  for (const Box& b : boxes) list += fmt::format(" [{} '{}' {:.0f},{:.0f}]", int(b.kind), b.text, b.x, b.y);
  REXLOG_INFO("[live-score] no board in{}", list);
}

// The board on screen now: the Classic scorebug's, else the fresh stock boxes, by rows, the
// first row that reads as one.
std::optional<Board> Current() {
  std::vector<Box> boxes;
  {
    std::lock_guard lock(g_mutex);
    const auto now = Clock::now();
    for (auto it = g_boxes.begin(); it != g_boxes.end();) {
      if (now - it->second.at > kFresh) {
        it = g_boxes.erase(it);
      } else {
        boxes.push_back(it->second);
        ++it;
      }
    }
  }
  if (auto board = Classic(boxes)) return board;
  const std::vector<Box> all = boxes;
  std::erase_if(boxes, [](const Box& b) { return b.kind != Kind::kStock; });
  std::sort(boxes.begin(), boxes.end(), [](const Box& a, const Box& b) { return a.y < b.y; });
  for (size_t i = 0; i < boxes.size();) {
    size_t j = i + 1;
    while (j < boxes.size() && boxes[j].y - boxes[i].y < kRowTolerance) ++j;
    std::vector<Box> row(boxes.begin() + i, boxes.begin() + j);
    std::sort(row.begin(), row.end(), [](const Box& a, const Box& b) { return a.x < b.x; });
    std::vector<std::string> texts;
    for (size_t k = 0; k < row.size(); ++k) {
      // A box and its drop shadow, a pixel or two apart: one box.
      if (k && row[k].text == row[k - 1].text && std::fabs(row[k].x - row[k - 1].x) < 4) continue;
      texts.push_back(row[k].text);
    }
    if (auto board = Parse(texts)) return board;
    i = j;
  }
  LogUnread(all);
  return std::nullopt;
}

void Run() {
  std::optional<Board> sent, logged;
  int sent_side = -1;
  auto sent_at = Clock::now() - kResendEvery;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    const std::optional<Board> board = Current();
    if (!board) continue;
    if (LogOn()) {
      Board shown = *board;
      shown.clock.clear();
      if (shown != logged) {
        REXLOG_INFO("[live-score] {} {} - {} {} ({} {})", board->away, board->away_score, board->home_score,
                    board->home, board->period, board->clock);
        logged = shown;
      }
    }
    if (!online::Enabled() || !account::Available()) continue;
    const auto now = Clock::now();
    const int side = g_side.load(std::memory_order_relaxed);
    const bool same = board == sent && side == sent_side;
    if (now - sent_at < (same ? kResendEvery : kSendEvery)) continue;
    // Parse() lets through letters, digits, '(', ')', ':' and '.' only: nothing to escape.
    const std::string body = "{\"away\":\"" + board->away + "\",\"home\":\"" + board->home +
                             "\",\"away_score\":" + std::to_string(board->away_score) +
                             ",\"home_score\":" + std::to_string(board->home_score) + ",\"period\":\"" +
                             board->period + "\",\"clock\":\"" + board->clock + "\"" +
                             (side == 0 ? ",\"side\":\"home\"" : side == 1 ? ",\"side\":\"away\"" : "") + "}";
    account::PostLiveScore(body);
    if (LogOn()) REXLOG_INFO("[live-score] sent {}", body);
    sent = board;
    sent_side = side;
    sent_at = now;
  }
}

}  // namespace

bool Wanted() {
  // NHL_RINK_FEED: an observer copy's live rink also sends the board (online/client/spectating/rink_feed.cpp).
  // Discord Rich Presence shows the score too, offline included (online/client/social/discord_presence.h).
  static const bool wanted = LogOn() || std::getenv("NHL_RINK_FEED") || account::Available() ||
                             discord_presence::Enabled();
  return wanted;
}

std::optional<Board> Shown() { return Current(); }

void SetSide(int side) {
  g_side.store(side == 0 || side == 1 ? side : -1, std::memory_order_relaxed);
  if (LogOn()) REXLOG_INFO("[live-score] side {}", side == 0 ? "home" : side == 1 ? "away" : "unknown");
}

Kind KindOf(float right) {
  // The box runs -2..right; widths logged in a match (runs r57, r60).
  constexpr struct {
    float right;
    Kind kind;
  } kWidths[] = {{70.5f, Kind::kStock}, {72.0f, Kind::kTeam}, {44.0f, Kind::kScore}, {84.0f, Kind::kPeriod}, {91.0f, Kind::kClock}};
  for (const auto& w : kWidths)
    if (std::fabs(right - w.right) < 0.25f) return w.kind;
  return Kind::kNone;
}

void OnBoxDrawn(Kind kind, const std::string& text, float x, float y) {
  if (kind == Kind::kNone || !std::isfinite(x) || !std::isfinite(y) || text.empty() || text.size() > 16) return;
  static std::once_flag started;
  std::call_once(started, [] { std::thread(Run).detach(); });
  std::lock_guard lock(g_mutex);
  if (g_boxes.size() > 256) g_boxes.clear();
  g_boxes[{int(std::lround(x / 4)), int(std::lround(y / 4))}] = Box{kind, text, x, y, Clock::now()};
}

std::optional<Board> Parse(const std::vector<std::string>& row) {
  if (row.size() < 5 || row.size() > 6) return std::nullopt;
  if (!Team(row[0]) || !Digits(row[1], 2) || !Team(row[2]) || !Digits(row[3], 2) || !Period(row[4])) return std::nullopt;
  if (row.size() == 6 && !GameClock(row[5])) return std::nullopt;
  Board b;
  b.away = row[0];
  b.away_score = std::atoi(row[1].c_str());
  b.home = row[2];
  b.home_score = std::atoi(row[3].c_str());
  b.period = row[4];
  if (row.size() == 6) b.clock = row[5];
  return b;
}

}  // namespace nhl::live_score
