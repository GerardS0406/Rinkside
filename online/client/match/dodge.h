// Dodging: leaving a searched HUT game or ranked Versus game before the puck drops costs coins (HUT) or a ban from
// the ranked search. The Blaze server decides and punishes (online/rust/crates/blazeserver/src/components/dodge.rs);
// this side shows a card in the top right corner (online/client/ui/nhl_chat_overlay.cpp): what leaving costs while
// both are in the lobby (and, before that, what it will cost, while the player searches), then the coins taken or the time left of a ban. The server is told "seen" once the warning
// is drawn, and punishes nobody whose game did not say so (the Mac draws no such cards yet).
//
// Transport: the chat's Blaze messaging (online/client/social/chat_hooks.cpp), type 'dodg', one text line.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace nhl::dodge {

constexpr unsigned kType = 0x646F6467;  // 'dodg'

struct Card {
  std::string title, body;
};

// The card to draw this frame, if any (render thread).
std::optional<Card> Drawn();
// From the network pump: in a Blaze game or not.
void SetGame(bool connected);
std::optional<std::string> TakeOutgoing();
void Received(std::string_view text);

}  // namespace nhl::dodge
