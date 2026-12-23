// Native bridge and opt-in diagnostics for the favourite-team TV tile. See
// documentation/game/favorite-team-tile.md.
#include "shared/frontend/favorite_schedule.h"
#include "generated/default/nhllegacy_init.h"
#include "shared/frontend/modern_teams.h"
#include "offline/mods/mods.h"
#include <atomic>
#include <cstdlib>
#include <iterator>
#include <rex/hook.h>
#include <rex/logging.h>
#include <string>

namespace {
bool Trace() {
  static const bool enabled = [] {
    const char *p = std::getenv("NHL_FAVORITE_TILE_TRACE");
    return p && *p && *p != '0';
  }();
  return enabled;
}
thread_local unsigned provider_depth = 0;
thread_local int provider_favorite = -1;
thread_local uint32_t favorite_list = 0;
thread_local int favorite_count = -1;
thread_local bool favorite_getter_once = false;
// The clubs in the list being built (bit n: team n), and whether the last picker list had the roster's
// own Seattle and Vegas (teams 30 and 31, the 32-team roster).
thread_local uint32_t favorite_clubs = 0;
thread_local bool favorite_native = false;
int FrontendId(int index) {
  return index == 30   ? nhl::modern::kSeattle
         : index == 31 ? nhl::modern::kVegas
                       : index;
}
std::atomic<unsigned> events{0};
bool Record() {
  return Trace() && events.fetch_add(1, std::memory_order_relaxed) < 256;
}
// Strings are supplied by the original setter's caller, which also reads them
// as NUL-terminated guest strings. Bound diagnostics independently of their
// length.
std::string Text(uint8_t *base, uint32_t address, size_t limit) {
  std::string out;
  if (!address)
    return out;
  for (size_t i = 0; i < limit; ++i) {
    const auto c = REX_LOAD_U8(address + uint32_t(i));
    if (!c)
      break;
    out += c >= 32 && c < 127 ? char(c) : '?';
  }
  return out;
}
} // namespace

// ION_GameSetup registration -> sub_832EFDD0 -> provider vtable +0x28.
REX_HOOK_RAW(sub_82ACF1A8) {
  const uint32_t output = ctx.r4.u32;
  provider_favorite = -1;
  if (Record())
    REXLOG_INFO("[favorite-tile] provider enter lr={:08X} output={:08X}",
                uint32_t(ctx.lr), ctx.r4.u32);
  ++provider_depth;
  __imp__sub_82ACF1A8(ctx, base);
  --provider_depth;
  const auto game = nhl::schedule::Current(provider_favorite);
  if (!game || game->home < 0 || game->away < 0)
    return;
  if ((nhl::modern::Find(FrontendId(game->home)) &&
       !nhl::modern::ArtReady(FrontendId(game->home))) ||
      (nhl::modern::Find(FrontendId(game->away)) &&
       !nhl::modern::ArtReady(FrontendId(game->away))))
    return;
  // Side calls stay on the guest thread and use a separate register context.
  // Reserve an aligned frame; the temporary date is above the callee's stack.
  // sub_826EAEE0/8247F328 copy it into a refcounted AptValueString.
  rex::CallFrame call(ctx);
  call.ctx.r1.u32 -= 256;
  const uint32_t text = call.ctx.r1.u32 + 128;
  for (size_t i = 0; i < game->date.size(); ++i)
    REX_STORE_U8(text + uint32_t(i), uint8_t(game->date[i]));
  auto integer = [&](uint32_t key, int value) {
    call.ctx.r3.u32 = output;
    call.ctx.r4.u32 = key;
    call.ctx.r5.s32 = value;
    __imp__sub_826EB0E8(call.ctx, base);
  };
  integer(0x8234BA38, 0); // TYPE: regular season matchup
  integer(0x8203C05C, FrontendId(game->home));
  integer(0x8203CD54, FrontendId(game->away));
  call.ctx.r3.u32 = output;
  call.ctx.r4.u32 = 0x8203C6A8; // DATE
  call.ctx.r5.u32 = text;
  __imp__sub_826EB1D8(call.ctx, base);
  REXLOG_INFO(
      "[favorite-schedule] applied favorite={} home={} away={} date='{}'",
      game->favorite, game->home, game->away, game->date.data());
}
// Native profile's byte-valued setting getter. Slot 28 is proven by the
// provider's caller and by observing Anaheim=0 and Toronto=27 in separate
// menus.
REX_HOOK_RAW(sub_829F9E18) {
  const bool favorite = ctx.r4.u32 == 28;
  __imp__sub_829F9E18(ctx, base);
  if (favorite) {
    const int extra = nhl::schedule::ExtraFavorite();
    const int selected = extra >= 0 ? extra : ctx.r3.s32;
    nhl::schedule::Request(selected);
    if (provider_depth)
      provider_favorite = selected;
  }
  if (favorite && Record())
    REXLOG_INFO("[favorite-tile] profile favourite={}", ctx.r3.s32);
}
// Legacy schedule lookup: r3=favourite ID, r4=44-byte output record.
REX_HOOK_RAW(sub_82BAC198) {
  const uint32_t team = ctx.r3.u32, output = ctx.r4.u32;
  __imp__sub_82BAC198(ctx, base);
  if (provider_depth && Record()) {
    if (ctx.r3.u32 && output)
      REXLOG_INFO("[favorite-tile] legacy team={} record={:08X} "
                  "words={:08X},{},{},{},{},{},{},{},{},{},{}",
                  team, output, REX_LOAD_U32(output), REX_LOAD_U32(output + 4),
                  REX_LOAD_U32(output + 8), REX_LOAD_U32(output + 12),
                  REX_LOAD_U32(output + 16), REX_LOAD_U32(output + 20),
                  REX_LOAD_U32(output + 24), REX_LOAD_U32(output + 28),
                  REX_LOAD_U32(output + 32), REX_LOAD_U32(output + 36),
                  REX_LOAD_U32(output + 40));
    else
      REXLOG_INFO("[favorite-tile] legacy team={} no result", team);
  }
}
REX_HOOK_RAW(sub_826EB0E8) {
  if (provider_depth && Record())
    REXLOG_INFO("[favorite-tile] integer {}={}", Text(base, ctx.r4.u32, 48),
                ctx.r5.s32);
  __imp__sub_826EB0E8(ctx, base);
}
REX_HOOK_RAW(sub_826EB1D8) {
  if (provider_depth && Record())
    REXLOG_INFO("[favorite-tile] string {}='{}' source={:08X}",
                Text(base, ctx.r4.u32, 48), Text(base, ctx.r5.u32, 96),
                ctx.r5.u32);
  __imp__sub_826EB1D8(ctx, base);
}

