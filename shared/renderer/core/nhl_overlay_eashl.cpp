// The F1 menu's EASHL page: the website's EASHL page (documentation/servers/eashl-pro.md) in the game. The leaderboard, My Pro
// (nhl_overlay_eashl_pro.cpp), the player's club and Performance Tracker (nhl_overlay_eashl_club.cpp), and every club.
#include "shared/renderer/core/nhl_overlay_eashl.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <vector>

#include "online/client/hut/hut_site.h"
#include "online/client/profile/account.h"
#include "shared/renderer/core/nhl_overlay.h"
#include "shared/renderer/core/rinkside_style.h"

namespace nhl::ui {
namespace eashl {
namespace {
using rinkside::Px;

struct Column {
  const char *key, *head, *name;
};
constexpr Column kSkaters[] = {{"ppg", "P/GP", "Points per game"}, {"games", "GP", "Games played"}, {"goals", "G", "Goals"}, {"assists", "A", "Assists"},
                               {"points", "PTS", "Points"}, {"plus_minus", "+/-", "Plus/minus"}, {"wins", "W", "Wins"}};
constexpr Column kGoalies[] = {{"save_pct", "SV%", "Save percentage"}, {"games", "GP", "Games played"}, {"wins", "W", "Wins"}, {"losses", "L", "Losses"},
                               {"otl", "OTL", "Overtime losses"}, {"gaa", "GAA", "Goals against average"}, {"shutouts", "SO", "Shutouts"}};
constexpr int kColumns = 7, kPage = 50;

struct Page {
  std::string player;
  int tab = kPlayers, club = 0;
  int ticket = 0;
  std::function<void()> then;
  std::string said, sure;
  bool good = false;
  double said_at = 0;
  // The leaderboard
  int period = 2, group = 0, by = 0, shown = kPage;
  char find[48] = {}, club_name[32] = {};
  std::string looked;  // the club name searched for: what was typed, once the typing stops
  double typed = 0;
};
Page g_page;

double Number(const Json& p, const char* key) {
  const Json& v = At(p, key);
  return v.is_number() ? v.get<double>() : v.is_string() ? std::atof(v.get<std::string>().c_str()) : 0;
}
std::string Shown(const Json& p, const char* key) {
  const Json& v = At(p, key);
  char s[32];
  if (std::string(key) == "ppg") std::snprintf(s, sizeof(s), "%.2f", Number(p, "points") / std::max(1.0, Number(p, "games")));
  else if (v.is_string()) return v.get<std::string>();
  else std::snprintf(s, sizeof(s), std::string(key) == "plus_minus" && Number(p, key) > 0 ? "+%g" : "%g", Number(p, key));
  return s;
}

void Players(const Site& site) {
  Page& p = g_page;
  static const char* const kPeriods[] = {"This week", "This month", "All time"};
  static const char* const kGroups[] = {"Skaters", "Goalies"};
  const Column* columns = p.group ? kGoalies : kSkaters;
  if (rinkside::Segmented("##period", &p.period, kPeriods, 3)) p.shown = kPage;
  ImGui::SameLine();
  if (rinkside::Segmented("##group", &p.group, kGroups, 2)) p.by = 0, p.shown = kPage;
  ImGui::SetNextItemWidth(Px(230));
  std::array<const char*, kColumns> names;
  for (int i = 0; i < kColumns; ++i) names[size_t(i)] = columns[i].name;
  if (rinkside::Combo("##by", &p.by, names.data(), kColumns)) p.shown = kPage;
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (ImGui::InputTextWithHint("##find", "Find a player or club", p.find, sizeof(p.find))) p.shown = kPage;
  if (site.players.is_null()) return rinkside::Note("Loading...");

  // The server's own order is the first column's: it weighs the games played.
  const Column& by = columns[p.by];
  const int least = Int(site.players, "min_games", 1);
  const bool low = std::string(by.key) == "gaa", average = low || std::string(by.key) == "save_pct";
  std::vector<const Json*> list;
  for (const Json& x : List(site.players, "players")) list.push_back(&x);
  if (p.by) {
    const char* most = p.group ? "wins" : "points";
    std::stable_sort(list.begin(), list.end(), [&](const Json* a, const Json* b) {
      const bool few_a = average && Number(*a, "games") < least, few_b = average && Number(*b, "games") < least;
      if (few_a != few_b) return few_b;
      const double x = Number(*a, by.key), y = Number(*b, by.key);
      if (x != y) return low ? x < y : x > y;
      return Number(*a, most) > Number(*b, most);
    });
  }
  if (list.empty()) return rinkside::Note(p.period == 0 ? "No EASHL games this week." : p.period == 1 ? "No EASHL games this month." : "No EASHL games yet.");
  const std::string q = hut_site::Fold(p.find);
  if (!ImGui::BeginTable("##players", kColumns + 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) return;
  ImGui::TableSetupColumn("#");
  ImGui::TableSetupColumn("Player", ImGuiTableColumnFlags_WidthStretch);
  for (int i = 0; i < kColumns; ++i) ImGui::TableSetupColumn(columns[i].head);
  ImGui::TableHeadersRow();
  int drawn = 0, found = 0;
  for (size_t i = 0; i < list.size(); ++i) {
    const std::string name = Text(*list[i], "name"), club = Text(*list[i], "club");
    if (!q.empty() && hut_site::Fold(name + " " + club).find(q) == std::string::npos) continue;
    if (++found > p.shown) continue;
    ++drawn;
    ImGui::TableNextRow();
    if (name == p.player) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, rinkside::U32(rinkside::P().ground3));
    ImGui::TableNextColumn();
    ImGui::Text("%d", int(i) + 1);
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(name.c_str());
    if (!club.empty()) {
      ImGui::SameLine();
      ImGui::TextColored(rinkside::P().ink3, "%s", club.c_str());
    }
    for (int k = 0; k < kColumns; ++k) {
      ImGui::TableNextColumn();
      ImGui::TextColored(k == p.by ? rinkside::P().ink : rinkside::P().ink2, "%s", Shown(*list[i], columns[k].key).c_str());
    }
  }
  ImGui::EndTable();
  if (!found) return rinkside::Note("No player matches.");
  if (found > drawn && rinkside::Button("Show more", rinkside::Kind::Line)) p.shown += kPage;
  if (!p.by && !p.group) rinkside::Note("Ranked by points per game. The more games you play, the more your average counts.");
  if (average) rinkside::Note(("Goalies with fewer than " + hut::Many(least, "game") + " are listed under the others.").c_str());
}

void ClubRows(rex::ui::ImGuiDrawer* drawer, const Json& found) {
  const Json& clubs = List(found, "clubs");
  if (clubs.empty()) return rinkside::Note("No club has that in its name.");
  const int total = Int(found, "total");
  rinkside::Note((hut::Many(total, "club") + " found." + (total > int(clubs.size()) ? " Type more of the name to find the rest." : "")).c_str());
  const float room = ImGui::GetContentRegionAvail().x, h = Px(58), text = Px(16);
  ImDrawList* d = ImGui::GetWindowDrawList();
  for (const Json& c : clubs) {
    const ImVec2 at = ImGui::GetCursorScreenPos(), end(at.x + room, at.y + h);
    bool lit = false;
    ImGui::PushID(Int(c, "id"));
    if (hut::Hit("##club", at, end, &lit)) Go(kClubs, Int(c, "id"));
    ImGui::PopID();
    d->AddRectFilled(at, end, rinkside::U32(lit ? rinkside::P().ground3 : rinkside::P().ground2), Px(12));
    ImGui::SetCursorScreenPos(ImVec2(at.x + Px(10), at.y + Px(9)));
    Logo(drawer, Int(c, "team", -1), Text(c, "abbr"), Px(40));
    hut::DrawFitted(d, rinkside::GetFonts().semibold, text, ImVec2(at.x + Px(62), at.y + Px(11)), room - Px(76), 0, rinkside::U32(rinkside::P().ink), Text(c, "name"));
    hut::DrawFitted(d, rinkside::GetFonts().regular, text * 0.88f, ImVec2(at.x + Px(62), at.y + Px(31)), room - Px(76), 0, rinkside::U32(rinkside::P().ink3), About(c));
    ImGui::SetCursorScreenPos(at);
    ImGui::Dummy(ImVec2(room, h - Px(2)));
  }
}

void Clubs(rex::ui::ImGuiDrawer* drawer, const Site& site) {
  Page& p = g_page;
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (ImGui::InputTextWithHint("##club", "Find a club to join", p.club_name, sizeof(p.club_name))) p.typed = ImGui::GetTime();
  if (ImGui::GetTime() - p.typed > 0.35) {
    std::string name = p.club_name;
    while (!name.empty() && name.back() == ' ') name.pop_back();
    p.looked = name;
  }
  if (p.club_name[0]) return site.found.is_null() || p.looked.empty() ? rinkside::Note("Searching...") : ClubRows(drawer, site.found);
  if (site.standings.is_null()) return rinkside::Note("Loading...");
  rinkside::Section("Standings");
  const Json& clubs = List(site.standings, "clubs");
  if (clubs.empty()) return rinkside::Note("No club games yet. Make a club and play one.");
  if (ImGui::BeginTable("##clubs", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
    ImGui::TableSetupColumn("#");
    ImGui::TableSetupColumn("Club", ImGuiTableColumnFlags_WidthStretch);
    for (const char* h : {"PTS", "GP", "Record", "Goals"}) ImGui::TableSetupColumn(h);
    ImGui::TableHeadersRow();
    int place = 0;
    for (const Json& c : clubs) {
      const std::string name = Text(c, "name");
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::Text("%d", ++place);
      ImGui::TableNextColumn();
      ImGui::PushID(place);
      if (ImGui::Selectable(name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) std::snprintf(p.club_name, sizeof(p.club_name), "%s", name.c_str()), p.typed = 0;
      ImGui::PopID();
      ImGui::TableNextColumn();
      ImGui::Text("%d", Int(c, "points"));
      ImGui::TableNextColumn();
      ImGui::Text("%d", Int(c, "games"));
      ImGui::TableNextColumn();
      ImGui::Text("%d-%d-%d", Int(c, "wins"), Int(c, "losses"), Int(c, "otl"));
      ImGui::TableNextColumn();
      ImGui::Text("%d-%d", Int(c, "goals_for"), Int(c, "goals_against"));
    }
    ImGui::EndTable();
  }
  const Json& games = List(site.standings, "games");
  if (games.empty()) return;
  rinkside::Section("Recent club games");
  for (const Json& g : games) {
    ImGui::Text("%s %d, %s %d", Text(g, "home").c_str(), Int(g, "home_score"), Text(g, "away").c_str(), Int(g, "away_score"));
    ImGui::SameLine();
    ImGui::TextColored(rinkside::P().ink3, "%s%s", Int(g, "overtime") ? "overtime, " : "", Ago(Number(g, "created")).c_str());
  }
}

void TakeResult() {
  Page& p = g_page;
  eashl_site::Result r;
  if (!p.ticket || !eashl_site::Take(p.ticket, &r)) return;
  p.ticket = 0;
  const auto then = std::move(p.then);
  p.then = {};
  Say(r.error, false);
  if (r.ok && then) then();
}
}  // namespace

void Tell(const char* what, Json body, std::function<void()> then) {
  Page& p = g_page;
  if (p.ticket) return;
  p.ticket = eashl_site::Do(what, std::move(body));
  p.then = std::move(then);
  p.sure.clear();
  Say(p.ticket ? "" : "One moment: something else is still under way.", false);
}
bool Busy() { return g_page.ticket != 0; }
void Say(const std::string& text, bool good) { g_page.said = text, g_page.good = good, g_page.said_at = ImGui::GetTime(); }
bool Silent() {
  if (g_page.good && ImGui::GetTime() - g_page.said_at > 6) g_page.said.clear();  // good news needs no answer
  return !g_page.ticket && g_page.said.empty();
}
void Said() {
  if (g_page.ticket) return rinkside::Note("One moment...");
  if (Silent()) return;
  ImGui::PushStyleColor(ImGuiCol_Text, g_page.good ? rinkside::P().good : rinkside::P().bad);
  ImGui::TextWrapped("%s", g_page.said.c_str());
  ImGui::PopStyleColor();
}
bool Sure(const char* label, const char* again, const char* about) {
  Page& p = g_page;
  const bool asked = p.sure == label;
  if (rinkside::Button((std::string(asked ? again : label) + "##" + label).c_str(), asked ? rinkside::Kind::Danger : rinkside::Kind::Line, ImVec2(0, 0), !Busy())) {
    if (asked) return p.sure.clear(), true;
    p.sure = label;
  }
  if (asked) {
    ImGui::SameLine();
    if (rinkside::Button((std::string("Cancel##") + label).c_str(), rinkside::Kind::Ghost)) p.sure.clear();
    rinkside::Note(about);
  }
  return false;
}
void Forget() { g_page.sure.clear(); }
void Go(Tab tab, int club) {
  g_page.tab = tab, g_page.club = club;
  Forget();
  Say("", false);
}

std::string Ago(double at) {
  const double s = std::max(0.0, double(std::time(nullptr)) - at);
  return s < 90 ? "just now" : s < 5400 ? hut::Many(int(std::lround(s / 60)), "minute") + " ago" : s < 129600 ? hut::Many(int(std::lround(s / 3600)), "hour") + " ago" : hut::Many(int(std::lround(s / 86400)), "day") + " ago";
}
void Logo(rex::ui::ImGuiDrawer* drawer, int team, const std::string& letters, float size) {
  const ImVec2 at = ImGui::GetCursorScreenPos();
  hut::DrawMark(ImGui::GetWindowDrawList(), drawer, team >= 0 ? "/hut-picture/teams/" + std::to_string(team) + ".png" : "", letters, 0xD6D6D0, at, ImVec2(at.x + size, at.y + size));
  ImGui::Dummy(ImVec2(size, size));
}
std::string About(const Json& c) {
  const std::string door = Text(c, "door"), about = Text(c, "about");
  return (about.empty() ? "" : about + ", ") + std::to_string(Int(c, "members")) + " of " + std::to_string(Int(c, "most")) + " members, " +
         (door == "open" ? "anyone can join" : door == "ask" ? "ask to join" : "invitation only") + (Int(c, "password") ? ", with a password" : "");
}

}  // namespace eashl

void NhlEnhancementsDialog::DrawEashlTab() {
  using namespace eashl;
  auto& p = g_page;  // Page is the dialog's own in here
  if (!nhl::account::Available()) {
    ImGui::TextWrapped("Sign in to the RinkSide launcher and start the game from it to see your pro and your club here.");
    return;
  }
  if (const std::string player = nhl::account::Username(); player != p.player) p = {}, p.player = player, ForgetPro();
  static const char* const kNames[] = {"Leaderboard", "My Pro", "My Club", "Tracker", "Clubs"};
  int tab = p.tab;
  if (rinkside::Segmented("##eashl", &tab, kNames, kTabs)) Go(Tab(tab));
  ImGui::Dummy(ImVec2(0, rinkside::Px(4)));
  static const char* const kPeriods[] = {"week", "month", "all"};
  using eashl_site::View;
  if (p.tab == kPlayers) eashl_site::Look(View::kPlayers, std::string("period=") + kPeriods[p.period] + "&board=" + (p.group ? "ClubGoalieSavesLB" : "ClubPlayerPointsLB"));
  else if (p.tab == kPro) eashl_site::Look(View::kPro);
  else if (p.tab == kClub) eashl_site::Look(View::kClub);
  else if (p.tab == kTracker) eashl_site::Look(View::kTracker);
  else if (p.club) eashl_site::Look(View::kOneClub, std::to_string(p.club));
  else eashl_site::Look(View::kClubs, p.looked);
  TakeResult();
  const auto site = eashl_site::Get();
  if (!site->trouble.empty()) ImGui::TextColored(rinkside::P().bad, "%s", site->trouble.c_str());
  ImGui::PushID(p.club ? 100 : p.tab);
  switch (p.tab) {
    case kPlayers: Players(*site); break;
    case kPro: DrawPro(imgui_drawer(), *site); break;
    case kClub: DrawOwnClub(imgui_drawer(), *site); break;
    case kTracker: DrawTracker(*site); break;
    default: p.club ? DrawOneClub(imgui_drawer(), *site) : Clubs(imgui_drawer(), *site); break;
  }
  ImGui::PopID();
}

}  // namespace nhl::ui
