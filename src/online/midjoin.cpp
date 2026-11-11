// Joining a match in progress, the game's side (docs/mid-match-join.md).
//
// A player who takes a position watches the match as a spectator (src/online/observer*) until
// the relay, at a faceoff, makes their game's connection the player's in a free relay slot. From
// then on every copy must give the new slot a place in the merged input records on the same
// record, and the position's skater to its controller:
// - Players' copies. The comm's row for the relay slot (comm+0xC60) names the next game index,
//   so the slot's inputs reach the QueueManager handler. The handler drops what comes for a slot
//   that is not live, until its first real input: then the game's own "add a slot"
//   (sub_8313AA50: the slot's queue, QM+0x44 + 1) runs, the queue gets one blank record for each
//   earlier tick the other queues still hold (the merge pairs the queues' heads, so the first
//   input must sit as deep as its own tick's inputs do), and the input goes through.
// - Spectators' copies (the joiner's too) do the same in their feeder (observer_feed.cpp), where
//   a frame is a whole tick: FeedAdmit.
// - Every copy: the first staged record whose flag entry for the slot is valid gives the
//   position's lineup entry to the slot (sub_82C37508, type 5, the drop's own write) and runs the
//   setup's controller pass (sub_8313D6F0), which makes the owner's controller.
// - The joiner's copy, from the first relay tick that lists its slot (JoinerStart): it adds its
//   own slot (its input builder pushes to that queue), turns its own flags back on, and the
//   observer role lets its input driver and comm receive run (Playing). It still plays every
//   slot's input, its own too, from the relay's stream.
//
// Who joins where reaches every copy ahead of time. Today only the rig's way exists:
//   NHL_TEST_JOIN=<team>:<lineup entry>:<gamertag>   on every copy; the copy whose
//   NHL_PROFILE_NAME is the gamertag is the joiner
#include "src/online/midjoin.h"

#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>

#include <fmt/format.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"
#include "src/online/observer.h"
#include "src/online/probe.h"

REX_EXTERN(__imp__sub_8313E540);
REX_EXTERN(__imp__sub_8360E7D8);