// Verified live ASSET_ID setter caller: sub_82BDB1B0, lr=82BDB5CC.
// Only the frontend attribute provider sees virtual IDs. The original provider
// runs with a valid native team before its identity fields are replaced.
REX_HOOK_RAW(sub_82BDB1B0) {
  const auto *team = nhl::modern::Find(ctx.r4.s32);
  if (!team || !nhl::modern::ArtReady(team->id)) {
    if (team && team->id != 22)
      ctx.r4.u32 = 0;
    __imp__sub_82BDB1B0(ctx, base);
    return;
  }
  const uint32_t output = ctx.r6.u32;
  // Utah (a real team, Arizona's slot 22): a mod's own Utah wins (offline/mods/mods.h). A mod that brings
  // Utah's logo (t22.big) or a roster keeps its logo and names; a roster with its own colours for
  // team 22 keeps its colours. The launcher's packs bring neither, so they get the built-in Utah.
  bool identity = true, colours = true;
  if (team->id == 22) {
    identity = !nhl::mods::Provides("fe/ion/artassets/teamlogos/t22.big") &&
               !nhl::mods::Provides("db/nhlng.db");
    colours = !nhl::mods::RosterHasOwnColours(22);
    static std::atomic<bool> said{false};
    if (!said.exchange(true))
      REXLOG_INFO("[modern-team] Utah: {} logo and names, {} colours", identity ? "built-in" : "the mod's",
                  colours ? "built-in" : "the roster's");
    if (!identity && !colours) {
      __imp__sub_82BDB1B0(ctx, base);
      return;
    }
  }
  if (team->id != 22)
    ctx.r4.u32 = 0;
  __imp__sub_82BDB1B0(ctx, base);
  rex::CallFrame call(ctx);
  call.ctx.r1.u32 -= 256;
  REX_STORE_U32(call.ctx.r1.u32, ctx.r1.u32);
  if (identity) {
    call.ctx.r3.u32 = output;
    call.ctx.r4.u32 = 0x8203CE18; // ASSET_ID
    call.ctx.r5.u32 = team->art;
    __imp__sub_826EB0E8(call.ctx, base);
  }
  auto text = [&](uint32_t key, std::string_view value) {
    const uint32_t address = call.ctx.r1.u32 + 128;
    for (size_t i = 0; i < value.size(); ++i)
      REX_STORE_U8(address + uint32_t(i), uint8_t(value[i]));
    REX_STORE_U8(address + uint32_t(value.size()), 0);
    call.ctx.r3.u32 = output;
    call.ctx.r4.u32 = key;
    call.ctx.r5.u32 = address;
    __imp__sub_826EB1D8(call.ctx, base);
  };
  if (identity) {
    text(0x8203C384, team->full_name);
    text(0x8203AEC0, team->short_name);
    text(0x8203CEE8, team->abbreviation);
  }
  if (colours) {
    text(0x8203AC04, team->color);
    text(0x8203AF44, team->secondary);
  }
}

