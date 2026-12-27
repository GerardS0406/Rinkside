// Offline Play Now only. Apt owns the picker. Match readers see only a
// confirmed lineup and never write into the user's saved roster.
#include "offline/threes/lineup.h"
#include "shared/input/ps_buttons.h"
#include <utility>
#include <algorithm>
#include <array>
#include <mutex>
#include <sstream>
#include <optional>
#include <vector>

namespace nhl::threes {
namespace {
struct Player {
  int id, asset, rating, number, position;
  std::string name, photo;
};
struct Team {
  std::string logo, colour, abbreviation;
  std::vector<Player> roster;
  std::array<int, 6> picks{}; // C, W, D, G, reserve, reserve
};
std::array<Team, 2> teams;
std::array<std::array<int, 6>, 2> confirmed{};
std::mutex lineupMutex;
std::atomic<bool> active{false};
thread_local std::optional<std::string> reply;
int cursor = 0, selected = -1;
std::array<bool, 12> dirty{};
bool intermission = false;
bool onAdvance = false;

const Player* Find(const Team& t, int id) {
  for (const auto& p : t.roster)
    if (p.id == id) return &p;
  return nullptr;
}

// The dressed lineup is the pool that actually travels into the simulation.
// A skater can play any of the three roles, but a goalie can only fill G.
constexpr std::array roles{"CENTER", "WINGER", "DEFENSE", "GOALIE", "BENCH 1", "BENCH 2"};
constexpr std::array positions{"C", "LW", "RW", "D", "G"};
std::vector<Player> candidates;
int row = -1;

int Occupied(int id) {
  const auto& p = teams[cursor / 6].picks;
  const auto it = std::find(p.begin(), p.end(), id);
  return it == p.end() ? -1 : int(it - p.begin());
}

void OpenRoster() {
  candidates.clear();
  for (const auto& p : teams[cursor / 6].roster)
    if ((p.position == 4) == (cursor % 6 == 3)) candidates.push_back(p);
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const Player& a, const Player& b) { return a.rating > b.rating; });
  row = -1;
  for (int i = 0; i < int(candidates.size()); ++i)
    if (Occupied(candidates[i].id) < 0) {
      row = i;
      break;
    }
}

void RosterInput(std::string_view event) {
  if (event == "cancel") {
    row = -1;
    return;
  }
  if (event == "choose") {
    const int id = candidates[row].id;
    if (Occupied(id) < 0) {
      teams[cursor / 6].picks[cursor % 6] = id;
      dirty[cursor] = true;
      row = -1;
    }
    return;
  }
  const int n = int(candidates.size());
  if (event == "left" || event == "right") {
    if (n <= 9) return;
    const int other = row < 9 ? 9 : 0;
    for (int i = 0; i < 9; ++i) {
      const int dest = other + (row + i) % 9;
      if (dest < n && Occupied(candidates[dest].id) < 0) {
        row = dest;
        return;
      }
    }
  } else if (event == "up" || event == "down") {
    const int dir = event == "up" ? -1 : 1;
    for (int i = 1; i < n; ++i) {
      const int dest = (row + dir * i + n) % n;
      if (Occupied(candidates[dest].id) < 0) {
        row = dest;
        return;
      }
    }
  }
}

std::string RosterText(int index, char key) {
  if (key == 'B') return cursor % 6 == 3 ? "artAssets/rsgoalies.swf" : "artAssets/rstable.swf";
  if (key == 'G') return cursor % 6 == 3 ? "yes" : "no";
  if (key == 'H') return teams[cursor / 6].abbreviation + "    /    SELECT " + roles[cursor % 6];
  if (key == 'X') return row < 9 ? "65" : "654";
  if (key == 'Y') return std::to_string(141 + (row % 9) * 45);
  if (index >= int(candidates.size())) return "";
  const auto& p = candidates[index];
  const int held = Occupied(p.id);
  if (key == 'C') return held < 0 ? "0xffffff" : "0x8197ae";
  if (key == 'N') return p.name;
  if (key == 'U') return "#" + std::to_string(p.number);
  if (key == 'P') return positions[p.position];
  if (key == 'O') return std::to_string(p.rating);
  if (key == 'S') return held < 0 ? "" : roles[held];
  return "";
}

