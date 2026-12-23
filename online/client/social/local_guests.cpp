// Local guests: a second controller on the same PC plays in an online game on the account's own side, as an
// Xbox Live guest (documentation/online/client-online.md, "Local guests").
//
// The game has all of it: at Versus team select LEFT / RIGHT on a free controller asks for a guest, and the
// guest travels as attributes (iNumGuests, guest0...) of the one signed-in player, so neither the server nor
// the opponent sees another account. It only needs Xbox's sign-in screen to sign that controller in, which
// the SDK's stub never does. Here the screen "opens", signs the asking controller in and closes at once.

#include "online/client/network/live_imports.h"
#include "online/client/social/local_guests.h"
#include "shared/profile/profile.h"
#ifdef __APPLE__
#include <rex/kernel/object/notification_broadcaster.h>
#else
#include <rex/system/kernel_state.h>
#endif

namespace {

// Sign-in changed carries a mask of the users signed in (sub_82ED9B78 reads bit n for user n).
constexpr uint32_t kNotifyUi = 0x9, kNotifySigninChanged = 0xA;

// The controller CPreGame::LoginController is asking for, during that call; 0: another caller.
thread_local uint32_t t_asking = 0;

void Notify(uint32_t id, uint32_t data) {
#ifdef __APPLE__
  REX_RUNTIME()->GetNotificationBroadcaster().BroadcastNotification(id, data);
#else
  REX_KERNEL_STATE()->BroadcastNotification(id, data);
#endif
}

}  // namespace

// CPreGame::LoginController(this, controller): opens the sign-in screen before it returns.
REX_EXTERN(__imp__sub_83279D30);
extern "C" REX_FUNC(sub_83279D30) {
  t_asking = nhl::online::Enabled() ? ctx.r4.u32 : 0;
  __imp__sub_83279D30(ctx, base);
  t_asking = 0;
}

NHL_SERVICE_HOOK(__imp__XamShowSigninUI) {
  NHL_SDK(XamShowSigninUI);
  nhl::online::detail::TraceCaller("XamShowSigninUI", uint32_t(ctx.lr));
  if (!t_asking || t_asking > 3) return CallSdk();
  // CPreGame notes who is signed in when the screen opens and looks for the new guest when it closes
  // (sub_832C5908, sub_832D0600): without the opening it drops the closing.
  Notify(kNotifyUi, 1);
  nhl::profile::SignInGuest(t_asking);
  Notify(kNotifySigninChanged, nhl::profile::SignedInMask());
  Notify(kNotifyUi, 0);
  ctx.r3.u64 = 0;
}

void nhl::online::SignOutLocalGuests() {
  if (!nhl::profile::SignOutGuests()) return;
  REXLOG_INFO("[online] left the game: local guests signed out");
  Notify(kNotifySigninChanged, nhl::profile::SignedInMask());
}
