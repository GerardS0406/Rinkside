// The live score of an online game, for the website's and launcher's game lists. The
// in-game scoreboard is laid out with the menus' text fields (online/client/lobby/lobby_pictures.cpp
// hooks them). The stock scorebug: six boxes 70.5 units wide in one row, left to right the away
// team, its score, the home team, its score, the period and the clock. The Classic Broadcast
// scorebug (documentation/game/broadcast-overlays.md) stacks them: the clock (91 wide) over the
// period ("2ND", 84), then the away team (72) over the home team, each with its score (44) to
// its right. While a signed-in
// player's game shows it, the board goes to the match server (POST /api/live) every
// few seconds; the server shows it on the game the player is in. With it goes the
// player's own side (home / away) from the match setup, so the website and launcher can
// list who plays on which team.
//
// NHL_LIVE_SCORE_LOG=1 logs each new score or period (offline too).

#pragma once

#include <optional>
#include <string>
#include <vector>

namespace nhl::live_score {

// Whether to read the scoreboard: a signed-in account (offline activity included),
// Discord presence, the rink feed, or the dev log.
bool Wanted();

// This copy's side in the match (0 home, 1 away; -1 unknown), from the match setup
// (online/client/spectating/observer.cpp), sent with the scoreboard.
void SetSide(int side);

// Which scorebug box a text field is, by its layout's width (right edge); kNone for any other.
enum class Kind { kNone, kStock, kTeam, kScore, kPeriod, kClock };
Kind KindOf(float right);

// A scorebug box of `kind` drawn at screen position x, y.
void OnBoxDrawn(Kind kind, const std::string& text, float x, float y);

struct Board {
  std::string away, home;
  int away_score = 0, home_score = 0;
  std::string period, clock;  // clock "" when not shown
  bool operator==(const Board&) const = default;
};

// A row of boxes, left to right, as the scoreboard (nothing when it isn't one).
std::optional<Board> Parse(const std::vector<std::string>& row);

// The scoreboard on screen now, if one is (the live rink feed, online/client/spectating/rink_feed.cpp).
std::optional<Board> Shown();

}  // namespace nhl::live_score