std::string Card(int idx, char key) {
  const auto& t = teams[idx / 6];
  if (key == 'd') return std::exchange(dirty[idx], false) ? "yes" : "no";
  if (key == 'c') return t.colour;
  if (key == 't') return t.logo;
  if (key == 'a') return t.logo.empty() ? t.abbreviation : "";
  if (key == 'h')
    return !onAdvance && idx == cursor ? "artAssets/rsfocus.swf"
           : idx == selected           ? "artAssets/rsmarked.swf"
                                       : "artAssets/rscard.swf";
  const auto* p = Find(t, t.picks[idx % 6]);
  if (!p) return "-";
  if (key == 'n') return p->name;
  if (key == 'r') return fmt::format("{} OVR", p->rating);
  if (key == 'u') return fmt::format("#{}", p->number);
  if (key == 's') return positions[p->position];
  return p->photo;
}
} // namespace

bool Active() { return active.load() && !nhl::online::InOnlineGame(); }

bool TakeText(std::string& text) {
  if (!reply) return false;
  text = std::move(*reply);
  reply.reset();
  return true;
}

void Menu(std::string_view event) {
  if (!event.starts_with("RS3:")) return;
  event.remove_prefix(4);
  if (event == "advance") {
    reply = onAdvance ? "yes" : "no";
    return;
  }
  if (event == "optionsButton") {
    reply = nhl::ps_buttons::ActiveIcons() == nhl::ps_buttons::Icons::PlayStation ? "yes" : "no";
    return;
  }
  if (event.starts_with("button ") && event.size() == 8) {
    using nhl::ps_buttons::Icons;
    const auto set = nhl::ps_buttons::ActiveIcons();
    char key = event.back();
    if (set == Icons::Switch) {
      const auto index = std::string_view("abxy").find(key);
      if (index != std::string_view::npos) key = "bayx"[index];
    }
    reply = fmt::format("artAssets/rs{}{}.swf", set == Icons::PlayStation ? "ps" : "xb", key);
    return;
  }
  if (event == "active") {
    reply = Active() ? "yes" : "no";
    return;
  }
  if (event == "break" || event == "new") {
    row = -1;
    candidates.clear();
    onAdvance = false;
    selected = -1;
    dirty.fill(true);
  }
  if (event == "break" && Active()) {
    std::lock_guard lock(lineupMutex);
    intermission = true;
    cursor = 0;
    for (int s : {0, 1})
      teams[s].picks = confirmed[s];
    return;
  }
  if (event == "reset") {
    active = false;
    return;
  }
  if (event == "new") {
    active = false;
    cursor = 0;
    intermission = false;
    teams = {};
    return;
  }
  if (event == "list") {
    reply = row >= 0 ? "yes" : "no";
    return;
  }
  if (row >= 0 && (event == "choose" || event == "up" || event == "down" || event == "left" || event == "right" ||
                   event == "swap" || event == "cancel")) {
    RosterInput(event);
    return;
  }
  if (event == "commit") {
    std::lock_guard lock(lineupMutex);
    for (int s : {0, 1}) {
      confirmed[s] = teams[s].picks;
      const auto& p = confirmed[s];
      REXLOG_INFO("[threes] team {} C {} W {} D {} G {} bench {} {}", s, p[0], p[1], p[2], p[3], p[4], p[5]);
    }
    active = true;
    return;
  }
  if (event == "swap" || (intermission && event == "choose")) {
    if (onAdvance || cursor % 6 == 3) return;
    dirty[cursor] = true;
    if (selected >= 0) dirty[selected] = true;
    if (selected < 0 || selected / 6 != cursor / 6)
      selected = cursor;
    else {
      auto& picks = teams[cursor / 6].picks;
      std::swap(picks[cursor % 6], picks[selected % 6]);
      selected = -1;
    }
    return;
  }
  if (event == "choose" && !intermission) {
    dirty[cursor] = true;
    if (selected >= 0) dirty[selected] = true;
    selected = -1;
    OpenRoster();
    return;
  }
  // Columns read bench, C/D, W/G, C/D, W/G, bench.
  constexpr std::array<int, 12> grid{10, 6, 7, 0, 1, 4, 11, 8, 9, 2, 3, 5};
  int cell = int(std::find(grid.begin(), grid.end(), cursor) - grid.begin());
  if (event == "left" || event == "right" || event == "up" || event == "down") {
    if (onAdvance) {
      onAdvance = false;
      if (event == "down") cell %= 6;
    } else if (event == "down" && cell >= 6) {
      onAdvance = true;
      if (selected >= 0) dirty[selected] = true;
      selected = -1;
    } else if (event == "up" || event == "down")
      cell = (cell + 6) % 12;
    else
      cell = cell / 6 * 6 + (cell % 6 + (event == "left" ? 5 : 1)) % 6;
    dirty[cursor] = dirty[grid[cell]] = true;
    cursor = grid[cell];
    return;
  }
  std::istringstream input{std::string(event)};
  std::string op;
  int side;
  if (!(input >> op >> side)) return;
  if (op.size() == 1 && side >= 0 && side < 18 && op[0] >= 'A' && op[0] <= 'Z') {
    reply = RosterText(side, op[0]);
    return;
  }
  if (op.size() == 1 && side >= 0 && side < 12) {
    reply = Card(side, op.front());
    return;
  }
  if (side < 0 || side > 1) return;
  auto& t = teams[side];
  if (op == "team") {
    int logo;
    if (!(input >> logo >> t.colour >> t.abbreviation)) return;
    if (HasCardArt(fmt::format("teamlogos/t{}", logo))) t.logo = fmt::format("artAssets/teamLogos/t{}.swf", logo);
  }
  if (op == "player") {
    Player p{};
    if (!(input >> p.id >> p.asset >> p.rating >> p.number >> p.position) || unsigned(p.position) > 4) return;
    std::getline(input >> std::ws, p.name);
    // The last portrait directory also holds IDs beyond 12000 in newer packs.
    const int lo = std::clamp((p.asset - 1) / 4000 * 4000, 0, 8000);
    const auto file = fmt::format("p{}_{}/p{}", lo ? lo + 1 : 0, lo + 4000, p.asset);
    p.photo = HasCardArt("playerheads/" + file) ? "artAssets/playerHeads/" + file + ".swf"
                                                : "artAssets/playerHeads/silhouettes/p60003.swf";
    t.roster.push_back(std::move(p));
  }
  if (op == "pick")
    for (int& id : t.picks)
      input >> id;
}

