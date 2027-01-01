// My Pro in the F1 menu: the player's builds by position, which one is active, and the changes to them (Hockey Shop, Edit Pro, Edit
// Attributes). As on the website (online/matchserver/web/eashl-pro.js), a change is kept here, over what the server has, until it is saved.
#include <algorithm>
#include <cstdio>
#include <map>
#include <vector>

#include "online/client/eashl/eashl_rules.h"
#include "online/client/hut/hut_pictures.h"
#include "shared/renderer/core/nhl_overlay_eashl.h"
#include "shared/renderer/core/rinkside_style.h"

namespace nhl::ui::eashl {
namespace {
namespace rules = nhl::eashl_rules;
using rinkside::Kind;
using rinkside::Px;

struct Draft {
  int rev = 0;
  Json base, now;
};
enum Section { kShop, kEdit, kAttributes };
struct Page {
  int slot = 0, section = kShop, sub = 0;
  int shelf = 0;                 // the Hockey Shop's: 0 boosts, 1 boost packs
  std::map<int, int> chosen;     // position -> the build looked at
  std::map<int, Draft> drafts;   // a build's id, or kShared
  int place = -1;                // the boost place being filled
  std::string choose;            // the setting whose pictures are shown
  enum Naming { kNone, kNew, kCopy, kRename } naming = kNone;
  char name[32] = {};
  bool zero = true, use = false;
  std::vector<int> saving;       // the drafts still to send
};
Page g_page;
constexpr int kShared = 0;  // no build has this id
constexpr const char* kSubs[] = {"equipment", "info", "look", "custom"};

ImU32 Ink(const ImVec4& c) { return rinkside::U32(c); }
void Picture(rex::ui::ImGuiDrawer* drawer, const std::string& pic, ImVec2 min, ImVec2 max) {
  hut_pictures::Draw(ImGui::GetWindowDrawList(), drawer, "/hut-picture/pro/" + pic + ".png", min, max);
}

// Cells of one width side by side, over as many lines as they need.
class Row {
 public:
  Row(float width, float height, float gap) : w_(width), h_(height), gap_(gap), at_(ImGui::GetCursorScreenPos()), room_(ImGui::GetContentRegionAvail().x) {
    columns_ = std::max(1, int((room_ + gap) / (width + gap)));
  }
  // The next cell, with its ground drawn; true when pressed.
  bool Cell(const char* id, bool on, ImVec2* min, ImVec2* max, bool enabled = true) {
    *min = ImVec2(at_.x + float(n_ % columns_) * (w_ + gap_), at_.y + float(n_ / columns_) * (h_ + gap_));
    *max = ImVec2(min->x + w_, min->y + h_);
    ++n_;
    bool lit = false;
    const bool pressed = hut::Hit(id, *min, *max, &lit) && enabled;
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled(*min, *max, Ink(lit && enabled ? rinkside::P().ground3 : rinkside::P().ground2), Px(12));
    if (on) d->AddRect(*min, *max, Ink(rinkside::P().ink), Px(12), 0, Px(2));
    return pressed;
  }
  ~Row() {
    ImGui::SetCursorScreenPos(at_);
    ImGui::Dummy(ImVec2(room_, float((n_ + columns_ - 1) / columns_) * (h_ + gap_)));
  }

