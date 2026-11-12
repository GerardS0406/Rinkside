// Joining an EASHL match in progress, the game's side (docs/mid-match-join.md; midjoin.cpp).
#pragma once

#include <array>
#include <cstdint>
#include <string>

struct PPCContext;

namespace nhl::midjoin {

// Who takes which position next: the game attribute RSJOIN ("<team>:<lineup entry>:<gamertag>",
// Blaze's MidMatch; "" when nobody), from the network pump. The game thread takes it up between
// joins (a join under way finishes first); NHL_TEST_JOIN (rigs) overrides it.
void Announce(const std::string& rsjoin);
// The spectator feeder's pump: `live` once this copy plays within a second of the relay's
// newest tick at x1. The joiner's copy then tells the relay it is ready (SendJoinReady).
void OnFeed(uint8_t* base, bool live);
// The humans' positions now, "<team>:<lineup entry>:<gamertag>,..." (team 0 home; entries C, RW,
// LW, RD, LD, G as the side select lists them; tools/blazeserver/MidMatch.cs). Sent to the relay
// with each faceoff checkpoint (c1_capture.cpp), which passes it to Blaze.
std::string LineupText(uint8_t* base);

// The joiner's copy, once the relay made it a player: the observer role lets its input driver
// and comm receive run (observer.cpp), and its own flag tests are a player's.
bool Playing();
// A new match (StartMatch prep).
void Reset();
// The multi comm's receive is about to run (r3 the comm): a player's copy gives the relay slot
// the joiner will get its row.
void BeforeReceive(uint8_t* base, uint32_t comm);
uint32_t Comm();

// The spectator feeder (observer_feed.cpp).
// The slots its merge waits for, from the QueueManager's count.
uint32_t FeedCount(uint32_t qm_count);
// A relay tick lists a relay slot the feeder has no game index for: on the joiner's copy, its own.
void JoinerStart(PPCContext& ctx, uint8_t* base);
// The first input from such a slot: its game index (the slot is live from this tick), or -1.
int32_t FeedAdmit(PPCContext& ctx, uint8_t* base, uint8_t relay_slot);

// A spectator's choice of position (seat_request.cpp). Positions are indexed team * 6 + seat,
// seats G, LD, RD, LW, C, RW (tools/blazeserver/MidMatch.cs), team 0 home.
struct SeatView {
  enum State { kNone, kAsked, kHeld, kJoining, kRefused };
  std::array<bool, 12> open{};  // RSOPEN
  int asked = -1;               // the position this player asked for, -1 none
  State state = kNone;          // kHeld: Blaze holds it until the next faceoff (RSWAIT)
  int pick = -1;                // the position shown while the spectator chooses, -1 not choosing
};
// The spectator's pad while it chooses (observer_camera.cpp): BACK starts choosing or withdraws
// a request, LEFT/RIGHT change the position, A asks for it, B stops choosing.
enum class PickInput { kBack, kLeft, kRight, kConfirm, kCancel };
void PickButton(PickInput input);
// The game attributes RSOPEN, RSWAIT and RSJOIN, from the network pump (match_rules.cpp).
void OnSeats(const std::string& rsopen, const std::string& rswait, const std::string& rsjoin);
// Asks Blaze for position `index`, or withdraws the request (-1). False when nothing was sent.
bool AskSeat(int index);
SeatView Seats();
std::string SeatText(int index);  // 11 -> "H:RW"
void ResetSeats();

// NHL_MIDJOIN_PROBE=1: logs the slot, input, lineup and controller state (midjoin_probe.cpp).
void Dump(uint8_t* base, const char* why);
// FACEOFF enter (c1_capture.cpp): the dump, and the rig tests.
void OnFaceoff(PPCContext& ctx, uint8_t* base);

}  // namespace nhl::midjoin