// Match rosters use a different order from the front end. Identify by
// player ID in each 624-byte record, including both goalies at 18 and 19.
int Index(uint8_t* base, uint32_t record, int id) {
  for (int i = 0; i < 20; ++i)
    if (REX_LOAD_U16(record + 624 * i + 618) == id) return i;
  return -1;
}

void PrepareTeam(uint8_t* base, unsigned team, uint32_t record) {
  if (!Active() || team > 1 || !record) return;
  std::lock_guard lock(lineupMutex);
  for (const unsigned start : {38036u, 38268u}) {
    const auto& p = confirmed[team];
    for (unsigned s = 0; s < 4; ++s) {
      const int index = Index(base, record, p[s]);
      const int pos = std::array{1, 0, 12, 50}[s];
      if (index < 0 || (index >= 18) != (s == 3)) continue;
      const int old = REX_LOAD_U8(record + start + pos);
      for (int j = 0; j < (s == 3 ? 2 : 18); ++j) {
        const auto addr = record + start + (s == 3 ? 50 : 0) + j;
        if (REX_LOAD_U8(addr) == index) REX_STORE_U8(addr, old);
      }
      REX_STORE_U8(record + start + pos, index);
    }
  }
  REXLOG_INFO("[threes] match roster {} starters {} {} {} {}", team, unsigned(REX_LOAD_U8(record + 38037)),
              unsigned(REX_LOAD_U8(record + 38036)), unsigned(REX_LOAD_U8(record + 38048)),
              unsigned(REX_LOAD_U8(record + 38086)));
}

int Skater(uint8_t* base, int team, int slot) {
  const uint32_t record = REX_LOAD_U32(0x83C1D610);
  if (!record || (slot != 4 && slot != 3 && slot != 1)) return -1;
  std::lock_guard lock(lineupMutex);
  return Index(base, record + team * 38520, confirmed[team][slot == 4 ? 0 : slot == 3 ? 1 : 2]);
}
} // namespace nhl::threes
