#pragma once

#include <cstdint>

namespace nhl::profile {

// Controllers 2-4 (user 1-3) as Xbox Live guests of the signed-in account: "<name>(<user>)" with the
// account's XUID and the guest number in bits 54-55. False when nobody is signed in or `user` is no guest slot.
bool SignInGuest(uint32_t user);
bool IsGuest(uint32_t user);
// Bit n: user n is signed in (the account is user 0).
uint32_t SignedInMask();
// Signs every guest out; false when there were none.
bool SignOutGuests();

// Call after XAM attaches the title and before the game can enumerate saves.
void BindContentUser();

}  // namespace nhl::profile
