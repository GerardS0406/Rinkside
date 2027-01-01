# EASHL: My Pro and clubs outside the game

The EASHL page on the website, in the launcher and in the F1 menu: the leaderboard, the player's builds (My Pro), their club, their
Performance Tracker and every club. The builds live in the Blaze server's database; the game's profile holds a copy of the active ones.
Rust servers only. Hockey Ultimate Team's page works the same way: [zamboni-hut.md](zamboni-hut.md).

## Where is ...

| Concept or task | File and symbol |
|---|---|
| Every option, attribute, price, cap, boost and boost pack of My Pro | `tools/content/eashl-pro.json` (built into the Blaze server: `components/pro/catalog.rs`; the pages ask for it: `GET /api/eashl/catalog`) |
| The pictures | `online/matchserver/web/pro/`, made by `tools/content/eashl_pro_art.py` from the game's files |
| A build's bytes, what is allowed, the overall | `online/rust/crates/blazeserver/src/components/pro/build.rs` |
| Presets, the active one, revisions, tables | `components/pro/store.rs` |
| What the game brings and takes | server `components/pro/sync.rs`; game `online/client/eashl/pro_sync.cpp` |
| What the pages ask and change | `components/pro/web.rs` (builds), `components/clubs_web.rs` (clubs, tracker) |
| The website's page | `online/matchserver/web/eashl.html`: `eashl.js` (tabs), `eashl-board.js`, `eashl-pro.js` (state), `eashl-parts.js` (Hockey Shop, Edit Pro, Edit Attributes), `eashl-rules.js`, `eashl-club.js` |
| The launcher's tab | the same page in a frame ([../launcher-and-release.md](../launcher-and-release.md)) |
| The F1 menu's page | `shared/renderer/core/nhl_overlay_eashl*.cpp`; its requests `online/client/eashl/eashl_site.*`, `eashl_rules.*` (the C++ twin of `eashl-rules.js`: change both) |

## Builds and presets

- A position (C, LW, RW, D, G) has up to 12 builds, one of them active: the one the game plays with. Left and right defense are one build in
  the game (`sub_829619D0` and `sub_82959F60` read right defense's as left defense's).
- The game's rules hold on the server, whoever asks: 2,500 XP for each category, 65 to begin with, each player type's caps and prices, 3
  boosts on each piece of equipment that fit it, each boost once. Everything is unlocked, as in the game. A refusal is a 409 with the
  sentence to show.
- **Boost packs** (`packs` in the catalog, the shop's second tab): 13 ready-made sets of ratings, 4 for defensemen, 6 for forwards, 3 for goalies.
  A build has one or none (`pack`, -1). While it is on the game plays with the pack's ratings (`sub_8295D2E0`, goalies `sub_8295D390`; the table is at
  `0x8202BE90`, 33 bytes for each from item 150 on, shown 36 higher) and with none of the build's own attributes, player type caps or boosts. Those are kept and
  count again once it is off. The pages show the overall the build is played at, so the pack's. A new build from zero has none, a copy has the same.
- Be A Pro's shop has the packs too, but there each attribute is the higher of the pack's and the pro's own. Its pro is a player of its own,
  which isn't synced.
- The overall shown is the one the game's screens show: each rating with its boosts, up to the player type's cap (`sub_8295D2E0`, goalies
  `sub_8295D390`), then the formula. With a pack on it is the pack's ratings instead, with no boosts and no cap. The record's own
  overall (byte 130) is without the boosts, as the game adds them itself.
- Name, birthday, city, face and hair are one player's: changed once, for all builds (`shared`).
- `eashl_pros` has a `rev` that goes up with each change; each build has the one it last changed at. A page saves with the `rev` it was
  made on, and an older one is refused with nothing changed, so two open pages never undo each other. The F1 menu and the website then
  offer to keep the changes or take the new build.

## The sync with the game

The profile has a record of 604 bytes and a block of 27 boosts and a boost pack for each position (addresses: `pro_sync.cpp`). In the menus the game reads
them once a second. When they changed it sends all five, else it asks every 30 s, and at once after a change in the F1 menu. The answer
holds only the bytes the game is to write (`[[offset, hex], ...]`): what a byte nobody here knows means stays the game's business.

| Changed since the game last asked | What happens |
|---|---|
| in the game | the server takes it into the active build |
| on a page | the game writes it, reads its active boosts again (`sub_82959F60`) and saves the profile (`sub_826EC6D8`, the message of `ION_SaveLoad.ProgressSaveFlow`) |
| both, the same build | the page's stays active, the game's is kept beside it as "From the game", unless there was nothing in it |
| the game was closed before the profile was saved | the profile is as it was before the write (`before` in `<user data>/eashl-pro.json`): the server's again |
| the profile was lost or damaged | the game's first call says `start`; builds that are all a new profile's then don't count, the server's are played |
| a PC that never synced | the server's builds; the ones it had are kept beside them if there was anything in them |

- **When the game writes**: on the menus' own thread, never in a lobby or a match (the others were told of the build that plays), and never
  while its editor is open, which holds a copy of its own. The editor's three screens have a background of their own
  (`fe/ion/game/background/nhlcreationzone.big`); any other screen's background means it was left (`OnAssetOpen`).
- **Games before 0.43.0** took the packs off and say nothing of them: the server keeps the build's pack for them, and sends it when the
  updated game first asks (`packs` in `eashl-pro.json`).
- A server without this answers 404; the game tries again a minute later and leaves everything as it is.
- `[eashl]` in the game's log tells each build taken, `[EASHL]` in Blaze's log each change.

## Clubs and the tracker

- The clubs are the game's own (`components/clubs.rs`, tables `clubs`, `club_members`, `club_messages`): a club made on a page is made as the game
  makes one, and the game shows it the next time its EASHL menu is entered. A screen that is already open doesn't change by itself.
- Requests: `mine` (the club, or invitations and what was asked), `act` (`create`, `settings`, `join`, `ask`, `withdraw`, `accept`, `decline`, `let_in`,
  `turn_away`, `invite`, `uninvite`, `leave`, `remove`, `promote`, `demote`, `transfer`, `disband`) and `tracker`. The name can't be changed after
  creation. An owner who leaves hands the club to a manager, else to the longest member; the last one out ends it.
- The match server (`online/rust/crates/matchserver`) adds who is asking (the session's account, never the body), holds names to the word filter and
  takes 20 changes in 10 s from a player.

## Tests

| What | How |
|---|---|
| Rules, presets, both sides changing, a lost save, clubs, at the same moment too | `rinkside-blaze-harness eashlsite --match <rinkside-match> --blaze <rinkside-blaze> --out <dir>`: `eashlsite.json` |
| The page in headless Chrome, both themes, a phone's width | the same with `--hold 600`, then `node tools/e2e/eashl_page_test.mjs <run dir> <site>` |
| The launcher's tab | `node tools/e2e/launcher_eashl_test.mjs <rinkside.exe> <run dir> <site>` |
| The running game: both directions, the editor open, the F1 menu, a lost save | `tools/e2e/eashl_pro_sync.ps1 -Out <empty dir> -GameRoot <game> -PgBin <dir>` |
