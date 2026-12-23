#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>
#include "generated/default/nhllegacy_init.h"


// --- HUT Seasons with fewer items ------------------------------------------------------
// The Online Seasons hubs add their items through sub_82C43360(menu, label, id, enabled):
// EASHL's (sub_831855A8) Play Game (0), Playoffs (1), Leaderboards (2) and Trophies (3); Hockey
// Ultimate Team's (sub_83185758) Play Game (0), Playoffs (1), My Team (2), Leaderboards (3)
// and Trophies (4). Both have Leaderboards: the server ranks the clubs by division
// (StatsComponent's ClubsSeasonalPlay and HUTSeasonalPlay folders). HUT leaves out Playoffs and
// Trophies, which the server has none of. The others keep their ids, which the menus'
// selection handlers go by.
namespace {
thread_local bool g_hut_seasons_menu = false;
}
REX_EXTERN(__imp__sub_83185758);
REX_EXTERN(__imp__sub_82C43360);
extern "C" REX_FUNC(sub_83185758) {
  g_hut_seasons_menu = true;
  __imp__sub_83185758(ctx, base);
  g_hut_seasons_menu = false;
}
extern "C" REX_FUNC(sub_82C43360) {
  const uint32_t id = ctx.r5.u32;
  if (g_hut_seasons_menu && id != 0 && id != 2 && id != 3) return;
  __imp__sub_82C43360(ctx, base);
}
