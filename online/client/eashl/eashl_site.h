// EASHL for the F1 menu's page: what the website's EASHL page shows and does (documentation/servers/eashl-pro.md), asked of the match server
// on a thread of its own. The menu reads the newest Site and draws it. The answers stay the server's own JSON: the page
// (shared/renderer/core/nhl_overlay_eashl*.cpp) reads them through eashl_rules.h and the few helpers here.
#pragma once

#include <json.hpp>
#include <memory>
#include <string>

namespace nhl::eashl_site {

using Json = nlohmann::json;

// Each null until its first answer.
struct Site {
  Json catalog;   // My Pro's settings, player types, attributes, boosts
  Json pro;       // the player's builds
  Json mine;      // their club, or the ways into one
  Json tracker;   // their Performance Tracker
  Json players;   // the leaderboard asked for
  Json standings; // the clubs' standings and last games
  Json found;     // the clubs found by name
  Json club;      // the club looked at
  std::string trouble;  // why nothing new comes ("" when it does)
};

enum class View { kPlayers, kPro, kClub, kTracker, kClubs, kOneClub };

// The menu is on this view: what it shows is kept fresh while this is called each frame. `which`: the leaderboard's "period=…&board=…", the name
// searched for among the clubs, or a club's id.
void Look(View view, const std::string& which = "");
std::shared_ptr<const Site> Get();

struct Result {
  bool ok = false;
  std::string error;  // why not, for the player
};
// One thing at a time: a ticket to Take() the result with, 0 while another is under way.
// `what`: "build" (the builds) or "act" (the club). The Site has the change by the time the result is there.
int Do(const std::string& what, Json body);
bool Take(int ticket, Result* out);

// Reading JSON that may lack what is asked for.
int Int(const Json& j, const char* key, int fallback = 0);
std::string Text(const Json& j, const char* key);
const Json& At(const Json& j, const char* key);  // null when there is none
// The parts of an array; nothing for anything else.
const Json& List(const Json& j, const char* key);

}  // namespace nhl::eashl_site
