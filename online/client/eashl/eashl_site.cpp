#include "online/client/eashl/eashl_site.h"

#include <chrono>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>

#include "online/client/eashl/pro_sync.h"
#include "online/client/profile/account.h"

namespace nhl::eashl_site {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Job {
  int ticket = 0;
  std::string what;
  Json body;
};

std::mutex g_mutex;
std::condition_variable g_wake;
std::shared_ptr<const Site> g_site = std::make_shared<Site>();
std::optional<Job> g_job;
std::map<int, Result> g_results;
int g_busy = 0, g_next_ticket = 1;
View g_view = View::kPlayers;
std::string g_which;
bool g_fresh = false;
Clock::time_point g_looked{};
std::string g_player;  // whose answers the Site holds

std::unordered_map<std::string, std::string> t_said;  // worker: the last answer of each question

void Publish(const std::function<void(Site&)>& change) {
  auto next = std::make_shared<Site>(*Get());
  change(*next);
  std::lock_guard lock(g_mutex);
  g_site = std::move(next);
}

std::string Escaped(const std::string& s) {
  std::string out;
  for (const unsigned char c : s) {
    if (std::isalnum(c)) {
      out += char(c);
    } else {
      char hex[4];
      std::snprintf(hex, sizeof(hex), "%%%02X", c);
      out += hex;
    }
  }
  return out;
}

// Asks for `path` and puts a new answer in `field`. The status, 0 without one.
uint32_t Refresh(Json Site::*field, const std::string& path, const std::string& body = "") {
  const account::Answer a = account::Ask(path, body);
  if (a.status != 200) return a.status;
  std::string& said = t_said[path];
  if (said == a.text && !((*Get()).*field).is_null()) return 200;
  Json j = Json::parse(a.text, nullptr, false);
  if (!j.is_object()) return 0;
  said = a.text;
  Publish([&](Site& s) { s.*field = std::move(j); });
  return 200;
}

void RefreshAll(View view, const std::string& which) {
  if (const std::string player = account::Username(); player != g_player) {
    g_player = player;
    t_said.clear();
    Publish([](Site& s) { s.pro = s.mine = s.tracker = nullptr; });
  }
  uint32_t worst = 200;
  const auto note = [&](uint32_t status) { if (status != 200) worst = status; };
  if (view == View::kPro || view == View::kTracker) {
    if (Get()->catalog.is_null()) note(Refresh(&Site::catalog, "/api/eashl/catalog"));
  }
  if (view == View::kPro) note(Refresh(&Site::pro, "/api/eashl/pro", "{}"));
  if (view == View::kTracker) note(Refresh(&Site::tracker, "/api/eashl/tracker", "{}"));
  if (view == View::kClub || view == View::kOneClub) note(Refresh(&Site::mine, "/api/eashl/mine", "{}"));
  if (view == View::kPlayers) note(Refresh(&Site::players, "/api/eashl/players?" + which));
  if (view == View::kClubs) note(which.empty() ? Refresh(&Site::standings, "/api/eashl") : Refresh(&Site::found, "/api/eashl/clubs/" + Escaped(which)));
  if (view == View::kOneClub) {
    const uint32_t status = Refresh(&Site::club, "/api/eashl/club/" + Escaped(which));
    if (status == 404) Publish([](Site& s) { s.club = Json::object(); });
    else note(status);
  }
  const std::string trouble = worst == 200 ? "" : worst == 401 ? "Sign in again in the RinkSide launcher." : worst == 503 ? "EASHL isn't available right now." : "Can't reach the server. Trying again in a moment.";
  if (Get()->trouble != trouble) Publish([&](Site& s) { s.trouble = trouble; });
}

std::chrono::milliseconds Every(View v) { return v == View::kPro ? 8000ms : v == View::kClub || v == View::kOneClub ? 10000ms : 60000ms; }

Result Run(const Job& job) {
  const account::Answer a = account::Ask("/api/eashl/" + job.what, job.body.dump());
  Json j = Json::parse(a.text, nullptr, false);
  if (a.status == 200 && j.is_object()) {
    const bool build = job.what == "build";
    t_said.erase(build ? "/api/eashl/pro" : "/api/eashl/mine");
    Publish([&](Site& s) { (build ? s.pro : s.mine) = std::move(j); });
    if (build) pro_sync::Soon();
    return {true, ""};
  }
  Result r;
  r.error = Text(j, "error");
  if (a.status == 0 || a.status >= 500) r.error = "No answer from the server. What you see here is what it has.";
  else if (a.status == 429) r.error = "That was a lot at once. Wait a few seconds.";
  else if (r.error.empty()) r.error = "That didn't work. Try again.";
  return r;
}

void Worker() {
  auto next = Clock::now();
  for (;;) {
    std::optional<Job> job;
    View view;
    std::string which;
    {
      std::unique_lock lock(g_mutex);
      const auto looked = [] { return Clock::now() - g_looked < 1s; };
      while (!g_job && !(looked() && (g_fresh || Clock::now() >= next))) g_wake.wait_for(lock, 250ms);
      job.swap(g_job);
      view = g_view, which = g_which;
      g_fresh = false;
    }
    std::optional<Result> r;
    if (job) r = Run(*job);
    // A change that went through brought what there is now.
    if (!r || !r->ok || view == View::kOneClub) RefreshAll(view, which);
    if (r) {
      std::lock_guard lock(g_mutex);
      g_results[job->ticket] = std::move(*r);
      g_busy = 0;
    }
    next = Clock::now() + Every(view);
  }
}

void Start() {
  static std::once_flag once;
  std::call_once(once, [] { std::thread(Worker).detach(); });
}
}  // namespace

