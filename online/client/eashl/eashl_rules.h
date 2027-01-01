// My Pro's rules for the F1 menu, to show a build as it is changed: XP, overall, what one setting does to another. The same as the website's
// (online/matchserver/web/eashl-rules.js) and the server's (blazeserver components/pro/build.rs), which has the last word.
// `c` is always the catalog, `slot` a position (0 C, 1 LW, 2 RW, 3 D, 5 G).
#pragma once

#include <map>
#include <string>
#include <vector>

#include "online/client/eashl/eashl_site.h"

namespace nhl::eashl_rules {

using eashl_site::Json;
using Ratings = std::vector<int>;

const Json& Position(const Json& c, int slot);
bool Goalie(int slot);
std::vector<const Json*> Types(const Json& c, int slot);
const Json& Type(const Json& c, int slot, int type);
const Json& Categories(const Json& c, int slot);  // [{name, attributes: [[id, name], …]}, …]
const Json& Setting(const Json& c, const std::string& id);

int Next(const Json& c, const Json& type, int attribute, int rating);  // the XP of one more point
int Spent(const Json& c, const Json& type, const Json& category, const Ratings& r);
int Reach(const Json& c, const Json& type, const Json& category, const Ratings& r, int attribute);  // the most it can go to
int Overall(const Json& c, int slot, const Ratings& r);

std::vector<const Json*> Places(const Json& c, int slot);  // the equipment that takes boosts
const Json* Boost(const Json& c, int item);                // null for an empty place
int Amount(const Json& c, int item);
std::vector<const Json*> Fitting(const Json& c, int slot, const Json& place);
std::map<int, int> Added(const Json& c, const Json& boosts);  // attribute -> what the boosts add
Ratings Boosted(const Json& c, int slot, int type, Ratings r, const Json& boosts);  // with the boosts, up to the type's caps, as the game's

// A boost pack is a whole set of ratings: while one is equipped the game plays with it, and with none of the build's own or its boosts.
std::vector<const Json*> Packs(const Json& c, int slot);
const Json* Pack(const Json& c, int id);  // null for none
Ratings Packed(const Json& c, Ratings r, int pack);  // what a build of these ratings is played with while the pack is on

// `view` with setting `id` at `v`, and what the game changes with it; `base` is how it was.
Json Put(const Json& c, const Json& view, const Json& base, const std::string& id, const Json& v);
const char* Shut(const Json& c, const Json& view, const Json& setting);  // why it can't be changed now, or null
bool Absent(const Json& view, const Json& setting);
bool Offered(const Json& view, const Json& option);

const char* Letter(int grade);  // the game's letter for a grade of 0 to 100

}  // namespace nhl::eashl_rules
