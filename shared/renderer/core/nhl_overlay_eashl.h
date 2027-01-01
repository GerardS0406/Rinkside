// What the parts of the F1 menu's EASHL page share: nhl_overlay_eashl.cpp (the page, the leaderboard, the clubs), _pro.cpp (My Pro) and
// _club.cpp (a club, the Performance Tracker).
#pragma once

#include <functional>
#include <string>

#include "online/client/eashl/eashl_site.h"
#include "shared/renderer/core/nhl_overlay_hut.h"

namespace nhl::ui::eashl {

using eashl_site::At;
using eashl_site::Int;
using eashl_site::Json;
using eashl_site::List;
using eashl_site::Site;
using eashl_site::Text;

// Asks the server to change something (eashl_site::Do), one thing at a time. `then`: once it went through.
void Tell(const char* what, Json body, std::function<void()> then = {});
bool Busy();
void Say(const std::string& text, bool good);  // "" for nothing
void Said();                                   // draws it
bool Silent();                                 // there is nothing to draw

// A button that asks once more before it does it.
bool Sure(const char* label, const char* again, const char* about);
void Forget();  // no question is open any more

enum Tab { kPlayers, kPro, kClub, kTracker, kClubs, kTabs };
void Go(Tab tab, int club = 0);  // `club`: on Clubs, the one to look at

void DrawPro(rex::ui::ImGuiDrawer* drawer, const Site& site);
void DrawOwnClub(rex::ui::ImGuiDrawer* drawer, const Site& site);
void DrawOneClub(rex::ui::ImGuiDrawer* drawer, const Site& site);
void DrawTracker(const Site& site);
void ForgetPro();  // another player: their changes are not this one's

std::string Ago(double at);
void Logo(rex::ui::ImGuiDrawer* drawer, int team, const std::string& letters, float size);  // at the cursor
std::string About(const Json& club);  // "12 of 50 members, ask to join"

}  // namespace nhl::ui::eashl