 private:
  float w_, h_, gap_;
  ImVec2 at_;
  float room_;
  int columns_ = 1, n_ = 0;
};

// --- The builds and what is changed on them ---

const Json& Builds(const Json& pro, int slot) {
  for (const Json& p : List(pro, "positions"))
    if (Int(p, "slot") == slot) return List(p, "builds");
  return List(pro, "");
}
const Json& Active(const Json& pro, int slot) {
  const Json& all = Builds(pro, slot);
  for (const Json& b : all)
    if (Int(b, "active")) return b;
  return all.empty() ? At(pro, "") : all.front();
}
const Json& Chosen(const Json& pro, int slot) {
  for (const Json& b : Builds(pro, slot))
    if (Int(b, "id") == g_page.chosen[slot]) return b;
  return Active(pro, slot);
}
const Json& ById(const Json& pro, int id) {
  for (const Json& p : List(pro, "positions"))
    for (const Json& b : List(p, "builds"))
      if (Int(b, "id") == id) return b;
  return At(pro, "");
}
Json Plain(const Json& b) { return {{"type", At(b, "type")}, {"ratings", At(b, "ratings")}, {"boosts", At(b, "boosts")}, {"pack", Int(b, "pack", -1)}, {"view", At(b, "settings")}}; }
Json There(const Json& pro, int id) { return id == kShared ? At(pro, "shared") : Plain(ById(pro, id)); }
int RevOf(const Json& pro, int id) { return id == kShared ? Int(pro, "shared_rev") : Int(ById(pro, id), "rev"); }
Json Now(const Json& pro, int id) {
  const auto it = g_page.drafts.find(id);
  return it != g_page.drafts.end() ? it->second.now : There(pro, id);
}
rules::Ratings RatingsOf(const Json& build) {
  rules::Ratings r;
  for (const Json& v : List(build, "ratings")) r.push_back(v.is_number() ? v.get<int>() : 0);
  r.resize(std::max<size_t>(r.size(), 34));
  return r;
}
rules::Ratings Boosted(const Json& c, int slot, const Json& build) { return rules::Boosted(c, slot, Int(build, "type"), RatingsOf(build), At(build, "boosts")); }
int Overall(const Json& c, int slot, const Json& build) {
  const int pack = Int(build, "pack", -1);
  return rules::Overall(c, slot, rules::Pack(c, pack) ? rules::Packed(c, RatingsOf(build), pack) : Boosted(c, slot, build));
}
void Change(const Json& pro, int id, Json to) {
  Page& p = g_page;
  const auto it = p.drafts.find(id);
  Draft d = it != p.drafts.end() ? it->second : Draft{RevOf(pro, id), There(pro, id), {}};
  if (to == d.base) p.drafts.erase(id);
  else d.now = std::move(to), p.drafts[id] = std::move(d);
  Say("", false);
}
void Change(const Json& pro, int id, const char* key, Json v) {
  Json to = Now(pro, id);
  to[key] = std::move(v);
  Change(pro, id, std::move(to));
}
void Put(const Site& site, int id, const Json& setting, const Json& v) {
  const bool shared = Int(setting, "shared") != 0;
  const int key = shared ? kShared : id;
  const auto it = g_page.drafts.find(key);
  const Json base = it != g_page.drafts.end() ? it->second.base : There(site.pro, key), now = Now(site.pro, key);
  if (shared) Change(site.pro, key, rules::Put(site.catalog, now, base, Text(setting, "id"), v));
  else Change(site.pro, key, "view", rules::Put(site.catalog, At(now, "view"), At(base, "view"), Text(setting, "id"), v));
}

Json Differs(const Json& to, const Json& from) {
  Json out = Json::object();
  for (const auto& [k, v] : to.items())
    if (!v.is_null() && v != At(from, k.c_str())) out[k] = v;
  return out;
}
// The next of the changes to the server; then the ones after it.
void SaveNext() {
  Page& p = g_page;
  if (p.saving.empty()) return Say("Saved. The game has it the next time you're in its menus.", true);
  const int id = p.saving.back();
  p.saving.pop_back();
  const auto it = p.drafts.find(id);
  if (it == p.drafts.end()) return SaveNext();
  const Draft& d = it->second;
  Json body;
  if (id == kShared) {
    body = {{"do", "shared"}, {"rev", d.rev}, {"set", Differs(d.now, d.base)}};
  } else {
    body = {{"do", "save"}, {"id", id}, {"rev", d.rev}, {"set", Differs(At(d.now, "view"), At(d.base, "view"))}};
    if (At(d.now, "type") != At(d.base, "type") || At(d.now, "ratings") != At(d.base, "ratings")) body["type"] = d.now["type"], body["ratings"] = d.now["ratings"];
    if (At(d.now, "boosts") != At(d.base, "boosts")) body["boosts"] = d.now["boosts"];
    if (At(d.now, "pack") != At(d.base, "pack")) body["pack"] = d.now["pack"];
  }
  Tell("build", std::move(body), [id] { g_page.drafts.erase(id), SaveNext(); });
}
void Save() {
  g_page.saving.clear();
  for (const auto& [id, d] : g_page.drafts) g_page.saving.push_back(id);
  std::reverse(g_page.saving.begin(), g_page.saving.end());  // what all builds share first
  SaveNext();
}
// A build that is gone, or that has the same change now, has nothing left to save.
void Settle(const Json& pro) {
  std::erase_if(g_page.drafts, [&](const auto& x) { return (x.first != kShared && ById(pro, x.first).is_null()) || There(pro, x.first) == x.second.now; });
}

// --- Hockey Shop ---

std::string EmptyBadge(int pic) {
  static const std::map<int, int> kEmpty = {{1, 5}, {2, 6}, {3, 7}, {4, 8}, {7, 10}, {8, 9}, {9, 11}, {10, 12}, {11, 13}};
  const auto it = kEmpty.find(pic);
  return "boost/" + std::to_string(it == kEmpty.end() ? 5 : it->second);
}
std::string Badge(int amount) { return "boost/" + std::to_string(amount == 3 ? 2 : amount == 5 ? 3 : 4); }
int BoostAt(const Json& build, int at) { return At(build, "boosts")[size_t(at)].get<int>(); }

void SetBoost(const Site& site, int id, const Json& build, int at, int item) {
  Json boosts = At(build, "boosts");
  boosts[size_t(at)] = item;
  Change(site.pro, id, "boosts", std::move(boosts));
}

// Where the build's own ratings and boosts are changed while a pack is played instead.
void Waiting(const Site& site, int id, const Json& build, const char* what) {
  const Json* on = rules::Pack(site.catalog, Int(build, "pack", -1));
  if (!on) return;
  rinkside::Note(("You play with the " + Text(*on, "name") + " pack now, not with " + what + ". They count again once the pack is off.").c_str());
  if (rinkside::Button("Take the pack off", Kind::Line)) Change(site.pro, id, "pack", -1);
}

void Packs(rex::ui::ImGuiDrawer* drawer, const Site& site, int id, const Json& build) {
  const Json& c = site.catalog;
  const auto own = RatingsOf(build);
  const int now = Int(build, "pack", -1);
  rinkside::Note("A pack is a ready-made set of ratings. It replaces this build's own attributes and boosts, which are kept for when you take it off.");
  int press = 0;
  {
    Row row(Px(270), Px(84), Px(8));
    ImDrawList* d = ImGui::GetWindowDrawList();
    const rinkside::Fonts& fonts = rinkside::GetFonts();
    for (const Json* p : rules::Packs(c, g_page.slot)) {
      const int pack = Int(*p, "id");
      ImVec2 min, max;
      ImGui::PushID(pack);
      if (row.Cell("##pack", pack == now, &min, &max)) press = pack;
      ImGui::PopID();
      const float x = min.x + Px(102), w = max.x - x - Px(52);
      Picture(drawer, Text(*p, "pic"), ImVec2(min.x + Px(8), min.y + Px(8)), ImVec2(x - Px(8), max.y - Px(8)));
      hut::DrawFitted(d, fonts.semibold, Px(16), ImVec2(x, min.y + Px(22)), w, 0, Ink(rinkside::P().ink), Text(*p, "name"));
      hut::DrawFitted(d, fonts.regular, Px(14), ImVec2(x, min.y + Px(44)), w, 0, Ink(rinkside::P().ink3), pack == now ? "Equipped" : "Boost pack");
      hut::DrawFitted(d, fonts.bold, Px(26), ImVec2(max.x - Px(48), min.y + Px(27)), Px(38), 1, Ink(rinkside::P().ink), std::to_string(rules::Overall(c, g_page.slot, rules::Packed(c, own, pack))));
    }
  }
  if (press) return Change(site.pro, id, "pack", press == now ? -1 : press);
  const Json* on = rules::Pack(c, now);
  if (!on) return;
  rinkside::Section((Text(*on, "name") + " ratings").c_str());
  const auto played = rules::Packed(c, own, now);
  for (const Json& cat : rules::Categories(c, g_page.slot)) {
    std::string line;
    for (const Json& a : List(cat, "attributes")) line += (line.empty() ? "" : ", ") + a[1].get<std::string>() + " " + std::to_string(played[a[0].get<size_t>()]);
    ImGui::TextWrapped("%s: %s", Text(cat, "name").c_str(), line.c_str());
  }
  if (rinkside::Button("Take the pack off", Kind::Line)) Change(site.pro, id, "pack", -1);
}

void Boosts(rex::ui::ImGuiDrawer* drawer, const Site& site, int id, const Json& build) {
  const Json& c = site.catalog;
  ImDrawList* d = ImGui::GetWindowDrawList();
  const float room = ImGui::GetContentRegionAvail().x, h = Px(104), text = Px(14.5f), art = Px(120);
  const rinkside::Fonts& fonts = rinkside::GetFonts();
  bool any = false;
  for (const Json* place : rules::Places(c, g_page.slot)) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    d->AddRectFilled(at, ImVec2(at.x + room, at.y + h), Ink(rinkside::P().ground2), Px(14));
    Picture(drawer, "shop/" + std::to_string(Int(*place, "pic")), ImVec2(at.x + Px(8), at.y + Px(6)), ImVec2(at.x + art, at.y + h - Px(28)));
    hut::DrawFitted(d, fonts.semibold, text, ImVec2(at.x + Px(8), at.y + h - Px(23)), art - Px(8), 0.5f, Ink(rinkside::P().ink), Text(*place, "name"));
    const float w = (room - art - Px(16)) / 3;
    for (int n = 0; n < 3; ++n) {
      const int slot = 3 * Int(*place, "type") + n, item = BoostAt(build, slot);
      const Json* b = rules::Boost(c, item);
      any |= b != nullptr;
      const ImVec2 min(at.x + art + Px(8) + float(n) * w, at.y + Px(6)), max(min.x + w - Px(6), at.y + h - Px(6));
      bool lit = false;
      ImGui::PushID(slot);
      if (hut::Hit("##slot", min, max, &lit)) g_page.place = slot;
      ImGui::PopID();
      if (lit) d->AddRectFilled(min, max, Ink(rinkside::P().ground3), Px(12));
      const float side = Px(60), x = (min.x + max.x - side) / 2;
      Picture(drawer, b ? Badge(rules::Amount(c, item)) : EmptyBadge(Int(*place, "pic")), ImVec2(x, min.y + Px(4)), ImVec2(x + side, min.y + Px(4) + side));
      hut::DrawFitted(d, fonts.regular, text, ImVec2(min.x + Px(4), max.y - Px(22)), w - Px(14), 0.5f, Ink(b ? rinkside::P().ink : rinkside::P().ink3), b ? Text(*b, "name") : "Empty");
    }
    ImGui::SetCursorScreenPos(at);
    ImGui::Dummy(ImVec2(room, h));
  }
  if (!any) return rinkside::Note("Pick a slot to equip an attribute boost. Everything is unlocked.");
  rinkside::Section("Your boosts");
  const auto boosted = Boosted(c, g_page.slot, build);
  std::string line;
  for (const auto& [attribute, n] : rules::Added(c, At(build, "boosts")))
    for (const Json& cat : rules::Categories(c, g_page.slot))
      for (const Json& a : List(cat, "attributes"))
        if (a[0] == attribute) line += (line.empty() ? "" : ", ") + a[1].get<std::string>() + " " + std::to_string(boosted[size_t(attribute)]) + " (+" + std::to_string(n) + ")";
  ImGui::TextWrapped("%s", line.c_str());
  if (rinkside::Button("Take all off", Kind::Line)) Change(site.pro, id, "boosts", Json(std::vector<int>(At(build, "boosts").size(), -1)));
}

void Shop(rex::ui::ImGuiDrawer* drawer, const Site& site, int id, const Json& build) {
  static const char* const kShelves[] = {"Attribute Boosts", "Boost Packs"};
  rinkside::Segmented("##shelf", &g_page.shelf, kShelves, 2);
  if (g_page.shelf) return Packs(drawer, site, id, build);
  Waiting(site, id, build, "these boosts");
  Boosts(drawer, site, id, build);
}

void BoostPicker(rex::ui::ImGuiDrawer* drawer, const Site& site, int id, const Json& build) {
  Page& p = g_page;
  const Json& c = site.catalog;
  const Json* place = nullptr;
  const auto places = rules::Places(c, p.slot);
  for (const Json* x : places)
    if (Int(*x, "type") == p.place / 3) place = x;
  if (!place || rinkside::Button("Back", Kind::Line)) return void(p.place = -1);
  const int now = BoostAt(build, p.place);
  if (now >= 0) {
    ImGui::SameLine();
    if (rinkside::Button("Take the boost off", Kind::Line)) return SetBoost(site, id, build, p.place, -1), void(p.place = -1);
  }
  rinkside::Section((Text(*place, "name") + ", slot " + std::to_string(p.place % 3 + 1)).c_str());
  const auto ratings = RatingsOf(build);
  const auto fits = rules::Fitting(c, p.slot, *place);
  const Json &groups = List(c, "boost_groups"), &amounts = List(c, "boost_amounts");
  ImDrawList* d = ImGui::GetWindowDrawList();
  const float room = ImGui::GetContentRegionAvail().x, h = Px(56);
  for (size_t g = 0; g < groups.size(); ++g) {
    bool titled = false;
    for (const Json* b : fits) {
      if (Int(*b, "group") != int(g) + 1) continue;
      if (!titled) rinkside::Section(groups[g].get<std::string>().c_str()), titled = true;
      const ImVec2 at = ImGui::GetCursorScreenPos();
      ImGui::PushID(Int(*b, "id"));
      hut::DrawFitted(d, rinkside::GetFonts().semibold, Px(17), ImVec2(at.x, at.y + Px(8)), room - 3 * h - Px(30), 0, Ink(rinkside::P().ink), Text(*b, "name"));
      hut::DrawFitted(d, rinkside::GetFonts().regular, Px(14), ImVec2(at.x, at.y + Px(28)), room - 3 * h - Px(30), 0, Ink(rinkside::P().ink3), std::to_string(ratings[size_t(Int(*b, "attr"))]) + " now");
      for (size_t k = 0; k < amounts.size(); ++k) {
        const int item = Int(*b, "id") + int(k);
        // In use on another place: the game has each boost once.
        bool used = false;
        for (size_t i = 0; i < At(build, "boosts").size(); ++i) used |= int(i) != p.place && BoostAt(build, int(i)) == item;
        const ImVec2 min(at.x + room - float(amounts.size() - k) * (h + Px(6)), at.y), max(min.x + h, at.y + h);
        bool lit = false;
        ImGui::PushID(int(k));
        const bool pressed = hut::Hit("##boost", min, max, &lit);
        ImGui::PopID();
        if (now == item || (lit && !used)) d->AddRectFilled(min, max, Ink(rinkside::P().ground3), Px(12));
        if (now == item) d->AddRect(min, max, Ink(rinkside::P().ink), Px(12), 0, Px(2));
        hut_pictures::Draw(d, drawer, "/hut-picture/pro/" + Badge(amounts[k].get<int>()) + ".png", ImVec2(min.x + Px(3), min.y + Px(3)), ImVec2(max.x - Px(3), max.y - Px(3)), hut_pictures::Fit::kCentre, used ? 0.25f : 1.0f);
        if (lit && used) ImGui::SetTooltip("In use on another slot");
        if (pressed && !used) SetBoost(site, id, build, p.place, item), p.place = -1;
      }
      ImGui::PopID();
      ImGui::SetCursorScreenPos(at);
      ImGui::Dummy(ImVec2(room, h));
      if (p.place < 0) return;
    }
  }
}

// --- Edit Pro ---

bool Pictured(const Json& s) {
  const Json& options = List(s, "options");
  return Text(s, "kind") == "pick" && std::any_of(options.begin(), options.end(), [](const Json& o) { return o.contains("pic"); });
}
const Json* Picked(const Json& s, const Json& view) {
  const Json &options = List(s, "options"), &v = At(view, Text(s, "id").c_str());
  return v.is_number() && v.get<size_t>() < options.size() ? &options[v.get<size_t>()] : nullptr;
}
std::string NumberText(const std::string& id, int n) {
  return id == "height" ? std::to_string(n / 12) + "' " + std::to_string(n % 12) + "\"" : id == "weight" ? std::to_string(n) + " lb" : std::to_string(n);
}

void Control(const Site& site, int id, const Json& s, const Json& view) {
  const std::string key = Text(s, "id"), kind = Text(s, "kind");
  const Json& v = At(view, key.c_str());
  const char* shut = rules::Shut(site.catalog, view, s);
  ImGui::PushID(key.c_str());
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(Text(s, "name").c_str());
  if (kind != "colors") {
    ImGui::SameLine(Px(230));
    ImGui::SetNextItemWidth(Px(330));
  }
  ImGui::BeginDisabled(shut != nullptr);
  if (kind == "text") {
    char text[32];
    std::snprintf(text, sizeof(text), "%s", v.is_string() ? v.get<std::string>().c_str() : "");
    if (ImGui::InputText("##text", text, size_t(std::min(Int(s, "most") + 1, int(sizeof(text)))))) Put(site, id, s, text);
  } else if (kind == "number") {
    int n = v.is_number() ? v.get<int>() : 0;
    const int low = Int(s, "min"), high = Int(s, "max");
    if (ImGui::SliderInt("##number", &n, std::min(low, n), std::max(high, n), NumberText(key, n).c_str(), ImGuiSliderFlags_AlwaysClamp)) Put(site, id, s, std::clamp(n, low, high));
  } else if (kind == "colors") {
    const Json &of = rules::Setting(site.catalog, Text(s, "of")), &zones = List(s, "zones");
    const Json* model = Picked(of, view);
    size_t count = zones.size();
    if (model) count = size_t(Int(At(s, "fewer"), At(*model, "v")[0].dump().c_str(), int(count)));
    for (size_t i = 0; i < std::min(count, v.size()); ++i) {
      unsigned rgb = 0;
      std::sscanf(v[i].get<std::string>().c_str(), "#%x", &rgb);
      float color[3] = {float(rgb >> 16 & 255) / 255, float(rgb >> 8 & 255) / 255, float(rgb & 255) / 255};
      ImGui::PushID(int(i));
      if (i % 3) ImGui::SameLine(float(i % 3) * Px(190));
      if (ImGui::ColorEdit3(zones[i].get<std::string>().c_str(), color, ImGuiColorEditFlags_NoInputs)) {
        char hex[8];
        std::snprintf(hex, sizeof(hex), "#%02x%02x%02x", int(color[0] * 255 + 0.5f), int(color[1] * 255 + 0.5f), int(color[2] * 255 + 0.5f));
        Json next = v;
        next[i] = hex;
        Put(site, id, s, next);
      }
      ImGui::PopID();
    }
    if (rinkside::Button("Base color everywhere", Kind::Line) && !v.empty()) Put(site, id, s, Json(std::vector<Json>(v.size(), v[0])));
  } else {
    const Json* picked = Picked(s, view);
    const bool open = ImGui::BeginCombo("##pick", picked ? Text(*picked, "name").c_str() : "Not picked", ImGuiComboFlags_NoArrowButton);
    rinkside::ComboChevron(open);
    if (open) {
      const Json& options = List(s, "options");
      for (size_t i = 0; i < options.size(); ++i) {
        if (!rules::Offered(view, options[i])) continue;
        const bool on = &options[i] == picked;
        ImGui::PushID(int(i));
        if (ImGui::Selectable(Text(options[i], "name").c_str(), on) && !on) Put(site, id, s, int(i));
        if (on) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    if (picked && !Text(*picked, "about").empty() && !shut) rinkside::Note(Text(*picked, "about").c_str());
  }
  ImGui::EndDisabled();
  if (shut) rinkside::Note(shut);
  ImGui::PopID();
}

// The settings with pictures as tiles, the others as rows.
void Settings(rex::ui::ImGuiDrawer* drawer, const Site& site, int id, const std::vector<const Json*>& list, const Json& view) {
  if (std::any_of(list.begin(), list.end(), [](const Json* s) { return Pictured(*s); })) {
    Row row(Px(180), Px(158), Px(10));
    for (const Json* s : list) {
      if (!Pictured(*s)) continue;
      const Json* picked = Picked(*s, view);
      const bool shut = rules::Shut(site.catalog, view, *s) != nullptr;
      ImVec2 min, max;
      if (row.Cell(Text(*s, "id").c_str(), false, &min, &max, !shut)) g_page.choose = Text(*s, "id");
      ImDrawList* d = ImGui::GetWindowDrawList();
      const float w = max.x - min.x - Px(16);
      hut::DrawFitted(d, rinkside::GetFonts().regular, Px(14), ImVec2(min.x + Px(8), min.y + Px(8)), w, 0.5f, Ink(rinkside::P().ink3), Text(*s, "name"));
      if (picked && picked->contains("pic")) Picture(drawer, Text(*picked, "pic"), ImVec2(min.x + Px(14), min.y + Px(28)), ImVec2(max.x - Px(14), max.y - Px(32)));
      hut::DrawFitted(d, rinkside::GetFonts().semibold, Px(14.5f), ImVec2(min.x + Px(8), max.y - Px(25)), w, 0.5f, Ink(shut ? rinkside::P().ink3 : rinkside::P().ink), picked ? Text(*picked, "name") : "Not picked");
    }
  }
  for (const Json* s : list)
    if (!Pictured(*s)) Control(site, id, *s, view);
}

Json ViewOf(const Site& site, const Json& build) {
  Json view = Now(site.pro, kShared);
  view.update(At(build, "view"));
  return view;
}

void Edit(rex::ui::ImGuiDrawer* drawer, const Site& site, int id, const Json& build) {
  static const char* const kNames[] = {"Equipment", "Player info", "Appearance", "Customization"};
  rinkside::Segmented("##sub", &g_page.sub, kNames, 4);
  const Json view = ViewOf(site, build);
  std::vector<const Json*> shared, own;
  for (const Json& s : List(site.catalog, "settings")) {
    const std::string who = Text(s, "for");
    if (Text(s, "tab") != kSubs[g_page.sub] || (!who.empty() && (who == "goalie") != rules::Goalie(g_page.slot)) || rules::Absent(view, s)) continue;
    (Int(s, "shared") ? shared : own).push_back(&s);
  }
  if (!shared.empty()) rinkside::Section("For all your builds"), Settings(drawer, site, id, shared, view);
  if (!own.empty() && !shared.empty()) rinkside::Section("For this build");
  Settings(drawer, site, id, own, view);
}

void OptionPicker(rex::ui::ImGuiDrawer* drawer, const Site& site, int id, const Json& build) {
  Page& p = g_page;
  const Json& s = rules::Setting(site.catalog, p.choose);
  if (s.is_null() || rinkside::Button("Back", Kind::Line)) return p.choose.clear();
  rinkside::Section(Text(s, "name").c_str());
  const Json view = ViewOf(site, build);
  const Json& options = List(s, "options");
  const Json* picked = Picked(s, view);
  int press = -1;
  {
    Row row(Px(180), Px(136), Px(10));
    const ImRect seen = rinkside::CurrentWindow()->ClipRect;
    for (size_t i = 0; i < options.size(); ++i) {
      if (!rules::Offered(view, options[i])) continue;
      ImVec2 min, max;
      ImGui::PushID(int(i));
      if (row.Cell("##option", &options[i] == picked, &min, &max)) press = int(i);
      ImGui::PopID();
      if (max.y < seen.Min.y || min.y > seen.Max.y) continue;  // its picture isn't asked for either
      Picture(drawer, Text(options[i], "pic"), ImVec2(min.x + Px(12), min.y + Px(8)), ImVec2(max.x - Px(12), max.y - Px(28)));
      hut::DrawFitted(ImGui::GetWindowDrawList(), rinkside::GetFonts().regular, Px(14), ImVec2(min.x + Px(6), max.y - Px(23)), max.x - min.x - Px(12), 0.5f, Ink(rinkside::P().ink), Text(options[i], "name"));
    }
  }
  if (press >= 0) Put(site, id, s, press), p.choose.clear();
}

// --- Edit Attributes ---

void Attributes(const Site& site, int id, const Json& build) {
  const Json& c = site.catalog;
  Waiting(site, id, build, "these attributes");
  const auto types = rules::Types(c, g_page.slot);
  const int start = Int(c, "start");
  const Json& cats = rules::Categories(c, g_page.slot);
  auto ratings = RatingsOf(build);
  const auto keep = [&](const Json& type) {
    Json to = build, r = At(build, "ratings");
    for (size_t i = 0; i < r.size(); ++i) r[i] = ratings[i];
    to["type"] = type, to["ratings"] = std::move(r);
    Change(site.pro, id, std::move(to));
  };
  int at = 0;
  std::vector<std::string> texts;
  std::vector<const char*> names;
  for (size_t i = 0; i < types.size(); ++i) {
    texts.push_back(Text(*types[i], "name"));
    if (Int(*types[i], "v") == Int(build, "type")) at = int(i);
  }
  for (const std::string& t : texts) names.push_back(t.c_str());
  const bool picked = rinkside::SegmentedWidth(names.data(), int(names.size())) > ImGui::GetContentRegionAvail().x
                          ? (ImGui::SetNextItemWidth(Px(260)), rinkside::Combo("##type", &at, names.data(), int(names.size())))
                          : rinkside::Segmented("##type", &at, names.data(), int(names.size()));
  if (picked) {
    for (const Json& cat : cats)
      for (const Json& a : List(cat, "attributes")) ratings[a[0].get<size_t>()] = start;
    return keep(At(*types[size_t(at)], "v"));
  }
  rinkside::Note(("Another player type starts the attributes over, as in the game. Each category has its own " + hut::Num(Int(c, "xp")) + " XP.").c_str());
  const Json& type = rules::Type(c, g_page.slot, Int(build, "type"));
  const auto added = rules::Added(c, At(build, "boosts"));
  bool changed = false;
  for (const Json& cat : cats) {
    const int left = Int(c, "xp") - rules::Spent(c, type, cat, ratings);
    const std::string name = Text(cat, "name");
    ImGui::PushID(name.c_str());
    rinkside::Section(name.c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%s XP left", hut::Num(left).c_str());
    ImGui::SameLine();
    if (rinkside::Button("Start over", Kind::Ghost)) {
      for (const Json& a : List(cat, "attributes")) ratings[a[0].get<size_t>()] = start;
      changed = true;
    }
    for (const Json& a : List(cat, "attributes")) {
      const int attribute = a[0].get<int>(), cap = List(type, "cap")[size_t(attribute)].get<int>();
      int& r = ratings[size_t(attribute)];
      const int next = rules::Next(c, type, attribute, r);
      ImGui::PushID(attribute);
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(a[1].get<std::string>().c_str());
      ImGui::SameLine(Px(190));
      int to = r;
      const ImVec2 square(ImGui::GetFrameHeight(), ImGui::GetFrameHeight());
      if (rinkside::Button("-", Kind::Line, square, r > start)) to = r - 1;
      ImGui::SameLine();
      ImGui::SetNextItemWidth(std::max(Px(120), ImGui::GetContentRegionAvail().x - Px(292)));
      ImGui::SliderInt("##rating", &to, start, 99, "%d", ImGuiSliderFlags_AlwaysClamp);
      ImGui::SameLine();
      if (rinkside::Button("+", Kind::Line, square, r < cap && next <= left)) to = r + 1;
      ImGui::SameLine();
      const auto boost = added.find(attribute);
      const std::string more = boost == added.end() ? "" : "+" + std::to_string(boost->second) + "  ";
      ImGui::AlignTextToFramePadding();
      ImGui::TextColored(rinkside::P().good, "%s", more.c_str());
      ImGui::SameLine(0, 0);
      ImGui::TextColored(rinkside::P().ink3, "%s", r >= cap ? "At its cap" : (std::to_string(next) + " of " + hut::Num(left) + " XP, cap " + std::to_string(cap)).c_str());
      if (to != r) r = std::max(start, std::min(to, rules::Reach(c, type, cat, ratings, attribute))), changed = true;
      ImGui::PopID();
    }
    ImGui::PopID();
  }
  if (changed) keep(At(build, "type"));
}

// --- The builds ---

void NameForm(const Site& site, const Json& there, const Json& build) {
  Page& p = g_page;
  const int id = Int(there, "id");
  rinkside::Section(p.naming == Page::kRename ? "Rename this build" : p.naming == Page::kCopy ? "Duplicate this build" : "New build");
  ImGui::SetNextItemWidth(Px(300));
  ImGui::InputTextWithHint("##name", "Name", p.name, 25);
  if (p.naming == Page::kNew) {
    static const char* const kWays[] = {"From zero", "A copy"};
    int way = p.zero ? 0 : 1;
    rinkside::Segmented("##from", &way, kWays, 2);
    p.zero = way == 0;
    rinkside::Note(p.zero ? "All XP to spend, no boosts." : ("Starts as " + Text(there, "name") + ".").c_str());
  }
  if (p.naming != Page::kRename) {
    rinkside::Toggle("##use", &p.use);
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Set it active");
  }
  if (rinkside::Button(p.naming == Page::kRename ? "Save name" : "Create", Kind::Solid, ImVec2(0, 0), p.name[0] && !Busy())) {
    if (p.naming == Page::kRename) return Tell("build", {{"do", "rename"}, {"id", id}, {"name", p.name}}, [] { g_page.naming = Page::kNone; });
    Json body = {{"do", "new"}, {"id", id}, {"name", p.name}, {"use", p.use}};
    const bool zero = p.naming == Page::kNew && p.zero;
    Json ratings = At(build, "ratings");
    if (zero) {
      for (size_t i = 1; i < ratings.size(); ++i) ratings[i] = Int(site.catalog, "start");
      body["boosts"] = std::vector<int>(At(build, "boosts").size(), -1), body["pack"] = -1;
    } else {
      body["boosts"] = At(build, "boosts"), body["pack"] = At(build, "pack"), body["set"] = Differs(At(build, "view"), At(there, "settings"));
    }
    if (At(build, "type") != At(there, "type") || ratings != At(there, "ratings")) body["type"] = At(build, "type"), body["ratings"] = ratings;
    Tell("build", std::move(body), [zero] {
      // The newest of the position is the one made.
      Page& page = g_page;
      for (const Json& b : Builds(eashl_site::Get()->pro, page.slot)) page.chosen[page.slot] = std::max(page.chosen[page.slot], Int(b, "id"));
      page.naming = Page::kNone;
      if (zero) page.section = kAttributes;
    });
  }
  ImGui::SameLine();
  if (rinkside::Button("Cancel", Kind::Ghost)) p.naming = Page::kNone;
}

void Name(Page::Naming what, const std::string& name) {
  g_page.naming = what, g_page.zero = true, g_page.use = false;
  std::snprintf(g_page.name, sizeof(g_page.name), "%s", name.c_str());
}

void Choices(const Site& site) {
  Page& p = g_page;
  const Json &c = site.catalog, &pro = site.pro;
  ImDrawList* d = ImGui::GetWindowDrawList();
  const rinkside::Fonts& fonts = rinkside::GetFonts();
  const float text = Px(14.5f);
  ImVec2 min, max;
  {
    const float gap = Px(8);
    Row row((ImGui::GetContentRegionAvail().x - 4 * gap) / 5 - 0.5f, Px(52), gap);
    for (const Json& x : List(c, "positions")) {
      const int slot = Int(x, "slot");
      ImGui::PushID(slot);
      if (row.Cell("##position", slot == p.slot, &min, &max)) p.slot = slot, p.naming = Page::kNone, Forget();
      ImGui::PopID();
      const float w = max.x - min.x - Px(24);
      hut::DrawFitted(d, fonts.bold, Px(20), ImVec2(min.x + Px(12), min.y + Px(14)), w, 0, Ink(rinkside::P().ink), Text(x, "code"));
      hut::DrawFitted(d, fonts.bold, Px(20), ImVec2(min.x + Px(12), min.y + Px(14)), w, 1, Ink(rinkside::P().ink), std::to_string(Overall(c, slot, Now(pro, Int(Active(pro, slot), "id")))));
    }
  }
  const Json &there = Chosen(pro, p.slot), &all = Builds(pro, p.slot);
  const bool more = int(all.size()) < Int(pro, "most");
  {
    Row row(Px(222), Px(60), Px(8));
    for (const Json& b : all) {
      const int id = Int(b, "id");
      const Json now = Now(pro, id);
      ImGui::PushID(id);
      if (row.Cell("##build", &b == &there, &min, &max)) p.chosen[p.slot] = id, p.naming = Page::kNone, Forget();
      ImGui::PopID();
      const float x = min.x + Px(54), w = max.x - x - Px(10);
      hut::DrawFitted(d, fonts.bold, Px(26), ImVec2(min.x + Px(12), min.y + Px(15)), Px(40), 0, Ink(rinkside::P().ink), std::to_string(Overall(c, p.slot, now)));
      hut::DrawFitted(d, fonts.semibold, text * 1.08f, ImVec2(x, min.y + Px(11)), w, 0, Ink(rinkside::P().ink), Text(b, "name"));
      const Json* pack = rules::Pack(c, Int(now, "pack", -1));
      const std::string about = (pack ? Text(*pack, "name") + " pack" : Text(rules::Type(c, p.slot, Int(now, "type")), "name")) + (p.drafts.contains(id) ? ", not saved" : Int(b, "active") ? ", active" : "");
      hut::DrawFitted(d, fonts.regular, text, ImVec2(x, min.y + Px(32)), w, 0, Ink(Int(b, "active") ? rinkside::P().good : rinkside::P().ink3), about);
    }
    if (more) {
      if (row.Cell("##new", false, &min, &max)) Name(Page::kNew, "");
      hut::DrawFitted(d, fonts.semibold, text * 1.08f, ImVec2(min.x, min.y + Px(21)), max.x - min.x, 0.5f, Ink(rinkside::P().ink2), "+  New build");
    }
  }
  const std::string name = Text(there, "name");
  const int id = Int(there, "id");
  if (p.naming != Page::kNone) return NameForm(site, there, Now(pro, id));
  if (!Int(there, "active")) {
    const bool dirty = p.drafts.contains(id);
    if (rinkside::Button("Set active", Kind::Solid, ImVec2(0, 0), !dirty && !Busy())) Tell("build", {{"do", "use"}, {"id", id}}, [name] { Say(name + " is active. The game has it the next time you're in its menus.", true); });
    if (dirty && ImGui::IsItemHovered()) ImGui::SetTooltip("Save it first");
    ImGui::SameLine();
  }
  if (rinkside::Button("Rename", Kind::Line)) Name(Page::kRename, name);
  if (more) {
    ImGui::SameLine();
    if (rinkside::Button("Duplicate", Kind::Line)) Name(Page::kCopy, name);
  }
  if (!Int(there, "active")) {
    ImGui::SameLine();
    if (Sure("Delete", ("Yes, delete " + name).c_str(), "It can't be brought back.")) Tell("build", {{"do", "delete"}, {"id", id}});
  }
}

// What isn't saved, always in sight under the page.
void Bar(const Json& pro) {
  Page& p = g_page;
  const bool old = std::any_of(p.drafts.begin(), p.drafts.end(), [&](const auto& x) { return x.second.rev != RevOf(pro, x.first); });
  rinkside::Rule();
  if (old && !Busy()) {
    rinkside::Note("What you're changing was also changed in the game or on another page.");
    if (rinkside::Button("Keep my changes"))
      for (auto& [id, d] : p.drafts) d.rev = RevOf(pro, id), d.base = There(pro, id);
    ImGui::SameLine();
    if (rinkside::Button("Use the new one", Kind::Line)) p.drafts.clear(), Say("", false);
    return;
  }
  if (p.drafts.empty()) return Said();
  if (rinkside::Button("Save", Kind::Solid, ImVec2(0, 0), !Busy())) Save();
  ImGui::SameLine();
  if (rinkside::Button("Undo", Kind::Line, ImVec2(0, 0), !Busy())) p.drafts.clear(), Say("", false);
  ImGui::SameLine();
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + Px(8));
  ImGui::BeginGroup();
  Said();
  if (!p.drafts.empty() && !Busy()) rinkside::Note(("Not saved: " + (p.drafts.size() == 1 ? p.drafts.begin()->first == kShared ? std::string("your player") : Text(ById(pro, p.drafts.begin()->first), "name") : hut::Many(int(p.drafts.size()), "change"))).c_str());
  ImGui::EndGroup();
}
}  // namespace

void ForgetPro() { g_page = {}; }

void DrawPro(rex::ui::ImGuiDrawer* drawer, const Site& site) {
  Page& p = g_page;
  if (site.catalog.is_null() || site.pro.is_null()) return rinkside::Note("Loading...");
  if (!Int(site.pro, "ready")) return rinkside::Note("Your pro isn't here yet. It comes along the first time you're signed in in the game's menus, with every build you have.");
  Settle(site.pro);
  const bool bar = !p.drafts.empty() || !Silent();
  // A picker is a list of its own, so the page keeps its place under it.
  const std::string list = p.place >= 0 ? "##place" + std::to_string(p.place) : "##pro" + p.choose;
  ImGui::BeginChild(list.c_str(), ImVec2(0, std::max(Px(200), ImGui::GetContentRegionAvail().y - Px(bar ? 92 : 26))), ImGuiChildFlags_NavFlattened);
  const int id = Int(Chosen(site.pro, p.slot), "id");
  const Json build = Now(site.pro, id);
  if (p.place >= 0) {
    BoostPicker(drawer, site, id, build);
  } else if (!p.choose.empty()) {
    OptionPicker(drawer, site, id, build);
  } else {
    Choices(site);
    if (p.naming == Page::kNone) {
      static const char* const kSections[] = {"Hockey Shop", "Edit Pro", "Edit Attributes"};
      ImGui::Dummy(ImVec2(0, Px(2)));
      rinkside::Segmented("##section", &p.section, kSections, 3);
      ImGui::Dummy(ImVec2(0, Px(2)));
      ImGui::PushID(id);
      if (p.section == kShop) Shop(drawer, site, id, build);
      else if (p.section == kEdit) Edit(drawer, site, id, build);
      else Attributes(site, id, build);
      ImGui::PopID();
    }
  }
  ImGui::EndChild();
  if (bar) Bar(site.pro);
}

}  // namespace nhl::ui::eashl
