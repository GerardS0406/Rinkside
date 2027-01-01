// Coins for the HUT club from every other mode. The game already pays a few (10 to 15) for a whole match into a balance
// in the player's save, which Redeem Coins hands to the server; here a match pays about half of what a HUT game does, and
// the balance holds kMaxBalance instead of 2,500. The amounts and the reasons: documentation/servers/zamboni-hut.md.
//
// - Offline the game works the coins out at the Game Awards screen, by the result, the period length and the clock, and
//   pays only a match that was finished and played (the AFK rule of hut_coins.cpp).
// - Online the Blaze server decides (online/rust/crates/blazeserver/src/components/mode_coins.rs): it is told "played"
//   once the player has used the controller enough, and answers a match's report with "paid\t<coins>". The Game Awards
//   screen can be up before that, so it shows and pays what the match should give, and the answer corrects it.
//
// Transport: the chat's Blaze messaging (online/client/social/chat_hooks.cpp), type 'mcoi', one text line.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

struct PPCContext;

namespace nhl::mode_coins {

constexpr unsigned kType = 0x6D636F69;  // 'mcoi'

// From the scorebug's update (online/client/match/live_score.cpp): a match is on.
void Tick(PPCContext& ctx, uint8_t* base);
// From the network pump: in a Blaze game or not.
void SetGame(bool connected);
std::optional<std::string> TakeOutgoing();
void Received(uint8_t* base, std::string_view text);

}  // namespace nhl::mode_coins