namespace {

constexpr uint32_t kGameData = 0x83BFE99C;     // u32: gd (+0x68 / +0x6C the lineups)
constexpr uint32_t kFacade = 0x83C175CC;       // u32: the 'OnlineGame' facade (+0x10 QueueManager)
constexpr uint32_t kInputSystem = 0x83D18BE8;  // u32: NHLInputSystem (+0x14: 12 x {u32 flags, u8 valid})
constexpr uint32_t kNhlLocal = 0x83D18BEC;     // u32: NhlLocal (+0x1C4 + 8 x slot: own-flag valid byte)
constexpr uint32_t kLocalSlot = 0x83D18BF1;    // u8
constexpr uint32_t kQmCount = 0x44, kQmQueues = 8, kQmSlots = 0x4C;
constexpr uint32_t kCommRows = 0xC60, kCommStarted = 3264;
constexpr uint32_t kEntry = 48, kLineup = 292, kRecord = 0xFC;

struct Join {
  bool set = false, self = false;
  uint32_t team = 0, entry = 0;
  std::string name;
};

const Join g_join = [] {
  Join j;
  const char* v = std::getenv("NHL_TEST_JOIN");
  unsigned team = 0, entry = 0;
  char name[17] = {};
  if (v && std::sscanf(v, "%u:%u:%16s", &team, &entry, name) == 3 && team < 2 && entry < 6) {
    j.set = true;
    j.team = team;
    j.entry = entry;
    j.name = name;
    const char* self = std::getenv("NHL_PROFILE_NAME");
    j.self = self && j.name == self;
  }
  return j;
}();

// Sim / game thread (one thread: the net pump runs on the sim thread).
uint32_t g_comm = 0;      // the multi comm (sub_83210B60's r3)
bool g_row_set = false;   // a player's copy: the comm row for the relay slot is ours
uint32_t g_row = 0;     // that row (the relay slot)
int32_t g_slot = -1;      // the new slot's game index, once it is live in this copy's merge
bool g_given = false;     // the lineup entry is the slot's
bool g_playing = false;   // the joiner's copy: in
int32_t g_frozen = -1;    // the joiner's copy: the feeder's live count until its own input comes
int32_t g_after_give = -1;  // stagings since the hand-over (the controller dump)
uint32_t g_seen_type = 0;  // the last message type logged for the slot that is not live

uint32_t Qm(uint8_t* base) {
  const uint32_t facade = REX_LOAD_U32(kFacade);
  return facade ? REX_LOAD_U32(facade + 0x10) : 0;
}

PPCContext Frame(PPCContext& ctx, uint8_t* base, uint32_t size = 0x200) {
  PPCContext c = ctx;
  c.r1.u64 = (ctx.r1.u32 - size) & ~0xFu;
  REX_STORE_U32(c.r1.u32, ctx.r1.u32);
  return c;
}

void AddSlot(PPCContext& ctx, uint8_t* base, uint32_t qm) {
  PPCContext c = Frame(ctx, base);
  c.r3.u64 = qm;
  sub_8313AA50(c, base);
}

// A slot queue's records waiting (a ring: +8 -> the read index, +0x18 the write index, +0x10 its size).
uint32_t Depth(uint8_t* base, uint32_t queue) {
  const uint32_t size = REX_LOAD_U32(queue + 0x10);
  const uint32_t read = REX_LOAD_U32(REX_LOAD_U32(queue + 8)), write = REX_LOAD_U32(queue + 0x18);
  return size ? (write + size - read) % size : 0;
}

// The position's lineup entry becomes the slot's, on the record every copy does it on.
void Give(PPCContext& ctx, uint8_t* base) {
  g_given = true;
  g_after_give = 0;
  const uint32_t gd = REX_LOAD_U32(kGameData);
  const uint32_t lineup = gd ? REX_LOAD_U32(gd + 0x68 + 4 * g_join.team) : 0;
  if (!lineup) return;
  // NHL_TEST_JOIN_REMOTE=1 (rig bisect): the joiner's copy holds its own entry in the remote form.
  static const bool remote_form = [] {
    const char* v = std::getenv("NHL_TEST_JOIN_REMOTE");
    return v && *v == '1';
  }();
  const bool own = uint32_t(g_slot) == REX_LOAD_U8(kLocalSlot) && !remote_form;
  // Another human's entry as this copy holds one (its settings and the bytes a copy keeps for
  // an entry that is not its own); an own entry for the joiner.
  uint32_t model = 0;
  for (uint32_t team = 0; team < 2 && !model; ++team) {
    const uint32_t l = REX_LOAD_U32(gd + 0x68 + 4 * team);
    for (uint32_t e = 0; l && e < 6; ++e) {
      const uint32_t code = REX_LOAD_U32(l + kEntry * e);
      if (code != 0xFFFFFFFF && (own || code != 0)) {
        model = l + kEntry * e;
        break;
      }
    }
  }
  PPCContext c = Frame(ctx, base, 0x400);
  const uint32_t buf = c.r1.u32 + 0x80, at = buf + kEntry * g_join.entry;
  std::memcpy(REX_RAW_ADDR(buf), REX_RAW_ADDR(lineup), kLineup);
  if (REX_LOAD_U32(at) != 0xFFFFFFFF)
    REXLOG_WARN("[midjoin] team {} entry {} had owner {:08X}", g_join.team, g_join.entry, REX_LOAD_U32(at));
  if (model) std::memcpy(REX_RAW_ADDR(at), REX_RAW_ADDR(model), kEntry);
  REX_STORE_U32(at, own ? 0 : uint32_t(g_slot + 1) << 8);
  std::memset(REX_RAW_ADDR(at + 4), 0, 17);
  std::memcpy(REX_RAW_ADDR(at + 4), g_join.name.data(), g_join.name.size());
  REX_STORE_U8(at + 0x1C, 1);
  if (own) REX_STORE_U8(at + 0x1D, 0);
  // +288: the team's entries with an owner (sub_82C362D8 keeps it).
  uint32_t owned = 0;
  for (uint32_t e = 0; e < 6; ++e) owned += REX_LOAD_U32(buf + kEntry * e) != 0xFFFFFFFF;
  REX_STORE_U8(buf + 288, uint8_t(owned));
  c.r3.u64 = gd;
  c.r4.u64 = g_join.team;
  c.r5.u64 = 5;
  c.r6.u64 = buf;
  c.r7.u64 = kLineup;
  sub_82C37508(c, base);
  // The joiner's local code's input flags (NHLInputSystem + 140, a u16 for code 0): flags 1 and 2
  // are set since its spectator setup, so the controller pass below would not bind its pad again
  // (sub_8360E9F0 binds on setting flag 1). Cleared, the pass sets them anew.
  if (own) {
    if (const uint32_t input = REX_LOAD_U32(kInputSystem)) {
      const uint16_t flags = REX_LOAD_U16(input + 140);
      REX_STORE_U16(input + 140, uint16_t(flags & ~3u));
      REXLOG_INFO("[midjoin] own input flags {:04X} -> {:04X}", flags, flags & ~3u);
    }
  }
  c = Frame(ctx, base, 0x400);
  sub_8313D6F0(c, base);
  // The joiner's own controller is the one its copy has had since its spectator setup: it holds
  // that time's pads, heading (+0x58) and +0x61, where the other copies make a fresh one for the
  // position (run 18: those fields differed, and the copies drifted 160 records later). Start it
  // as a fresh controller.
  if (own) {
    const uint32_t input = REX_LOAD_U32(kInputSystem);
    for (uint32_t k = input ? REX_LOAD_U32(input) : 0, n = 0; k && n < 16; k = REX_LOAD_U32(k + 4), ++n) {
      if (REX_LOAD_U32(k + 0x54) != 0) continue;
      std::memset(REX_RAW_ADDR(k + 0x14), 0, 0x40);  // current and previous pads
      REX_STORE_U32(k + 0x58, 0);                     // heading
      REX_STORE_U8(k + 0x61, 0);  // 1 (as on a player's own controller) drifted, run 27
      // The pad it reads (+0x10): a spectator's local controller keeps the constructor's 1, which no
      // user plays on; a player's reads the signed-in user's pad, 0 (run 22: the joiner's stick never
      // reached its sent input).
      REX_STORE_U32(k + 0x10, 0);
      REXLOG_INFO("[midjoin] own controller {:08X} reset as a fresh one", k);
    }
  }
  REXLOG_INFO("[midjoin] record {}: team {} entry {} is {}'s (slot {}{})", nhl::probe::StreamIndex(), g_join.team, g_join.entry, g_join.name, g_slot,
              own ? ", this copy" : "");
  nhl::midjoin::Dump(base, "given");
}

// The joined position's controller, whole, every 30 stagings after the hand-over (rig diagnosis).
void ControllerDump(uint8_t* base) {
  const uint32_t input = REX_LOAD_U32(kInputSystem);
  const uint32_t gd = REX_LOAD_U32(kGameData);
  const uint32_t lineup = gd ? REX_LOAD_U32(gd + 0x68 + 4 * g_join.team) : 0;
  if (!input || !lineup) return;
  const uint32_t code = REX_LOAD_U32(lineup + kEntry * g_join.entry);
  for (uint32_t c = REX_LOAD_U32(input), n = 0; c && n < 16; c = REX_LOAD_U32(c + 4), ++n) {
    if (REX_LOAD_U32(c + 0x54) != code && REX_LOAD_U32(c + 0x54) != 0) continue;  // and the local one
    std::string s;
    for (uint32_t at = 0; at < 0x100; ++at) s += fmt::format("{:02x}", REX_LOAD_U8(c + at));
    REXLOG_INFO("[midjoin] record {}: controller {:08X} for {:08X}: {}", nhl::probe::StreamIndex(), c, code, s);
  }
}

// In SYNCHING (rig diagnosis): what the frame-skip check sub_828A0360 tests, each staging. Its
// counter counts frames when the current game (*0x83BFE998) and *0x83B6DCFC are set, the object at
// *0x83B6DD60 answers its vfn 0x40 true, and every valid staged entry shows 0x200.
void SkipGateLog(PPCContext& ctx, uint8_t* base) {
  const uint32_t input = REX_LOAD_U32(kInputSystem);
  const uint32_t game = REX_LOAD_U32(0x83BFE998), dcfc = REX_LOAD_U32(0x83B6DCFC), obj = REX_LOAD_U32(0x83B6DD60);
  uint32_t answer = 0xFF;
  if (obj) {
    PPCContext c = Frame(ctx, base);
    c.r3.u64 = obj;
    const uint32_t fn = REX_LOAD_U32(REX_LOAD_U32(obj) + 0x40);
    {
      PPCContext& ctx = c;
      REX_CALL_INDIRECT_FUNC(fn);
    }
    answer = c.r3.u32 & 0xFF;
  }
  std::string flags;
  for (uint32_t i = 0; input && i < 4; ++i)
    flags += fmt::format(" {}:{:08X}/{}", i, REX_LOAD_U32(input + 0x14 + 8 * i), REX_LOAD_U8(input + 0x14 + 8 * i + 4));
  const uint32_t local = REX_LOAD_U32(kNhlLocal), own = REX_LOAD_U8(kLocalSlot);
  REXLOG_INFO("[midjoin] skip gate: game {:08X} dcfc {:08X} vfn40 {} staged{} own {} local {:08X}/{}", game, dcfc, answer,
              flags, own, local ? REX_LOAD_U32(local + 0x1C0 + 8 * own) : 0, local ? REX_LOAD_U8(local + 0x1C4 + 8 * own) : 0);
}

}  // namespace

