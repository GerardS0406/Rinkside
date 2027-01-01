// The player's club in the F1 menu (its members, requests and settings, or the ways into one), any other club, and the Performance Tracker,
// as on the website (online/matchserver/web/eashl-club.js).
#include <algorithm>
#include <cstdio>
#include <vector>

#include "online/client/eashl/eashl_rules.h"
#include "online/client/profile/account.h"
#include "shared/renderer/core/nhl_overlay_eashl.h"
#include "shared/renderer/core/rinkside_style.h"

namespace nhl::ui::eashl {
namespace {
using rinkside::Kind;
using rinkside::Px;

constexpr const char* kRegions[] = {"Canada West", "Canada Prairies", "Canada Central", "Canada East", "USA West", "USA Southwest", "USA Midwest", "USA Southeast",
                                    "USA Northeast", "Europe West", "Europe East", "Europe South", "Europe North", "Europe Central", "Australia"};
// By the clubs' own numbers.
constexpr const char* kTeams[] = {"Anaheim Ducks", "Winnipeg Jets", "Boston Bruins", "Buffalo Sabres", "Calgary Flames", "Carolina Hurricanes", "Chicago Blackhawks",
                                  "Colorado Avalanche", "Columbus Blue Jackets", "Dallas Stars", "Detroit Red Wings", "Edmonton Oilers", "Florida Panthers", "Los Angeles Kings",
                                  "Minnesota Wild", "Montreal Canadiens", "Nashville Predators", "New Jersey Devils", "New York Islanders", "New York Rangers", "Ottawa Senators",
                                  "Philadelphia Flyers", "Utah Mammoth", "Pittsburgh Penguins", "St. Louis Blues", "San Jose Sharks", "Tampa Bay Lightning", "Toronto Maple Leafs",
                                  "Vancouver Canucks", "Washington Capitals", "Seattle Kraken", "Vegas Golden Knights"};
constexpr const char* kDoors[] = {"open", "ask", "invite"};
constexpr const char* kDoorNames[] = {"Anyone", "Players ask", "Invitation only"};

struct Page {
  enum What { kNothing, kForm, kInvite, kMember } open = kNothing;
  bool making = false;
  char name[32] = {}, abbr[8] = {}, about[72] = {}, player[32] = {}, password[40] = {};
  int region = -1, team = 0, door = 1, spot = 0;
  std::string member;
};
Page g_page;

void Close() { g_page.open = Page::kNothing, Forget(); }
void Act(Json body, std::function<void()> then = Close) { Tell("act", std::move(body), std::move(then)); }

std::string Rate(double part, double all) {
  if (all <= 0) return "-";
  char s[16];
  std::snprintf(s, sizeof(s), "%.1f%%", 100 * part / all);
  return s;
}
const char* RoleName(const std::string& role) { return role == "owner" ? "Owner" : role == "gm" ? "Manager" : "Member"; }
double Date(const Json& j, const char* key) { return At(j, key).is_number() ? At(j, key).get<double>() : 0; }

void Head(rex::ui::ImGuiDrawer* drawer, const Json& c) {
  Logo(drawer, Int(c, "team", -1), Text(c, "abbr"), Px(56));
  ImGui::SameLine();
  ImGui::BeginGroup();
  ImGui::PushFont(rinkside::GetFonts().bold, Px(24));
  ImGui::TextUnformatted(Text(c, "name").c_str());
  ImGui::PopFont();
  const int region = Int(c, "region");
  rinkside::Note(((region > 0 && region <= int(std::size(kRegions)) ? std::string(kRegions[region - 1]) + ", " : "") + About(c)).c_str());
  ImGui::EndGroup();
  const Json &record = List(c, "record"), &last = At(c, "last_game");
  std::string line = "This season: ";
  for (size_t i = 0; i < record.size(); ++i) line += (i ? "-" : "") + record[i].dump();
  if (last.is_object()) {
    const std::string result = Text(last, "result"), against = Text(last, "against");
    line += std::string(". Last game: ") + (result.rfind('W', 0) == 0 ? "won" : result.empty() ? "played" : "lost") + (against.empty() ? "" : " against " + against) + ", " + Ago(Date(last, "at"));
  }
  ImGui::TextWrapped("%s", line.c_str());
}

void Roster(const Json& c, const std::string& role) {
  rinkside::Section("Members");
  std::vector<const Json*> list;
  for (const Json& m : List(c, "roster")) list.push_back(&m);
  const auto rank = [](const Json* m) { const std::string r = Text(*m, "role"); return r == "owner" ? 0 : r == "gm" ? 1 : 2; };
  std::stable_sort(list.begin(), list.end(), [&](const Json* a, const Json* b) { return rank(a) != rank(b) ? rank(a) < rank(b) : Date(*a, "since") < Date(*b, "since"); });
  const bool boss = role == "owner" || role == "gm";
  if (!ImGui::BeginTable("##roster", boss ? 9 : 8, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) return;
  ImGui::TableSetupColumn("Member", ImGuiTableColumnFlags_WidthStretch);
  for (const char* h : {"Role", "GP", "G", "A", "Grade", "In net", "SV%"}) ImGui::TableSetupColumn(h);
  if (boss) ImGui::TableSetupColumn("");
  ImGui::TableHeadersRow();
  for (const Json* m : list) {
    const std::string name = Text(*m, "name"), its = Text(*m, "role");
    const Json &s = At(*m, "skater"), &g = At(*m, "goalie");
    const bool netted = Int(g, "gp") > 0;
    const auto cell = [](const std::string& text) { ImGui::TableNextColumn(), ImGui::AlignTextToFramePadding(), ImGui::TextUnformatted(text.c_str()); };
    ImGui::TableNextRow();
    cell(name);
    if (Int(*m, "online")) {
      ImGui::SameLine();
      ImGui::TextColored(rinkside::P().good, "online");
    }
    cell(RoleName(its));
    cell(std::to_string(Int(s, "gp")));
    cell(std::to_string(Int(s, "g")));
    cell(std::to_string(Int(s, "a")));
    cell(Int(s, "gp") && At(s, "rating").is_number() ? nhl::eashl_rules::Letter(Int(s, "rating")) : "-");
    cell(netted ? std::to_string(Int(g, "w")) + "-" + std::to_string(Int(g, "l")) + "-" + std::to_string(Int(g, "otl")) : "-");
    cell(netted ? Rate(Int(g, "saves"), Int(g, "shots")) : "-");
    if (!boss) continue;
    ImGui::TableNextColumn();
    ImGui::PushID(name.c_str());
    if (name != nhl::account::Username() && its != "owner" && (role == "owner" || its == "member") && rinkside::Button("Manage", Kind::Line, ImVec2(0, ImGui::GetFrameHeight())))
      g_page.open = Page::kMember, g_page.member = name, Forget();
    ImGui::PopID();
  }
  ImGui::EndTable();
}

// People and clubs waiting for an answer: `who` names each, `yes` and `no` answer it.
void Waiting(const char* title, const Json& list, const char* who, const char* yes, const char* yes_does, const char* no, const char* no_does) {
  if (list.empty()) return;
  rinkside::Section(title);
  for (const Json& m : list) {
    ImGui::PushID(Int(m, "id"));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(Text(m, who).c_str());
    ImGui::SameLine();
    ImGui::TextColored(rinkside::P().ink3, "%s", Ago(Date(m, "at")).c_str());
    ImGui::SameLine(Px(420));
    if (yes) {
      if (rinkside::Button(yes, Kind::Solid, ImVec2(0, 0), !Busy())) Act({{"do", yes_does}, {"message", Int(m, "id")}});
      ImGui::SameLine();
    }
    if (rinkside::Button(no, Kind::Line, ImVec2(0, 0), !Busy())) Act({{"do", no_does}, {"message", Int(m, "id")}});
    ImGui::PopID();
  }
}

void Open(const Json* c) {
  Page& p = g_page;
  Close();
  p.open = Page::kForm, p.making = !c;
  std::snprintf(p.name, sizeof(p.name), "%s", "");
  std::snprintf(p.abbr, sizeof(p.abbr), "%s", c ? Text(*c, "abbr").c_str() : "");
  std::snprintf(p.about, sizeof(p.about), "%s", c ? Text(*c, "about").c_str() : "");
  p.region = c ? Int(*c, "region") - 1 : -1, p.team = c ? Int(*c, "team") : 0, p.door = 1;
  for (int i = 0; c && i < 3; ++i)
    if (Text(*c, "door") == kDoors[i]) p.door = i;
}

void Field(const char* label) {
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(label);
  ImGui::SameLine(Px(170));
  ImGui::SetNextItemWidth(Px(330));
}

void Form(rex::ui::ImGuiDrawer* drawer) {
  Page& p = g_page;
  if (rinkside::Button("Back", Kind::Line)) return Close();
  rinkside::Section(p.making ? "Create a club" : "Club settings");
  if (p.making) {
    Field("Name");
    ImGui::InputTextWithHint("##name", "5 to 25 characters", p.name, 26);
    rinkside::Note("It can't be changed later.");
  }
  Field("Abbreviation");
  ImGui::InputTextWithHint("##abbr", "ABC", p.abbr, 4, ImGuiInputTextFlags_CharsUppercase);
  Field("Region");
  rinkside::Combo("##region", &p.region, kRegions, int(std::size(kRegions)));
  Field("Uniform");
  const bool ours = p.team >= 0 && p.team < int(std::size(kTeams));  // else one only the game has: it stays until another is picked
  const bool open = ImGui::BeginCombo("##team", ours ? kTeams[p.team] : "The one from the game", ImGuiComboFlags_NoArrowButton);
  rinkside::ComboChevron(open);
  if (open) {
    std::vector<int> order;
    for (int i = 0; i < int(std::size(kTeams)); ++i) order.push_back(i);
    std::sort(order.begin(), order.end(), [](int a, int b) { return std::string(kTeams[a]) < kTeams[b]; });
    for (const int i : order)
      if (ImGui::Selectable(kTeams[i], i == p.team)) p.team = i;
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  Logo(drawer, p.team, "", ImGui::GetFrameHeight());
  Field("About");
  ImGui::InputText("##about", p.about, 65);
  Field("Who can join");
  rinkside::Segmented("##door", &p.door, kDoorNames, 3);
  const size_t length = std::char_traits<char>::length(p.name);
  if (rinkside::Button(p.making ? "Create the club" : "Save", Kind::Solid, ImVec2(0, 0), !Busy() && (!p.making || length >= 5) && p.abbr[0] && p.region >= 0)) {
    Json body = {{"do", p.making ? "create" : "settings"}, {"abbr", p.abbr}, {"about", p.about}, {"region", p.region + 1}, {"team", p.team}, {"door", kDoors[p.door]}};
    if (p.making) body["name"] = p.name;
    Act(std::move(body));
  }
}

void Member(const Json& mine) {
  Page& p = g_page;
  if (rinkside::Button("Back", Kind::Line)) return Close();
  const Json* m = nullptr;
  for (const Json& x : List(At(mine, "club"), "roster"))
    if (Text(x, "name") == p.member) m = &x;
  if (!m) return rinkside::Note("They aren't in the club any more.");
  rinkside::Section(p.member.c_str());
  const bool owner = Text(mine, "role") == "owner", plain = Text(*m, "role") == "member";
  rinkside::Note(RoleName(Text(*m, "role")));
  const auto tell = [&](const char* what) { Act({{"do", what}, {"player", p.member}}); };
  if (plain && rinkside::Button("Make a manager", Kind::Line, ImVec2(0, 0), !Busy())) tell("promote");
  if (!plain && owner && rinkside::Button("Make a member again", Kind::Line, ImVec2(0, 0), !Busy())) tell("demote");
  if (owner && Sure("Hand the club over", "Yes, make them the owner", "You become a manager. Only the new owner can give the club back.")) tell("transfer");
  if (Sure("Remove from the club", "Yes, remove them", "They can join again only the way anyone can.")) tell("remove");
}

void Invite() {
  Page& p = g_page;
  if (rinkside::Button("Back", Kind::Line)) return Close();
  rinkside::Section("Invite a player");
  ImGui::SetNextItemWidth(Px(300));
  ImGui::InputTextWithHint("##player", "Their RinkSide name", p.player, sizeof(p.player));
  ImGui::SameLine();
  if (rinkside::Button("Invite", Kind::Solid, ImVec2(0, ImGui::GetFrameHeight()), p.player[0] && !Busy())) Act({{"do", "invite"}, {"player", p.player}}, [] { g_page.player[0] = 0, Close(); });
}

// --- Performance Tracker ---

struct Line {
  const char* name;
  std::string value;
};
void Lines(const char* title, const std::vector<Line>& lines) {
  rinkside::Section(title);
  if (!ImGui::BeginTable(title, 4, ImGuiTableFlags_SizingStretchProp)) return;
  for (const Line& l : lines) {
    ImGui::TableNextColumn();
    ImGui::TextColored(rinkside::P().ink3, "%s", l.name);
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(l.value.c_str());
  }
  ImGui::EndTable();
}
}  // namespace

void DrawOwnClub(rex::ui::ImGuiDrawer* drawer, const Site& site) {
  Page& p = g_page;
  const Json& mine = site.mine;
  if (mine.is_null()) return rinkside::Note("Loading...");
  const Json& c = At(mine, "club");
  const std::string role = Text(mine, "role");
  const bool in = c.is_object(), boss = role == "owner" || role == "gm";
  if (p.open == Page::kForm && (p.making ? !in : boss)) return Form(drawer), Said();
  if (p.open == Page::kInvite && boss) return Invite(), Said();
  if (p.open == Page::kMember && boss) return Member(mine), Said();
  p.open = Page::kNothing;
  if (!in) {
    rinkside::Note("You're not in a club.");
    Said();
    Waiting("You're invited", List(mine, "invitations"), "club_name", "Join", "accept", "Decline", "decline");
    Waiting("You asked to join", List(mine, "asked"), "club_name", nullptr, nullptr, "Take it back", "withdraw");
    rinkside::Section("Make a club");
    rinkside::Note("Name it, pick its uniform and region, and invite who you like. It's in the game the moment you make it.");
    if (rinkside::Button("Create a club")) Open(nullptr);
    rinkside::Section("Join a club");
    rinkside::Note("Look for one by name. Some take anyone, some want to be asked first.");
    if (rinkside::Button("Find a club", Kind::Line)) Go(kClubs);
    return;
  }
  Head(drawer, c);
  if (boss) {
    if (rinkside::Button("Invite a player")) Close(), p.open = Page::kInvite;
    ImGui::SameLine();
    if (rinkside::Button("Club settings", Kind::Line)) return Open(&c);
    ImGui::SameLine();
  }
  const bool alone = Int(c, "members") == 1;
  if (Sure("Leave club", alone ? "Yes, leave and delete it" : "Yes, leave",
           alone ? "You're its only member: the club and its record are gone for good." : role == "owner" ? "The club goes to a manager, or to who has been in it the longest." : "You can join another club right away."))
    Act({{"do", "leave"}});
  if (role == "owner" && !alone && Sure("Disband the club", "Yes, disband it", "Every member is out, and the club and its record are gone for good.")) Act({{"do", "disband"}});
  Said();
  if (boss) Waiting("Asking to join", List(mine, "requests"), "from", "Let in", "let_in", "Turn away", "turn_away");
  Roster(c, role);
  if (boss) Waiting("Invited", List(mine, "invited"), "to", nullptr, nullptr, "Take it back", "uninvite");
}

void DrawOneClub(rex::ui::ImGuiDrawer* drawer, const Site& site) {
  Page& p = g_page;
  if (rinkside::Button("Back to the clubs", Kind::Line)) return Go(kClubs);
  const Json &c = site.club, &mine = site.mine;
  if (c.is_null() || mine.is_null()) return rinkside::Note("Loading...");
  if (c.empty()) return rinkside::Note("That club is gone.");
  Head(drawer, c);
  const int id = Int(c, "id");
  const auto about = [&](const char* list) {
    for (const Json& m : List(mine, list))
      if (Int(m, "club") == id) return Int(m, "id");
    return 0;
  };
  const std::string door = Text(c, "door");
  const int asked = about("asked"), invited = about("invitations");
  const auto home = [] { Go(kClub); };
  if (At(mine, "club").is_object()) {
    if (Int(At(mine, "club"), "id") == id && rinkside::Button("This is your club")) Go(kClub);
  } else if (invited) {
    if (rinkside::Button("Accept the invitation", Kind::Solid, ImVec2(0, 0), !Busy())) Act({{"do", "accept"}, {"message", invited}}, home);
  } else if (asked) {
    if (rinkside::Button("Take back your request", Kind::Line, ImVec2(0, 0), !Busy())) Act({{"do", "withdraw"}, {"message", asked}});
  } else if (Int(c, "members") >= Int(c, "most")) {
    rinkside::Note("This club is full.");
  } else if (door == "invite") {
    rinkside::Note("Only by invitation.");
  } else {
    const bool open = door == "open", locked = Int(c, "password") != 0;
    if (locked) {
      ImGui::SetNextItemWidth(Px(240));
      ImGui::InputTextWithHint("##password", "The club's password", p.password, sizeof(p.password));
      ImGui::SameLine();
    }
    if (rinkside::Button(open ? "Join this club" : "Ask to join", Kind::Solid, ImVec2(0, 0), !Busy() && (!locked || p.password[0]))) {
      Json body = {{"do", open ? "join" : "ask"}, {"club", id}};
      if (locked) body["password"] = p.password;
      Act(std::move(body), open ? std::function<void()>(home) : std::function<void()>(Close));
    }
  }
  Said();
  Roster(c, "");
}

void DrawTracker(const Site& site) {
  Page& p = g_page;
  if (site.tracker.is_null()) return rinkside::Note("Loading...");
  static const char* const kSpots[] = {"Skater", "C", "LW", "RW", "D", "Goalie"};
  static const char* const kKeys[] = {"9", "4", "3", "5", "1", "0"};
  rinkside::Segmented("##spot", &p.spot, kSpots, 6);
  const Json &s = At(At(site.tracker, "positions"), kKeys[p.spot]), &grades = At(site.tracker, "grades");
  const bool net = p.spot == 5;
  const int games = Int(s, net ? "GoalieGamesPlayed" : "SkaterGamesPlayed");
  if (!games) return rinkside::Note("No EASHL games at this position yet.");
  const auto num = [&](const char* key) { return hut::Num(Int(s, key)); };
  const auto of = [&](const char* part, const char* all) { return num(part) + " of " + num(all); };
  const auto per = [&](int n) {
    char text[40];
    std::snprintf(text, sizeof(text), "%s (%.2f a game)", hut::Num(n).c_str(), double(n) / games);
    return std::string(text);
  };
  std::vector<Line> letters;
  for (const auto& [name, key] : {std::pair{"Overall", "Overall"}, {"Position", "Position"}, {"Team play", "TeamPlay"}, {"Stats", "Stats"}}) {
    const Json& g = At(grades, ("Rating_" + std::string(kSpots[p.spot]) + "_" + key).c_str());
    letters.push_back({name, g.is_number() ? nhl::eashl_rules::Letter(int(g.get<double>())) : "-"});
  }
  Lines("Grades of the last 10 games", letters);
  if (net) {
    const double minutes = Int(s, "GoalieMinutes");
    char average[16] = "-";
    if (minutes > 0) std::snprintf(average, sizeof(average), "%.2f", 60.0 * (Int(s, "ShotsAgainst") - Int(s, "Saves")) / minutes);
    Lines("Results", {{"Games", num("GoalieGamesPlayed")}, {"Wins", num("GoalieWins")}, {"Losses", num("GoalieLosses")}, {"Overtime losses", num("OvertimeLosses")}, {"Shutouts", num("Shutouts")}, {"Shutout periods", num("ShutoutPeriods")}});
    Lines("Saves", {{"Shots against", num("ShotsAgainst")}, {"Saves", num("Saves") + " (" + Rate(Int(s, "Saves"), Int(s, "ShotsAgainst")) + ")"}, {"Goals against average", average}, {"Desperation saves", num("DesperationSaves")}});
    return Lines("One on one", {{"Breakaway saves", of("BreakawaySaves", "BreakawayShots")}, {"Penalty shot saves", of("PenaltyShotSaves", "PenaltyShots")}});
  }
  const int goals = Int(s, "Goals"), assists = Int(s, "Assists"), plus = Int(s, "PlusMinus");
  Lines("Scoring", {{"Goals", per(goals)}, {"Assists", per(assists)}, {"Points", per(goals + assists)}, {"Shots", num("Shots") + " (" + Rate(goals, Int(s, "Shots")) + " in)"}, {"Good shots", num("GoodShots")},
                    {"Power play goals", num("PowerplayGoals")}, {"Shorthanded goals", num("ShorthandedGoals")}, {"Game winners", num("GameWinningGoals")}, {"Goals off a screen", num("GoalsScreeningGoalie")}});
  Lines("Results", {{"Games", num("SkaterGamesPlayed")}, {"Wins", num("SkaterWins") + " (" + Rate(Int(s, "SkaterWins"), games) + ")"}, {"Losses", num("SkaterLosses")}, {"Plus/minus", (plus > 0 ? "+" : "") + hut::Num(plus)}});
  Lines("With the puck", {{"Dekes", of("SuccessfulDekes", "DekeAttempts")}, {"Faceoffs won", num("FaceoffWins") + " (" + Rate(Int(s, "FaceoffWins"), Int(s, "Faceoffs")) + ")"}, {"Turnovers", num("Turnovers")}, {"Offsides", num("Offsides")}});
  Lines("Without it", {{"Hits", per(Int(s, "Hits"))}, {"Takeaways", num("Takeaways")}, {"Blocked shots", num("BlockedShots")}, {"Penalty minutes", num("PenaltyMinutes")}, {"Fights won", of("FightsWon", "Fights")}});
}

}  // namespace nhl::ui::eashl
