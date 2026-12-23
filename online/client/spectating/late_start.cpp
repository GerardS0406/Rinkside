// EVENT_START_GAME on a copy that joins a match in progress.
//
// The side-select screen answers it by leaving the game unless its player is ready ("The game timed
// out before you were ready", NHLSideSelectScreen::OnAdvance), and a joiner never is: the front end
// takes a joiner to the loading screen by itself (GoToMatch). Nearly always the event comes before
// that screen has its session and nobody hears it (130 of 132 rig joins). When the joiner's first
// packet reaches the relay before the relay knows it, the resend a second later brings the event
// after the screen: the copy left the game, the match load went on without one, and the game crashed
// (rig runs m1 and h2, 2026-12-21).
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"
#include "online/client/spectating/observer.h"

// The pre-game adaptor's match-start callback (r3 its listener): sends the event, then sets +276.
extern "C" REX_FUNC(__imp__sub_832C48B0);
extern "C" REX_FUNC(sub_832C48B0) {
  if (!nhl::observer::GoToMatch()) return __imp__sub_832C48B0(ctx, base);
  REX_STORE_U8(ctx.r3.u32 + 276, 1);
  REXLOG_INFO("[join] match start kept from the lobby screens");
}