namespace nhl::midjoin {

bool Playing() { return g_playing; }
uint32_t Comm() { return g_comm; }

void BeforeReceive(uint8_t* base, uint32_t comm) {
  g_comm = comm;
  if (!g_join.set || nhl::observer::On() || !REX_LOAD_U8(comm + kCommStarted)) return;
  if (g_row_set) {
    // DirtySDK's input queue (comm+12) reads a round's entries for the indices below its player
    // count (+1500) only, and gives kind 5 for one the round's roster does not name (+6799: it
    // goes by roster versions). The joiner's index is past the count the match began with.
    const uint32_t dist = REX_LOAD_U32(comm + 12);
    if (dist && REX_LOAD_U8(dist + 6799) && REX_LOAD_U32(dist + 1500) <= g_row) {
      REXLOG_INFO("[midjoin] input queue: {} players, was {}", g_row + 1, REX_LOAD_U32(dist + 1500));
      REX_STORE_U32(dist + 1500, g_row + 1);
    }
    return;
  }
  const uint32_t qm = Qm(base);
  if (!qm) return;
  // The relay gives the joiner its lowest free slot, which is the comm's lowest unused row.
  for (uint32_t i = 0; i < 12; ++i) {
    if (REX_LOAD_U8(comm + kCommRows + 8 * i + 4)) continue;
    const uint32_t index = REX_LOAD_U32(qm + kQmCount);
    REX_STORE_U32(comm + kCommRows + 8 * i, index);
    REX_STORE_U8(comm + kCommRows + 8 * i + 4, 1);
    g_row_set = true;
    g_row = i;
    REXLOG_INFO("[midjoin] relay slot {} will be game index {}", i, index);
    return;
  }
}

uint32_t FeedCount(uint32_t qm_count) { return g_frozen >= 0 ? uint32_t(g_frozen) : qm_count; }

void JoinerStart(PPCContext& ctx, uint8_t* base) {
  if (!g_join.self || g_playing) return;
  const uint32_t qm = Qm(base), local = REX_LOAD_U32(kNhlLocal);
  if (!qm || !local) return;
  const uint32_t count = REX_LOAD_U32(qm + kQmCount), slot = REX_LOAD_U8(kLocalSlot);
  if (slot != count) {
    REXLOG_ERROR("[midjoin] this copy's slot {} is not the next slot {}: not joining", slot, count);
    return;
  }
  g_frozen = int32_t(count);
  AddSlot(ctx, base, qm);
  REX_STORE_U8(local + 0x1C4 + 8 * slot, 1);
  g_playing = true;
  REXLOG_INFO("[midjoin] this copy plays slot {} from here: its inputs go out", slot);
}

int32_t FeedAdmit(PPCContext& ctx, uint8_t* base, uint8_t relay_slot) {
  if (!g_join.set || g_slot >= 0) return -1;
  const uint32_t qm = Qm(base);
  if (!qm) return -1;
  uint32_t index = REX_LOAD_U32(qm + kQmCount);
  if (g_playing) {
    index = uint32_t(g_frozen);
    g_frozen = -1;
  } else {
    AddSlot(ctx, base, qm);
  }
  g_slot = int32_t(index);
  REXLOG_INFO("[midjoin] relay slot {} is game index {} from this tick", relay_slot, index);
  return g_slot;
}

void Reset() {
  g_row_set = g_given = g_playing = false;
  g_slot = g_frozen = -1;
}

}  // namespace nhl::midjoin