// ION_Team.GetIDs' list builder: r4 league, r5 filter, r6 sort column, r7 sort order, r8 the list.
// FILTER_FRANCHISE (14), SORT_NONE (0), NHL league (0). A read-only scan
// of all 579 game frontend BIGs found this filter only in the favorite picker.
// Other GetIDs calls and roster lists are untouched, but for the PWHL's league (16): the game's
// list is not its teams (128 entries that read as Anaheim; Play Now's team select names them
// itself, tools/content/pwhl_merge.py), so the list becomes its 12 teams (Hockey Ultimate Team's My Collection, tools/content/ui_patch.py
// HUT_PWHL_TAB, lists their jersey and logo cards).
constexpr uint32_t kPwhlLeague = 16;
// The 32 clubs in the picker's order (by city), as nhl::schedule::kClubs indices.
constexpr uint32_t kClubsByCity[] = {0,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16,
                                     17, 18, 19, 20, 21, 23, 24, 30, 25, 26, 27, 22, 28, 31, 29, 1};
constexpr uint32_t kPwhlTeams[] = {478, 479, 480, 481, 482, 483, 484, 485, 508, 486, 509, 487};
REX_HOOK_RAW(sub_82BD0FE0) {
  favorite_getter_once = false;
  const bool picker = ctx.r4.u32 == 0 && ctx.r5.u32 == 14 && ctx.r6.u32 == 0 &&
                      ctx.r7.u32 == 0 &&
                      nhl::modern::ArtReady(nhl::modern::kSeattle) &&
                      nhl::modern::ArtReady(nhl::modern::kVegas);
  const bool pwhl = ctx.r4.u32 == kPwhlLeague;
  const uint32_t filter = ctx.r5.u32;
  const uint32_t previous = favorite_list;
  const int previous_count = favorite_count;
  favorite_list = picker || pwhl ? ctx.r8.u32 : 0;
  favorite_count = 0;
  favorite_clubs = 0;
  __imp__sub_82BD0FE0(ctx, base);
  if (pwhl) {
    const int native = favorite_count;
    rex::CallFrame call(ctx);
    call.ctx.r1.u32 -= 0x70;
    call.ctx.r3.u32 = favorite_list;
    sub_826EB708(call.ctx, base);  // a new list
    for (uint32_t i = 0; i < std::size(kPwhlTeams); ++i) {
      call.ctx.r3.u32 = favorite_list;
      call.ctx.r4.u32 = i;
      call.ctx.r5.u32 = kPwhlTeams[i];
      __imp__sub_826EBA18(call.ctx, base);
    }
    static std::atomic<bool> said{false};
    if (!said.exchange(true))
      REXLOG_INFO("[pwhl] the PWHL's league lists its {} teams (filter {}, the game's list had {})",
                  std::size(kPwhlTeams), filter, native);
  }
  favorite_native = picker && (favorite_clubs >> 30) != 0;
  if (favorite_native) {
    // The 32-team roster: the game's list is by city and stops at 30 teams, so it has the roster's Seattle
    // and Vegas but not Washington and Winnipeg. Add the clubs it left out.
    rex::CallFrame call(ctx);
    call.ctx.r1.u32 -= 0x70;
    const int listed = favorite_count;
    const uint32_t clubs = favorite_clubs;
    int count = listed;
    for (const uint32_t team : kClubsByCity) {
      if (clubs >> team & 1) continue;
      call.ctx.r3.u32 = favorite_list;
      call.ctx.r4.u32 = uint32_t(count++);
      call.ctx.r5.u32 = team;
      __imp__sub_826EBA18(call.ctx, base);
    }
    REXLOG_INFO("[modern-team] favorite picker: the roster's {} clubs and the {} its list left out", listed,
                count - listed);
    favorite_getter_once = true;
  } else if (picker && favorite_count == 30) {
    rex::CallFrame call(ctx);
    call.ctx.r1.u32 -= 0x70;
    for (int i = 0; i < 2; ++i) {
      call.ctx.r3.u32 = favorite_list;
      call.ctx.r4.u32 = 30 + i;
      call.ctx.r5.u32 = i == 0 ? nhl::modern::kSeattle : nhl::modern::kVegas;
      __imp__sub_826EBA18(call.ctx, base);
    }
    REXLOG_INFO("[modern-team] added Seattle and Vegas to favorite picker (32 "
                "entries)");
    favorite_getter_once = true;
  }
  favorite_list = previous;
  favorite_count = previous_count;
}
// The league attribute provider (r4 league, r5 the attributes; ION_League.GetAllAttributes): the game has the
// CHL's name and logo for league 16, which is the PWHL's (tools/content/pwhl_merge.py). Its own art is
// leaguelogos*/l16 (the PWHL update's); Play Now's team select names it itself.
REX_HOOK_RAW(sub_82A70D30) {
  const bool pwhl = ctx.r4.u32 == kPwhlLeague;
  const uint32_t output = ctx.r5.u32;
  __imp__sub_82A70D30(ctx, base);
  if (!pwhl || !output)
    return;
  rex::CallFrame call(ctx);
  call.ctx.r1.u32 -= 256;
  REX_STORE_U32(call.ctx.r1.u32, ctx.r1.u32);
  call.ctx.r3.u32 = output;
  call.ctx.r4.u32 = 0x8203CE18;  // ASSET_ID
  call.ctx.r5.u32 = kPwhlLeague;
  __imp__sub_826EB0E8(call.ctx, base);
  constexpr char kName[] = "PWHL";
  const uint32_t name = call.ctx.r1.u32 + 128;
  for (size_t i = 0; i < sizeof(kName); ++i)
    REX_STORE_U8(name + uint32_t(i), uint8_t(kName[i]));
  call.ctx.r3.u32 = output;
  call.ctx.r4.u32 = 0x8200EDA4;  // NAME
  call.ctx.r5.u32 = name;
  __imp__sub_826EB1D8(call.ctx, base);
}
REX_HOOK_RAW(sub_826EBA18) {
  if (favorite_list && ctx.r3.u32 == favorite_list && ctx.r4.u32 < 128) {
    favorite_count = int(ctx.r4.u32) + 1;
    if (ctx.r5.u32 < 32) favorite_clubs |= 1u << ctx.r5.u32;
  }
  __imp__sub_826EBA18(ctx, base);
}

