# Spectate and Drop In: what a player gets

A match in progress can be watched by any number of players up to the server's cap (`max_observers_per_game`, 50), and
a Team Play match with an open position can be joined from the stands. [spectating.md](spectating.md) has the observer
role underneath, [mid-match-join.md](mid-match-join.md) the join.

## Ways in

| Where | What it offers |
|---|---|
| Launcher and website lobby lists (`launcher/app/ui/app.js`) | Join match (Team Play, open position) and Spectate (any match that can be watched). A private match asks for its password for both |
| F1 menu, Lobbies (`shared/renderer/core/nhl_overlay_lobbies.cpp`) | The same two |
| A Team Play Lobby room, A on a player in a match | Join Game Session, then "Drop In / Spectate / Cancel"; Spectate Game Session goes straight in |
| The game browser | The same question (`AskToWatch`, `spectate_ui_assets.inc`) |

The question reads the game's attributes: RSMID "1" and RSNOPEN above 0 give Drop In; a full match, or another mode, gives
Spectate / Cancel. Drop In opens the position chooser as soon as the match is up. Spectate does not.

`POST /api/spectate {gameId, password?}` (match server, `watch` in `handler.rs`) is the launcher's, the website's and F1's
Spectate. `GET /api/lobbies` marks a game that takes watchers with `join.watch`, from Blaze's
`observers::spectatable_for`.

The F1 menu closes by itself once the join or the watching has begun (`was_spectating_`, `nhl_overlay.cpp`), and stays closed
while the position chooser is up: the chooser is drawn over the menu, which held the controller, so no button did anything.

Every way in from outside the game ends in the game's own accepted invite, which waits while a menu screen animates in. A
match left during such an animation left that wait on for good, and no later Spectate, Join or friend's invite did anything.
The online zone's timer (`WithWatchRequests`, `spectate_ui_assets.inc`) ends a wait older than three seconds. Rigs leave one
on purpose with `NHL_TEST_STUCK_MENU=1`.

## While spectating

START (M on the keyboard) opens the spectator's menu, `online/client/ui/nhl_spectator_menu.cpp`: Resume, Camera, Followed
Player, Drop In (Team Play with an open position), Stop Spectating. RB / LB step through the cameras without it: broadcast,
follow puck, follow player, classic (the game's own Classic, id 3). BACK opens the position chooser directly.

A strip at the bottom of the screen says so and shows the buttons (`DrawStrip`), as the game's own icons for the controller in
use, Xbox or PlayStation (`DrawButtonIcon`, `nhl_join_chooser.cpp`; `NHL_BUTTON_ICONS` forces a set). It offers Drop In only
while a position is open, so never in Versus. It stays away until the match runs (`MatchRuns`): over the loading screens it
told a player who had pressed Join that they were spectating.

When the match ends, or its game closes, the spectator's copy has no end screens: it stood in the arena with "Please Wait".
It leaves by itself 8 s later (`LeaveEnded`, `observer_session.cpp`), as Stop Spectating does.

The game itself gets no pad then: `sub_8314DAE0` turns a spectator's local pad off (`NhlLocal` + 432). Dropping in turns it on
(`midjoin.cpp`) and so does the end of any spectating (`LocalPadOn`, `observer_session.cpp`). Without that the menus after the
match show but take no button.

### Stop Spectating

It must do what the pause menu's Exit does, in the same order, from play where no menu is open
(`WithSpectatingTag`, once a second while `st.leave`):

1. `enable3D(false)`: from the in-game UI zone (0) to the menus' (1). While zone 0 is current, `DisableNonInGameElements` sets
   `_skipeval` on the menu movies; quitting from there gives a black screen, since the main menu never runs.
2. Wait for `EA_ZONE.commonMainInit.bInZoneTransition` to end (about 1 s).
3. Hide the main menu if the switch opened it, else the pause menu stays up over the main menu.
4. `gEnableMenu(true)`, clear the screen stack, change to the blank screen, trace `RSgrid:quit`.
5. The host then calls `sub_829EEA90` from the match's next state (`sub_829EE838`): the session is left.
   The session goes only once the match report is answered, and with more than two humans in the match the game makes one
   only for a player whose own 0x40 bit is up. A spectator has none, so the hook marks the report as a quitter's (+723);
   without it they stayed in the game on the server and the next Spectate was refused. Blaze keeps no report of theirs.

If the script never answers, `LeaveRequested` leaves without it after 8 s.

## Names under the players

The label under a human's skater comes from a record picked by the human's id (lineup entry +0x1D). A spectator's lineups load
with none, so all humans shared a record and wore one skater's surname. `NumberHumans` (`midjoin_tags.cpp`) gives each their
position's id, + 6 for the away team, and the labels are gamertags as on the players' copies.

## From the launcher with the game closed

Spectate and Join start the game. The server keeps the request 180 s (`SPECTATE_TTL`); the game takes it as it starts and holds
it until its menus first come up (`MenusUp`, `spectate_remote.cpp`). Asked for on the title screen, the join gave up after 60 s.
Rig: `watch 3; unwatch 3; kill 3; ask 3; boot 3; seen 3`.

## Who can play

Only Team Play (`takes_joins`): RSOPEN, RSNOPEN and the seat claims all go through it. Versus and Ultimate Team have two players
and nobody else, on a game server or hosted by a player (`join_game` in `game_manager.rs`; harness `midmatch` and
`gameservers` try both).

## What can't be watched

- **Versus hosted by a player.** No relay carries it, so there is nothing to watch from. `join.watch` is false.
- **Ultimate Team and GM Connected.** Their teams are the owner's cards or the league's players, which a spectator's copy does
  not have (`observers::known_teams`): it would show another match. Blaze refuses the join (GAME_IN_PROGRESS).

## Versus

A 2-player game waits in its first setup state for the other player's type 1 message, before it asks the relay for the
lobby. For a spectator that message is part of what it would ask for, so it sat on the loading screen for good.
`observer.cpp` now asks as soon as the player list is built (`PostLobbyReady`), and hands over the type 1 message ahead of the
held match settings.

## The joiner's camera on the centre dot

The camera director keeps the local skater's index (+8) from when a camera is made. A joiner's controller can be bound a moment
later: it then holds -1, and `sub_83434428` puts right only an index above 0. Skater 0, a home wing in most lineups, kept looking
at centre ice until they left. `OwnSkater` (`observer_camera.cpp`) sets it and has the camera made again after 10 frames of
disagreement; it logs `camera: own skater -1 -> 0`. `NHL_TEST_CAMERA_RACE=1` makes it happen in a rig (`=2`: without the repair).

## Tests

- `otp_match.ps1 -Churn` steps `watch`, `cameras`, `dropin`, `unwatch`, `room <n> row|watch|full|drop` (`tools/e2e/rig/churn.ps1`), also with
  `-Versus` and `-ThreeOnThree`. `RINKSIDE_TEST_FULL=1` counts every match as full.
- `rinkside-blaze-harness midmatch` (12 players and watchers), `rinkside-match-harness conformance --only spectate`.
- `node tools/e2e/lobby_cards_test.mjs`: the buttons on the launcher's and website's cards.
