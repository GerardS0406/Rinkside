#include "online/client/eashl/eashl_rules.h"

#include <algorithm>
#include <cmath>

namespace nhl::eashl_rules {
namespace {
using eashl_site::At;
using eashl_site::Int;
using eashl_site::List;
using eashl_site::Text;

const Json kNone;

template <class F>
const Json& Find(const Json& list, F is) {
  for (const Json& x : list)
    if (is(x)) return x;
  return kNone;
}
int Num(const Json& list, size_t i) { return list.is_array() && i < list.size() && list[i].is_number() ? int(list[i].get<double>()) : 0; }
const Json& Costs(const Json& type, int attribute) { return List(At(type, "cost"), std::to_string(attribute).c_str()); }
int Cost(const Json& c, const Json& type, int attribute, int to) {
  const Json& costs = Costs(type, attribute);
  int sum = 0;
  for (int i = 0; i < to - Int(c, "start"); ++i) sum += Num(costs, size_t(i));
  return sum;
}
bool Is(const Json& view, const char* id, int v) { return At(view, id).is_number() && Int(view, id) == v; }
// The option of `id` that writes `v`; null when none does.
Json Named(const Json& c, const char* id, const Json& v) {
  const Json& options = List(Setting(c, id), "options");
  for (size_t i = 0; i < options.size(); ++i)
    if (At(options[i], "v") == v) return int(i);
  return nullptr;
}
}  // namespace

bool Goalie(int slot) { return slot == 5; }
const Json& Position(const Json& c, int slot) {
  return Find(List(c, "positions"), [&](const Json& p) { return Int(p, "slot") == slot; });
}
std::vector<const Json*> Types(const Json& c, int slot) {
  std::vector<const Json*> out;
  const std::string group = Text(Position(c, slot), "types");
  for (const Json& t : List(c, "types"))
    if (Text(t, "for") == group) out.push_back(&t);
  return out;
}
const Json& Type(const Json& c, int slot, int type) {
  const auto all = Types(c, slot);
  for (const Json* t : all)
    if (Int(*t, "v") == type) return *t;
  return all.empty() ? kNone : *all.front();
}
const Json& Categories(const Json& c, int slot) { return List(At(c, "attributes"), Goalie(slot) ? "goalie" : "skater"); }
const Json& Setting(const Json& c, const std::string& id) {
  return Find(List(c, "settings"), [&](const Json& s) { return Text(s, "id") == id; });
}

int Next(const Json& c, const Json& type, int attribute, int rating) { return Num(Costs(type, attribute), size_t(std::max(0, rating - Int(c, "start")))); }
int Spent(const Json& c, const Json& type, const Json& category, const Ratings& r) {
  int sum = 0;
  for (const Json& a : List(category, "attributes")) sum += Cost(c, type, Num(a, 0), r[size_t(Num(a, 0))]);
  return sum;
}
int Reach(const Json& c, const Json& type, const Json& category, const Ratings& r, int attribute) {
  int left = Int(c, "xp") - Spent(c, type, category, r) + Cost(c, type, attribute, r[size_t(attribute)]), to = Int(c, "start");
  const int cap = Num(List(type, "cap"), size_t(attribute));
  while (to < cap && Next(c, type, attribute, to) <= left) left -= Next(c, type, attribute, to++);
  return to;
}
int Overall(const Json& c, int slot, const Ratings& r) {
  const std::string group = Text(Position(c, slot), "types");
  const Json& parts = List(At(c, "overall"), group.c_str());
  int total = 0;
  for (size_t i = 0; i < parts.size(); ++i) {
    const Json& p = parts[i];
    const int low = Num(p, 0), high = Num(p, 1);
    int sum = 0;
    for (size_t k = 3; k + 1 < p.size(); k += 2) sum += r[size_t(Num(p, k))] * Num(p, k + 1);
    const int score = std::max(0, (sum - low * 100) * 10 / std::max(1, high - low));
    total += Num(p, 2) * (group != "G" && (i == 1 || i == 3) && sum > high * 100 ? score : std::min(score, 999));
  }
  return std::clamp(total / 1000, 36, 99);
}

std::vector<const Json*> Places(const Json& c, int slot) {
  std::vector<const Json*> out;
  for (const Json& p : List(c, "boost_slots"))
    if ((Text(p, "for") == "goalie") == Goalie(slot)) out.push_back(&p);
  return out;
}
const Json* Boost(const Json& c, int item) {
  if (item >= 0)
    for (const Json& b : List(c, "boosts"))
      if (item >= Int(b, "id") && item < Int(b, "id") + 3) return &b;
  return nullptr;
}
int Amount(const Json& c, int item) {
  const Json* b = Boost(c, item);
  return b ? Num(List(c, "boost_amounts"), size_t(item - Int(*b, "id"))) : 0;
}
std::vector<const Json*> Fitting(const Json& c, int slot, const Json& place) {
  std::vector<const Json*> out;
  for (const Json& b : List(c, "boosts"))
    if ((Int(b, "id") >= 72) == Goalie(slot) && (Int(place, "any") || Int(b, "fits") == Int(place, "type"))) out.push_back(&b);
  return out;
}
std::map<int, int> Added(const Json& c, const Json& boosts) {
  std::map<int, int> out;
  for (const Json& i : boosts)
    if (const Json* b = i.is_number() ? Boost(c, i.get<int>()) : nullptr) out[Int(*b, "attr")] += Amount(c, i.get<int>());
  return out;
}
Ratings Boosted(const Json& c, int slot, int type, Ratings r, const Json& boosts) {
  for (const auto& [attribute, n] : Added(c, boosts)) r[size_t(attribute)] += n;
  const Json& cap = List(Type(c, slot, type), "cap");
  for (size_t a = 0; a < std::min(r.size(), cap.size()); ++a) r[a] = std::min(r[a], Num(cap, a));
  return r;
}

std::vector<const Json*> Packs(const Json& c, int slot) {
  std::vector<const Json*> out;
  const std::string group = Text(Position(c, slot), "types");
  for (const Json& p : List(c, "packs"))
    if (Text(p, "for") == group) out.push_back(&p);
  return out;
}
const Json* Pack(const Json& c, int id) {
  for (const Json& p : List(c, "packs"))
    if (Int(p, "id") == id) return &p;
  return nullptr;
}
Ratings Packed(const Json& c, Ratings r, int pack) {
  if (const Json* p = Pack(c, pack)) {
    const Json& own = List(*p, "ratings");
    for (size_t a = 0; a < r.size(); ++a)
      if (const int v = Num(own, a)) r[a] = v;
  }
  return r;
}

Json Put(const Json& c, const Json& view, const Json& base, const std::string& id, const Json& v) {
  Json next = view;
  next[id] = v;
  static const Json kGeneric = {234, 96};
  if (id == "gender") {
    if (v == At(base, "gender")) {
      for (const char* k : {"head", "head_kind", "skin"}) next[k] = At(base, k);
    } else {
      const Json bytes = At(List(Setting(c, id), "options")[v.get<size_t>()], "v");
      const Json head = {bytes[0], bytes[1]}, skin = {bytes[2], bytes[3]};
      next["head"] = v == 0 ? Json() : Named(c, "head", head);
      next["head_kind"] = head == kGeneric ? 1 : 0;
      next["skin"] = Named(c, "skin", skin);
    }
  }
  if (id == "head_kind") next["head"] = v != 0 ? Json() : v == At(base, "head_kind") && At(base, "gender") == next["gender"] ? At(base, "head") : Json(0);
  if (id == "head") next["head_kind"] = 0;
  if (id == "helmet" && Int(List(Setting(c, id), "options")[v.get<size_t>()], "no_visor")) next["visor"] = 0;
  if (Is(next, "visor", 0) && (id == "helmet" || id == "visor")) next["tint"] = 0;
  return next;
}
const char* Shut(const Json& c, const Json& view, const Json& setting) {
  const std::string id = Text(setting, "id");
  if (id == "visor") {
    const Json& helmets = List(Setting(c, "helmet"), "options");
    const int on = Int(view, "helmet", -1);
    if (on >= 0 && size_t(on) < helmets.size() && Int(helmets[size_t(on)], "no_visor")) return "This helmet takes no visor.";
  }
  return id == "tint" && Is(view, "visor", 0) ? "Needs a visor." : nullptr;
}
bool Absent(const Json& view, const Json& setting) {
  const std::string id = Text(setting, "id");
  return (id == "head_kind" && Is(view, "gender", 1)) || (id == "head" && Is(view, "head_kind", 1));
}
bool Offered(const Json& view, const Json& option) {
  const std::string gender = Text(At(option, "when"), "gender");
  return gender.empty() || (gender == "Female") == Is(view, "gender", 1);
}

const char* Letter(int grade) {
  static const char* const kLetters[] = {"A+", "A", "A-", "B+", "B", "B-", "C+", "C", "C-", "D+", "D", "D-", "F"};
  return kLetters[std::clamp(int(std::floor((1 - double(grade) / 100) * 13)), 0, 12)];
}

}  // namespace nhl::eashl_rules