// ION_Profile.GetFavouriteTeamID: return a frontend-only virtual integer.
// All native profile/roster getters keep their original, valid team value.
REX_HOOK_RAW(sub_826F1948) {
  const int extra = nhl::schedule::ExtraFavorite();
  // The picker reads this immediately after its unique FILTER_FRANCHISE list.
  // Consume the scope once: Play Now, practice, rosters, and HUT also call this
  // API and must continue receiving a real roster team.
  const bool picker = favorite_getter_once;
  favorite_getter_once = false;
  const bool native = favorite_native;  // the list has teams 30 and 31, not the frontend-only IDs
  if (!picker || extra < 0 || (!native && !nhl::modern::ArtReady(FrontendId(extra)))) {
    __imp__sub_826F1948(ctx, base);
    return;
  }
  rex::CallFrame call(ctx);
  call.ctx.r1.u32 -= 0x70;
  call.ctx.r3.u32 = native ? uint32_t(extra) : uint32_t(FrontendId(extra));
  sub_82478EB8(call.ctx, base);
  ctx.r3 = call.ctx.r3;
}
// Resolved favorite setter. Its original body also chooses Play Now defaults,
// so translate before entering it, rather than truncating the profile byte.
REX_HOOK_RAW(sub_82A7E588) {
  const int selected = ctx.r4.s32;
  const int extra = selected == nhl::modern::kSeattle ? 30
                    : selected == nhl::modern::kVegas ? 31
                                                      : -1;
  if (uint32_t(ctx.lr) == 0x826F19C8)
    nhl::schedule::SetExtraFavorite(extra);
  if (extra >= 0)
    ctx.r4.u32 = 0;
  nhl::schedule::Request(extra >= 0 ? extra : selected);
  __imp__sub_82A7E588(ctx, base);
  REXLOG_INFO("[modern-team] favorite selected={} host-extra={} native-safe={}",
              selected, extra, extra >= 0 ? 0 : selected);
}
