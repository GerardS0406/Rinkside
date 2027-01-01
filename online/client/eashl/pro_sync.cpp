// EASHL: keeps the profile's created player and the server's active builds the same (documentation/servers/eashl-pro.md).
//
// The profile holds a record and a block of boosts for each position. In the menus they are read once a second. When they changed since the
// last sync they go to the server (POST /api/eashl/sync), else the game asks every 30 s whether the server has something newer. The answer
// holds only the bytes the game is to write. All of it happens on the menus' thread, the one the game's own editor writes them on; only
// the request has a thread of its own.
#include "online/client/eashl/pro_sync.h"

#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <fstream>
#include <json.hpp>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"

#include "online/client/match/session_state.h"
#include "online/client/profile/account.h"
#include "online/client/social/chat.h"
#include "shared/runtime/guest_memory.h"

REX_EXTERN(sub_82959F60);
REX_EXTERN(sub_826EC6D8);

namespace {
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr uint32_t kProfile = 0x83BC8564;          // u32: the signed-in user's profile
constexpr uint32_t kHasPro = 35392;                // its byte: it has a created player
constexpr uint32_t kRecords = 0x10000 - 30072 + 4;  // his records online, one per position; the ones offline are at +8
constexpr uint32_t kOffline = 8;
constexpr uint32_t kRecord = 604, kPlayer = 568;   // a record; the part of it both copies share
constexpr uint32_t kBoosts = 0x10000 - 15708, kBoostBlock = 344;
constexpr uint32_t kItems = 27;                    // the block's boosts; -1 is an empty place
constexpr uint32_t kSkaterPack = 108, kGoaliePack = 112;  // then its boost pack, a place for each kind of player; -1 is none
constexpr uint32_t kSkaterSums = 116, kGoalieSums = 248;  // then what they add to each rating
constexpr std::array<uint32_t, 5> kSlots = {0, 1, 2, 3, 5};  // C, LW, RW, D, G; 4 is right defense, which plays with 3
constexpr uint32_t kGoalie = 5;

// The shop's boosts, 32 bytes each: u32 rating, tier, amount, …
constexpr uint32_t kSkaterItems = 0x83A0BA28, kGoalieItems = 0x83A08E38;
constexpr int32_t kFirstGoalieItem = 72, kEndItems = 123;
constexpr int32_t kFirstPack = 150, kFirstGoaliePack = 160, kEndPacks = 163;

// ION_SaveLoad.ProgressSaveFlow (sub_826EDDC8): the message it sends. The save group is the profile's.
constexpr uint32_t kSaves = 0x83D940B0, kSaveMessage = 0x8217F420, kProgressSave = 0x10AD0005;

constexpr auto kLook = 1s, kAsk = 30s, kAfterFailure = 60s;

struct Known {
  int64_t rev = 0;      // the server's builds the game last had
  uint32_t local = 0;   // the hash of the game's right after
  uint32_t before = 0;  // and before the server's were written: what a profile that wasn't saved goes back to
  bool packs = true;    // the server has been told of the boost packs here; a game before 0.43.0 took them off and never did
};

struct Answer {
  std::string account;
  uint32_t local = 0;  // the builds the question was about
  uint32_t status = 0;
  Json body;
};

std::mutex g_mutex;
std::optional<Answer> g_answer;
std::filesystem::path g_file;
std::atomic<bool> g_soon{false}, g_editing{false};

uint32_t Hash(uint32_t h, const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
  return h;
}

uint32_t Local(uint8_t* base, uint32_t profile) {
  uint32_t h = 2166136261u;
  for (const uint32_t slot : kSlots) {
    h = Hash(h, REX_RAW_ADDR(profile + kRecords + kRecord * slot), kRecord);
    h = Hash(h, REX_RAW_ADDR(profile + kBoosts + kBoostBlock * slot), kSkaterSums);  // the boosts and the packs
  }
  return h;
}

Known Load(const std::string& account) {
  std::ifstream f(g_file);
  const Json j = Json::parse(f, nullptr, false);
  const auto it = j.is_object() ? j.find(account) : j.end();
  if (!j.is_object() || it == j.end() || !it->is_object()) return {};
  return {it->value("rev", int64_t(0)), it->value("local", 0u), it->value("before", 0u), it->value("packs", false)};
}

void Keep(const std::string& account, const Known& k) {
  Json j;
  if (std::ifstream f(g_file); f) j = Json::parse(f, nullptr, false);
  if (!j.is_object()) j = Json::object();
  j[account] = {{"rev", k.rev}, {"local", k.local}, {"before", k.before}, {"packs", true}};
  std::ofstream(g_file, std::ios::trunc) << j.dump(1);
}

uint32_t PackPlace(uint32_t profile, uint32_t slot) { return profile + kBoosts + kBoostBlock * slot + (slot == kGoalie ? kGoaliePack : kSkaterPack); }

Json Builds(uint8_t* base, uint32_t profile, bool packs) {
  static constexpr char kHex[] = "0123456789abcdef";
  Json out = Json::object();
  for (const uint32_t slot : kSlots) {
    const uint8_t* record = REX_RAW_ADDR(profile + kRecords + kRecord * slot);
    std::string hex;
    for (uint32_t i = 0; i < kRecord; ++i) hex += {kHex[record[i] >> 4], kHex[record[i] & 15]};
    Json boosts = Json::array();
    for (uint32_t i = 0; i < kItems; ++i) boosts.push_back(int32_t(REX_LOAD_U32(profile + kBoosts + kBoostBlock * slot + 4 * i)));
    out[std::to_string(slot)] = {{"rec", std::move(hex)}, {"boosts", std::move(boosts)}};
    if (packs) out[std::to_string(slot)]["pack"] = int32_t(REX_LOAD_U32(PackPlace(profile, slot)));
  }
  return out;
}

// What a position's boosts add up to, as the shop keeps it beside them.
void AddUp(uint8_t* base, uint32_t profile, uint32_t slot) {
  const uint32_t block = profile + kBoosts + kBoostBlock * slot;
  for (uint32_t at = kSkaterSums; at < kBoostBlock; at += 4) REX_STORE_U32(block + at, 0);
  for (uint32_t i = 0; i < kItems; ++i) {
    const int32_t item = int32_t(REX_LOAD_U32(block + 4 * i));
    if (item < 0 || item >= kEndItems) continue;
    const bool goalie = item >= kFirstGoalieItem;
    const uint32_t row = goalie ? kGoalieItems + 32 * (item - kFirstGoalieItem) : kSkaterItems + 32 * item;
    const uint32_t sum = block + (goalie ? kGoalieSums : kSkaterSums) + 4 * REX_LOAD_U32(row);
    REX_STORE_U32(sum, REX_LOAD_U32(sum) + REX_LOAD_U32(row + 8));
  }
}

// The boosts of the build being played are a copy: read again. Then the profile is saved, as the game's editor does.
void Finish(PPCContext& from, uint8_t* base, uint32_t profile) {
  {
    rex::CallFrame call(from);
    call.ctx.r3.u64 = profile;
    call.ctx.r4.u64 = ~0ull;
    sub_82959F60(call.ctx, base);
  }
  static const uint32_t message = nhl::guest::GuestAlloc(32);
  const uint32_t saves = REX_LOAD_U32(kSaves), groups = saves ? REX_LOAD_U32(saves + 92) : 0;
  if (!message || !groups) return;
  uint32_t group = 0;
  {
    rex::CallFrame call(from);
    PPCContext& ctx = call.ctx;
    ctx.r3.u64 = groups;
    REX_CALL_INDIRECT_FUNC(REX_LOAD_U32(REX_LOAD_U32(groups) + 32));
    group = ctx.r3.u32;
  }
  const std::array<uint32_t, 8> words = {kSaveMessage, kProgressSave, saves, 0, group, ~0u, ~0u, ~0u};
  for (uint32_t i = 0; i < words.size(); ++i) REX_STORE_U32(message + 4 * i, words[i]);
  rex::CallFrame call(from);
  call.ctx.r3.u64 = message;
  sub_826EC6D8(call.ctx, base);
}

int Nibble(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

bool WriteBuild(uint8_t* base, uint32_t profile, uint32_t slot, const Json& build) {
  std::array<uint8_t, kRecord> record;
  uint8_t* mine = REX_RAW_ADDR(profile + kRecords + kRecord * slot);
  std::memcpy(record.data(), mine, kRecord);
  const Json pieces = build.value("rec", Json::array()), boosts = build.value("boosts", Json::array());
  for (const Json& piece : pieces) {
    if (!piece.is_array() || piece.size() != 2 || !piece[0].is_number_unsigned() || !piece[1].is_string()) return false;
    const std::string hex = piece[1];
    const size_t at = piece[0];
    if (hex.size() % 2 || at > kRecord || at + hex.size() / 2 > kRecord) return false;
    for (size_t i = 0; i < hex.size(); i += 2) {
      const int high = Nibble(hex[i]), low = Nibble(hex[i + 1]);
      if (high < 0 || low < 0) return false;
      record[at + i / 2] = uint8_t(high << 4 | low);
    }
  }
  if (boosts.size() != kItems) return false;
  for (const Json& b : boosts)
    if (!b.is_number_integer() || b < -1 || b >= kEndItems) return false;
  // A server from before the packs says nothing of them.
  const int32_t pack = build.value("pack", int32_t(REX_LOAD_U32(PackPlace(profile, slot))));
  if (pack != -1 && (pack < (slot == kGoalie ? kFirstGoaliePack : kFirstPack) || pack >= (slot == kGoalie ? kEndPacks : kFirstGoaliePack))) return false;
  std::memcpy(mine, record.data(), kRecord);
  std::memcpy(REX_RAW_ADDR(profile + kOffline + kRecord * slot), mine, kPlayer);
  for (uint32_t i = 0; i < kItems; ++i) REX_STORE_U32(profile + kBoosts + kBoostBlock * slot + 4 * i, uint32_t(boosts[i].get<int32_t>()));
  REX_STORE_U32(PackPlace(profile, slot), uint32_t(pack));
  AddUp(base, profile, slot);
  return true;
}

void Send(std::string account, uint32_t local, Json question) {
  std::thread([account = std::move(account), local, body = question.dump()] {
    const nhl::account::Answer a = nhl::account::Ask("/api/eashl/sync", body);
    Json j = Json::parse(a.text, nullptr, false);
    std::lock_guard lock(g_mutex);
    g_answer = Answer{account, local, a.status, j.is_object() ? std::move(j) : Json::object()};
  }).detach();
}

// In the menus, in no lobby: nobody else has been told of the builds this game will play with.
bool Free() { return !nhl::chat::InMatch() && !nhl::online::detail::MatchActive() && !nhl::chat::GameId(); }

void Step(PPCContext& ctx, uint8_t* base) {
  static Clock::time_point look{}, ask{}, retry{};
  static std::string account;
  static Known known;
  static uint32_t seen = 0;  // the builds as the last look found them
  static bool asking = false, whole = false;
  static bool started = false;  // synced since the game was started, or this account signed in

  const auto now = Clock::now();
  if (now < look) return;
  look = now + kLook;
  const uint32_t profile = REX_LOAD_U32(kProfile);
  if (!Free() || !profile || !REX_LOAD_U8(profile + kHasPro)) return;
  const std::string who = nhl::account::Username();
  if (who.empty()) return;
  if (who != account) {
    account = who;
    known = Load(account);
    ask = {};
    started = false;
  }

  const bool editing = g_editing.load(std::memory_order_relaxed);
  const uint32_t local = Local(base, profile);

  if (asking) {
    std::optional<Answer> a;
    {
      std::lock_guard lock(g_mutex);
      if (g_answer && editing) return;  // written once the editor, which has a copy of its own, is left
      a.swap(g_answer);
    }
    if (!a) return;
    asking = false;
    ask = now + kAsk;
    if (a->account != account) return;
    if (a->status != 200) {
      retry = now + kAfterFailure;
      REXLOG_INFO("[eashl] the builds were not synced ({})", a->status);
      return;
    }
    if (a->local != local) {  // changed while the server answered: about the new ones, then
      ask = {};
      return;
    }
    if (a->body.value("send", false)) {
      whole = true;
      ask = {};
      return;
    }
    const Json set = a->body.value("set", Json::object());
    Known next{a->body.value("rev", int64_t(0)), local, 0, true};
    if (!set.empty()) {
      for (const uint32_t slot : kSlots)
        if (const auto it = set.find(std::to_string(slot)); it != set.end() && !WriteBuild(base, profile, slot, *it))
          REXLOG_WARN("[eashl] the server's build for position {} can't be read", slot);
      Finish(ctx, base, profile);
      next.local = Local(base, profile);
      next.before = local;
      REXLOG_INFO("[eashl] took {} build(s) from the server (rev {})", set.size(), next.rev);
    }
    started = true;
    if (next.rev != known.rev || next.local != known.local) Keep(account, next);
    known = next;
    seen = next.local;
    return;
  }

  const bool still = local == seen;
  seen = local;
  const bool changed = whole || !known.rev || local != known.local;
  if (!still || now < retry || (now < ask && !changed && !g_soon.load(std::memory_order_relaxed))) return;
  g_soon = false;
  Json question;
  // A profile from before the last write (the game ended before it was saved) has nothing new: the server's again.
  if (!whole && known.before && local == known.before)
    question["seen"] = 0;
  else {
    question["seen"] = known.rev;
    if (changed) {
      question["builds"] = Builds(base, profile, known.packs);
      if (!started) question["start"] = true;  // a new profile's builds now mean its save was lost: the server's are played
    }
  }
  whole = false;
  asking = true;
  Send(account, local, std::move(question));
}
}  // namespace

void nhl::pro_sync::Initialize(const std::filesystem::path& user_data) { g_file = user_data / "eashl-pro.json"; }

void nhl::pro_sync::Soon() { g_soon = true; }

// The editor's screens (Hockey Shop, Edit Pro, Edit Attributes) share a background no other screen has.
void nhl::pro_sync::OnAssetOpen(std::string_view path) {
  std::string p(path);
  for (char& c : p) c = c == '/' ? '\\' : char(std::tolower(static_cast<unsigned char>(c)));
  if (p.find("\\game\\background\\") != std::string::npos) g_editing = p.find("\\nhlcreationzone.big") != std::string::npos;
}

void nhl::pro_sync::MenuStep(PPCContext& ctx, uint8_t* base) { Step(ctx, base); }