// The QueueManager's input handler (r3 QM, r4 message {type, length, bytes}, r5 slot).
extern "C" REX_FUNC(sub_8313E540) {
  const uint32_t qm = ctx.r3.u32, msg = ctx.r4.u32, slot = ctx.r5.u32;
  const uint32_t type = REX_LOAD_U32(msg);
  if (!g_join.set || (type != 3 && type != 4 && type != 6)) return __imp__sub_8313E540(ctx, base);
  // The joiner's copy, once in: its merge is its feeder's (the relay's stream). Its own receive runs
  // only for the link and its own consumed count; its rows include its old spectator row (game
  // index -1, which the handler would index with). A spectator that has not joined: stock (run 11;
  // dropping these made it drift at its live join, runs 8 and 9).
  if (g_playing) return;
  const uint32_t count = REX_LOAD_U32(qm + kQmCount);
  if (slot < count || slot >= 12) return __imp__sub_8313E540(ctx, base);
  if (nhl::observer::On()) return;  // a spectator admits a slot in its feeder (FeedAdmit)
  if (g_seen_type != type) {
    g_seen_type = type;
    REXLOG_INFO("[midjoin] slot {} (not live): message type {} ({} bytes)", slot, type, REX_LOAD_U32(msg + 4));
  }
  // Not live yet: nothing but its first real input, which makes it live.
  if (type == 6 || slot != count || REX_LOAD_U32(msg + 4) <= 1 || REX_LOAD_U32(qm + 4) == 1 || !g_comm) return;

  // The other queues' records from earlier ticks. This tick's are in already for the live slots
  // whose relay slot comes before the new one's (the receive walks the relay slots in order).
  uint32_t row_new = 12, row_ref = 12, ref = 12;
  // The reference is another player's queue: this copy's own fills on its own clock (its input
  // builder), not one record per relay round.
  const uint32_t own = REX_LOAD_U8(kLocalSlot);
  for (uint32_t g = 0; g < count && ref == 12; ++g)
    if (g != own && int32_t(REX_LOAD_U32(qm + kQmSlots + 4 * g)) != -1) ref = g;
  for (uint32_t i = 0; i < 12; ++i) {
    if (!REX_LOAD_U8(g_comm + kCommRows + 8 * i + 4)) continue;
    const uint32_t index = REX_LOAD_U32(g_comm + kCommRows + 8 * i);
    if (index == slot) row_new = i;
    if (index == ref) row_ref = i;
  }
  const uint32_t ref_queue = ref < 12 ? REX_LOAD_U32(qm + kQmQueues + 4 * ref) : 0;
  uint32_t blanks = ref_queue ? Depth(base, ref_queue) : 0;
  if (row_ref < row_new && blanks) --blanks;

  AddSlot(ctx, base, qm);
  const uint32_t queue = REX_LOAD_U32(qm + kQmQueues + 4 * slot);
  if (!queue) {
    REXLOG_ERROR("[midjoin] no queue for slot {}", slot);
    return;
  }
  for (uint32_t i = 0; i < blanks; ++i) {
    PPCContext c = Frame(ctx, base, 0x200);
    const uint32_t record = c.r1.u32 + 0x80;
    std::memset(REX_RAW_ADDR(record), 0, kRecord);
    REX_STORE_U8(record, 0xFC);
    REX_STORE_U8(record + 3, 2);
    REX_STORE_U8(record + 4, uint8_t(slot));
    c.r3.u64 = queue;
    c.r4.u64 = record;
    sub_8360B320(c, base);  // the queue's push (its vtable +0x14)
  }
  g_slot = int32_t(slot);
  REXLOG_INFO("[midjoin] slot {} is live: {} blank records before its first input (relay rows {} / {})", slot, blanks,
              row_new, row_ref);
  if (ref_queue)
    REXLOG_INFO("[midjoin] reference queue (slot {}): {}", ref, [&] {
      std::string s;
      for (uint32_t at = 0; at < 0x20; at += 4) s += fmt::format(" {:08X}", REX_LOAD_U32(ref_queue + at));
      return s + fmt::format(" read {}", REX_LOAD_U32(REX_LOAD_U32(ref_queue + 8)));
    }());
  __imp__sub_8313E540(ctx, base);
}

// Staging: the next record's flags and pads go to the input system.
extern "C" REX_FUNC(sub_8360E7D8) {
  __imp__sub_8360E7D8(ctx, base);
  if (g_join.set && (g_slot >= 0 || g_row_set) && REX_LOAD_U32(0x83C1D220) == 2) SkipGateLog(ctx, base);
  if (g_given && g_after_give >= 0 && ++g_after_give % 600 == 0) ControllerDump(base);
  if (!g_join.set || g_given || g_slot < 0) return;
  const uint32_t input = REX_LOAD_U32(kInputSystem);
  if (input && REX_LOAD_U8(input + 0x14 + 8 * uint32_t(g_slot) + 4)) Give(ctx, base);
}