void Look(View view, const std::string& which) {
  Start();
  std::lock_guard lock(g_mutex);
  if (view != g_view || which != g_which || Clock::now() - g_looked > 1s) {
    // The last answer to another question isn't this one's.
    if (which != g_which && (view == View::kPlayers || view == View::kClubs || view == View::kOneClub)) {
      auto next = std::make_shared<Site>(*g_site);
      (view == View::kPlayers ? next->players : view == View::kClubs ? next->found : next->club) = nullptr;
      g_site = std::move(next);
    }
    g_view = view, g_which = which, g_fresh = true;
    g_wake.notify_one();
  }
  g_looked = Clock::now();
}

std::shared_ptr<const Site> Get() {
  std::lock_guard lock(g_mutex);
  return g_site;
}

int Do(const std::string& what, Json body) {
  Start();
  std::lock_guard lock(g_mutex);
  if (g_busy) return 0;
  g_busy = g_next_ticket++;
  g_job = Job{g_busy, what, std::move(body)};
  g_wake.notify_one();
  return g_busy;
}

bool Take(int ticket, Result* out) {
  std::lock_guard lock(g_mutex);
  const auto it = g_results.find(ticket);
  if (it == g_results.end()) return false;
  *out = std::move(it->second);
  g_results.erase(it);
  return true;
}

const Json& At(const Json& j, const char* key) {
  static const Json none;
  if (!j.is_object()) return none;
  const auto it = j.find(key);
  return it == j.end() ? none : *it;
}
int Int(const Json& j, const char* key, int fallback) {
  const Json& v = At(j, key);
  return v.is_number() ? int(v.get<double>()) : v.is_boolean() ? int(v.get<bool>()) : fallback;
}
std::string Text(const Json& j, const char* key) {
  const Json& v = At(j, key);
  return v.is_string() ? v.get<std::string>() : std::string();
}
const Json& List(const Json& j, const char* key) {
  static const Json none = Json::array();
  const Json& v = At(j, key);
  return v.is_array() ? v : none;
}

}  // namespace nhl::eashl_site
