# EASHL 3 on 3

A Team Play session made in the EASHL lobby with OTP Club Rules on can be made with **Format: 3 vs 3**: three
skaters and a goalie a side, 8 players at most, C, one D (left or right) and one wing (left or right), played outdoors with the
EASHL center ice.

## Live format changes

In a standard Club Rules lobby on the updated Rust Blaze server, the host opens Lobby setup
with Back / Select (F6 on keyboard) at Side Select. Move left or right, then apply or cancel.
Going to 3v3 returns all players to the middle, including ready players. Going to 5v5 preserves
the picks. Period length and other session settings stay as created. The board shows the format
and player count. A taken wing or defense position marks its counterpart unavailable in 3v3.

The screen patch in `online/client/lobby/coop_versus_assets.inc` listens for a change of the joined game's
Skaters value using the same native query as the position check. The screen clears a ready
player's position through the arbitrator before returning them to the middle. Session settings
are never driven by simulated direction presses. The server reserves room to expand a standard
8-player session. The browser and join checks still cap 3v3 at eight. Other server versions
do not expose the host control.

## Club matches

A club picks 5 vs 5 (the default), 3 vs 3 or **Arcade Threes** in its dressing room before it searches for a match. The match then
plays as a 3 on 3 lobby session does (the parts below), except for the rink: a club match stays in the normal EASHL
arena, as in 5 vs 5 (`three_on_three.cpp` `Outdoors`).

| Piece | Where |
|---|---|
| The Format choice in the dressing room, its lineup check (C, one D, one wing, G: 4 at most) and how the room's members share it | `tools/content/ui_patch.py`, [ui-scripts-and-assets.md](../re/ui-scripts-and-assets.md) |
| The room's format on each copy: numeric setting 101 of `ION_OnlineSession.SetClubMatchupSetting` / `GetClubMatchupSetting` | `online/client/lobby/club_format.cpp` (`sub_832F4870`, `sub_832F4808`) |
| The search (`sub_82EFCA60`, the club quick match) gets one more matchmaking rule, `Skaters` "3" or "3A"; a 5 vs 5 search has none, as older builds | `online/client/lobby/club_format.cpp` (`sub_82E7CA00`) |
| The server pairs clubs with the same format and replicates the chosen `Skaters` value | [blaze.md](../servers/blaze.md) |

Club practice and club challenges are always 5 vs 5. Logs: `[club-format] dressing room: 3 on 3`,
`[club-format] club search: 3 on 3`, then `[3v3] session: 3 skaters a side`. Rig: `tools/e2e/club_3v3.ps1`.

### Arcade Threes

In **EASHL Seasons → Play Game → Room Captain’s Options → Format**, select **Arcade Threes**.
The club uses its created pros and the existing three-skater lineup with a goalie. Unoccupied positions
use the usual club AI. Online, only a joined club game with mode 5 and `Skaters=3A` enables these rules.
The Team Play and Drop-In menus have no arcade setting. Deploy the client, server and rebuilt
menu and language pack together.

- The opening unit stays on the ice. Both teams use the game's no-line-change
  fatigue model, including faster energy recovery at low effort.
- Each period begins with a contested centre draw. At other restarts both teams line up on their own
  side of centre. The defender starts six metres back and the forwards start wide, 1.5 metres
  from the boards. The lineup waits one second for the camera with the clock stopped.
  Skaters start from rest and accelerate over their first strides.
  The conceding side gets the puck after a goal. Other stoppages transfer
  possession to the team opposite the last owner, with alternating restarts if there was no owner.
- Tripping, hooking, slashing and delay of game use the native delayed penalty shot.
  A touch by the offending team or any whistle ends the advantage and awards the pending shot.
  The fouled skater shoots, with the opposing centre as fallback for delay of game.
  Contact penalties, fights, offside and icing are disabled. No skater goes to the box.
- Skip the broadcast intro and pre-draw stories. Keep the on-ice celebration
  for at least five seconds unless skipped. Follow it with the skippable goal replay
  without a trip to the bench. Leave the arena announcer and rink sounds enabled.
  The commentary filter applies only to the match and leaves saved volumes intact.
- Offline and EASHL Arcade Threes start each period at 3:00 and count down in real time.
  The simulation uses 180 seconds per period and 30 ticks per second of live play.
  Both use High Impact (style 0 at match settings +348). The rink builder sets it
  before play and the rules reset reapplies it. The offline picker supplies the
  skill at +0. Club skill still comes from the session. Neither changes the profile.
  The club match keeps club scoring. Metal and Vulkan display one referee
  and preserve the saved crew preference.
- [Game Informer](https://gameinformer.com/games/nhl_18/b/playstation4/archive/2017/06/21/game-informer-nhl-18-preview.aspx)
  reports 75% of regulation size. RinkSide interprets this as the rectangular area and uses
  **170 × 75 ft** (51.816 × 22.86 m). The exact NHL 18 lengths are unconfirmed.
  The boards, goal line, net and goalie move 15 ft inward at each end.
  Both benches move five feet toward the ice and keep their original seat spacing.
- Threes uses three native ice textures. Slot 0 (`ice_lines_*`) holds the clean
  `shared/assets/branding/threes-ice.png` sheet, with 2,048 texels along its length.
  Sponsor panels sample this sheet using the same coordinates. Slot 1 (`centerlogo_*`)
  uses the transparent `threes-center.png` badge with a silver RinkSide emblem at
  1,024 × 1,024. The shader fills transparency with white, so the client fills the corners
  with the matching part of the sheet and filters the badge before compression.
  Slot 2 (`ice_cline_*`) continues the sheet’s centre stripe across the badge. Each
  texture has its own mipmaps. All three use `ColorFit::Projected` to normalize the
  compression axis and avoid halos on high-contrast edges at every zoom level.
  The ice mesh keeps the centre square intact when the rink narrows. Keep the plain
  dashers and ice changes out of the branding cache.
- [Operation Sports](https://www.operationsports.com/nhl-18s-threes-mode-fun-return-arcade-hockey/)
  describes the smaller sheet, simplified rules, shots and optional scoring variants in NHL 18.
  [EGM](https://egmnow.com/nhl-18-review/) describes possession after goals.
  This club format omits the coin toss, target scores and MoneyPucks.

The rink builder `83405FD0` updates board planes. The guest also caches half lengths and goal
lines in separate translation units at boot. `Resize` saves the original values for the match
and restores them when `8289F930` releases the settings or the next regular game builds its rink.
Rebuild the derived goal areas as well as the net anchor. A visible net alone does not move
the area where the game checks a scoring play.

Both the physics job at 8342CAE8 and the animation update at 83357F60 publish the
skater's position via 8358C8C8. Their pose roots hold world translation at +32
(r31 and r30 respectively). Correct horizontal translation there as well as on
the trajectory, before the former computes recovery speed and the latter restores
it from the animation cache at [r31+64]+1408. The other joints are local.
The same checks before AI0 and after the simulation pass handle ordinary skating.
They project both trajectory samples for the on-ice skaters onto the rounded
perimeter, allowing 78 cm at the sides and about 96 cm behind the net. They remove outward
velocity while retaining motion along the boards. The 0.50 m total stride limit
within 1.5 m of the wall still permits two successive recovery steps to move a player
a metre in 1/15 s. For this reason `BoardRelease` also bounds the component away
from the boards. Use the previous trajectory sample to get the normal and distance
from the rounded contact surface. At contact, permit 0.08 m of separation per
30 Hz tick. Increase that speed with distance using 0.014 m/tick², the acceleration
used on possession restarts. At 5 m from the wall a full stride is available.
Apply the same bound to position, velocity and the pending animation velocity
restore, even if the position needed no correction. This uses no host-side history.

The corner builder (8359E7F0),
movement limits (835CF688) and puck visibility test (83658D50) all read their own
half-length values. In particular, the board intersection and offscreen indicator
use 83D254D4, which must be 25.908 m while the short rink is loaded.
The current on-ice slots are at team +424.

The playback service also has its own pose for each player. Before 83619A68
queues a skinning job, match each live skater to the player table at 83C1D318.
On a release, keep the visual root between the two corrected trajectory samples
along the wall normal, with 2 cm of tolerance for interpolation. The rendering
pass only reads simulation state. Check the root, pelvis and shoulders against
the rink next. Translate all the world matrices together, preserving the stick, the
skating pose and the original playback data. This step matters even when every
simulation position is inside the boards.
Restore the stick contact flag at 83C902AD along with the original dimensions. The title
normally masks stick contact with the boards in 83412C40.

The follow presets handled by `8343B6D0` store the two end limits in feet.
The Threes camera stops 15 ft sooner in each direction. Its target stays unchanged
in the middle and the preset still controls the pan, angle and zoom. Test both ends
with `NHL_CAM_PROBE=1` and check the logged limits as the puck moves behind the nets.

The bench position helper `83582C90` supplies the seat to the initial placement
(`83591970`), live updates (`835A3020`) and animation (`8332F850`). In Arcade Threes,
move its returned X coordinate by the same side inset as the bench mesh. Keep the
backup goalie's offset and leave the non-seated roster entries alone. The venue uses
centimetres and the opposite axis convention. Preserve the first 35 ft on either side
of centre along the boards, then shorten the straight section up to the corner. This
keeps the end seats inside the glass partitions.

Use line zero at 833C25B8 even after a whistle. Skip the change decision at 83409958
before skaters head to the bench. For both teams the query at 83514D50 returns false.
This selects the native fixed-line branches in 83386B98 for energy loss (8350BD80)
and recovery (8350B960). The latter uses gNoLineChangeEnergyIncScale at 8350BCA4.
The user’s team settings stay intact.

At a possession restart, `833B7730` stores the release tick at draw +40.
Limit speed and displacement to zero during the hold and at release. For the
next second allow 0.014 m/tick more each tick. A period-opening faceoff
retains its normal skating path.

The match requests a native skip at `834D536C` for the introduction and
pre-draw stories. Unskipped goal reactions get at least 150 ticks. The two goal requests
to `834D3260` select script 16, which goes directly to replay. The normal skip
button still works. In `82460570`, decline only the English play-by-play module
(79B7) and pass the arena speech module through.

A delayed penalty lives in the guest rules at offsets 67–68 and 80–84. Whistle `83481038` routes
it through `83485F90`, whose own reason 4 whistle must pass through once.

Both offline and club Threes compare the period ID at game state +432 with the last period
that completed a centre draw (833DBA28). A penalty shot temporarily changes this field, so
skip it when tracking the opener. On a new rink, clear the remembered period.

The simulation hooks live in `shared/gameplay/arcade_threes.cpp`. The existing placement
hook in `online/client/spectating/c1_capture.cpp` runs the restart before the referee can
receive the puck. Keep the phase-1 checkpoint and set both puck positions via `833B7428`.
Hold in phase 2 for 30 simulation ticks. Reset each skater's draw state and trajectory
throughout the hold so neither centre moves into a faceoff stance at the boards. The
synchronous skip loop at 8335EF88 has no ticks, so release immediately there. Release both teams via
`833CDC10` and give the puck to the defender. Check that all skaters can move when released
even when a replay is skipped.

Run the Blaze conformance club searches to check separation, capacity and legacy searches. Use
`tools/e2e/club_3v3.ps1 -Format Arcade` with the usual rig paths to exercise two dressing rooms
and compare their game records. Add `-Lineup` to test propagation of the captain’s format and duplicate
wing rejection. For a visual check enable Four officials, watch the opening draw, score on each
side, freeze the puck and play through intermission. Expect a single referee, one opening draw per period,
then wide restarts with the defender in possession. Check that no ad rectangles cover the ice,
that both nets sit inside the end boards and that shots crossing either line score. Force a
whistle during advantage with `NHL_TEST_WHISTLE_MINOR=1` and `NHL_TEST_WHISTLE=96`.
With `NHL_3V3_TRACE=1`, compare complete units after a goal and a long shift.
Skate into the corners and behind both nets while carrying the puck and during contact.
Pan along both benches. Check the first and last occupied seats against the glass and
the middle seats against the bench plank, including after a restart.
Pin a skater along the bench wall and in a corner, then release with the stick neutral
and again while skating parallel to the boards. Check the next half second for a
sudden jump toward the slot, including after leaving the first 1.5 m. Compare the
trajectory at +48 against +64 and watch the visible skater through the release.
Check that skaters can turn and build speed away from the boards.
Watch a loose puck behind the near net. The native indicator should appear as the
boards conceal it and fade once the puck is visible. Score at each end, watch one
replay through and skip another. Check for 3:00 at the first and second draws,
one second per second in live play, and no countdown during the replay.
Check for a stationary formation at release
even with the left stick held forward. Check the public address audio on goals.
Verify that the normal sheet, ads, commentary, intro and crew return in the next regular match.

#### Verification scope

The local Rust conformance run passed 16 club-search checks, including distinct queues,
eight seats, three-minute arcade and five-minute standard club settings, the four-member
party limit and ordinary Team Play pairing. A diagnostic
Apple Silicon build exercised the rules in an offline exhibition with three skaters per side,
a virtual controller and scripted goals and delay of game. The scoring run recorded one
contested drop and five restarts. Each hold lasted 30 simulation ticks. Each restart
put both goalies in front of their nets, the defenders at ±6 m and the wide skaters
at ±9.93 m across the rink. The puck stayed with the intended defender through the first 15 live ticks. A reason 7 whistle awarded one
pending penalty shot while the fouled team still held the puck. Both teams returned
to their opening units after the attempt. All six skaters used the fixed-line energy path.

Two native Mac runs showed 13 skaters and the backup goalie on each bench. The skaters
sat 0.671 m apart and kept their positions after each side scored.

A two-client club game through the menus, intermission, all four penalty types and
replay restores still need verification.

## Offline Threes

Open **Play → Quick Modes → NHL Threes**. Choose sides, teams (including the PWHL)
and uniforms as in Play Now. Side Select assigns controllers to teams. Each side has its
own cursor, including at intermission. A neutral pad cannot edit a team and CPU lineups
are locked. With both sides on CPU, Start accepts the defaults and Back returns to uniforms.

Select a card, release the button and press it again to choose from the dressed roster.
Only the pad that opened the roster can operate it. Players already assigned to a role
or bench spot are unavailable. Goalies are listed separately. To exchange two skaters
on your team, use Swap on each. Y / Triangle changes the difficulty until a team is ready.
The regular Play Now settings popup and pause menu settings are unavailable in Threes.
Button prompts use the active controller art.

Move down from the bottom row to Advance, or press Start / Options. Each human team
must be ready. Back clears a selection or ready state before returning to uniforms.
At a period break choose **Change Players**, then select two skaters to swap.
Only the five original skaters are eligible and the chosen goalie stays in net.
Discard & Resume drops your own changes. In a two-team game the other side still
needs to confirm. During play the game keeps the same unit.
The period menu temporarily routes Start to the lineup handler so a swap is
confirmed before the game unpauses. It restores the old Start lock on exit.

Native Metal checks covered a backup goalie, an NHL and PWHL matchup, two
in-period goal restarts, and changes or cancellations at intermission. A three-period
run logged draws for periods 0, 1 and 2. Missing face or logo art falls back to a
silhouette or abbreviation. Team uniform textures still require the local art pack.

`shared/frontend/offline_threes.inc` builds the native Apt screen and its artwork in
the frontend cache. The team picker supplies player IDs, team colours and portraits.
`offline/threes/lineup.inc` stores the two selections for this match. Resolve IDs against
the 624-byte player records when the match loads, since the game can reorder each team.
The guest reads at 833CCE18 and 833FAE30 apply the active skaters even after a stoppage.
The offline selection is independent of EASHL matchmaking and the saved roster.

For a native check, assign a controller to each side. Hold Select on a starter,
try the other controller while the list is open, then release and press again to pick.
Change a goalie, ready just one side and verify the other side can still edit its unit.
Compare the `[threes]` starters with the team records and the opening lineup.
With `NHL_TEST_EVENTS=160:end`, advance through intermission, swap a reserve for
the centre and verify the next contested draw has the new centre and the same goalie.
Repeat with a PWHL club. Check that ordinary Play Now has its usual lineup options.

## The parts

| Piece | Where |
|---|---|
| The **Format** row (5 vs 5 / 3 vs 3, the game's setting "Skaters" 5 / 3) in Create Game Session, right under OTP Club Rules; shown, changeable and sent as the game's `Skaters` attribute only while Club Rules is on (off: hidden, back to 5). It is the online setting 20 (EA SPORTS Arena's tournament id, unused since Arena is gone), as Ejections is setting 21. | `online/client/lobby/session_settings.cpp` (`DefineSkaters`, `ShowSkaters`) |
| Its texts (TXT_SKATERS, TXT_SKATERS_HELP, TXT_SKATERS_5, TXT_SKATERS_3) | `tools/content/roster_default.py` (`EJECTION_TEXTS`) |
| Every copy decides from the joined Blaze game's attributes (Skaters "3" with OSDK_gameMode 3 and ClubRules "1", or with OSDK_gameMode 5: a club match) | `online/client/match/match_rules.cpp` -> `SetThreeOnThreeSession` |
| 8 players at most: Skaters 3 sets Max Number of Players to 8, so the game makes an 8-player session and each side holds 4 (NHLOTPSession's mMaxUsersPerGroup is half the game's size); the server also refuses a 9th join (`ServerGame.PlayerCapacity`) | `online/client/lobby/session_settings.cpp` (`ShowSkaters`), `online/blazeserver/ServerGame.cs`, `GameManager.IsThreeOnThree` |
| Positions: G, C, LD or RD and LW or RW (NHLOTPUser's C 0, RW 1, LW 2, RD 3, LD 4, G 5); a wing is taken when a teammate holds the other one, and a D when a teammate holds the other D (until 2026-12 RD was never offered). Team Play's `IsPositionAvailableByCache` (Side Select's and Position Lock's rows and the arbitrator's check) asks the native `ION_GameSetup.IsSelectPlayNowOnBoot()`, which in any Team Play game answers "3 on 3 session" (the game's own value, a profile setting read at boot, is on for many players and gave 5 on 5 sessions 3 on 3 positions). The side select empties the row a player's cursor leaves (in 3 on 3 a wing reads taken while a teammate holds the other one, which left the player in two rows) | `tools/content/ui_patch.py` (`three_on_three_positions`), `online/client/match/three_on_three.cpp` |
| The strength: three a side the whole game, and a penalty takes the penalized team's skater off with no one in their place (3 on 2, then 3 on 1, then 3 on 0; 2 on 2 when both sides are short), so no CPU skater ever joins the ice. A penalty a team takes with no skater left waits until one of its penalties ends (the game's stacked penalties). A penalty that ends (its time or a power-play goal) gives the skater back, at most 3. At every faceoff and line change the strength is set again from the penalty box, so a period starts 3 on 3 or with the penalties that carry over | `shared/gameplay/overtime.cpp` (`SetBoxStrength`, `sub_83311140`, `sub_8330BEA0`, `sub_83384D08`, `sub_833C25B8`), `online/client/match/three_on_three.cpp` |
| Who skates: only even-strength lines (never the game's 4- and 5-man power-play / penalty-kill units), and of each line only C, the D a human holds (else LD) and the wing a human holds (else LW), less anyone in the box, at most the team's strength; every other spot stays empty, so no bench CPU replaces a penalized player. At 3 on 0 the team plays its goalie alone and the other side takes the faceoff uncontested | `shared/gameplay/overtime.cpp` (`KeepSlots`, `sub_833CCE18`, `sub_833CC3E0`, `sub_833C25B8`) |
| The rink (not in a club match): the Winter Classic's outdoor stadium (700) with the EASHL center ice (510). Its frost is drawn only where an ice piece's decal is opaque, so the ad pieces' see-through ads and the center ice's corners showed as clean white rectangles; in 3 on 3 every ad slot takes the blank ad (id 0) and the blank ads and centerlogo_510 are served opaque, laid onto the ice white (only while a 3 on 3 game is on: other games read them as shipped). Check: `tools/e2e/rink_shots.ps1 -ThreeOnThree` (sheet.png) | `online/client/match/three_on_three.cpp` (`sub_836110E8`, `sub_8369D298`), `shared/filesystem/loose_tree_device.cpp` (`kOutdoorIceDecals`), `shared/frontend/branding_assets.cpp` (`OntoOutdoorIce`) |
| The scorebug banner shows the real strength: "3-ON-2 PP", "3-ON-1 PP", "3-ON-0 PP" (the game only has 5-ON-4 / 5-ON-3 / 4-ON-3 texts) | `shared/gameplay/overtime.cpp` (`sub_829B3BB8`) |

## How the engine counts skaters

The game state (0x83C87508) keeps each team's skaters on the ice at +444 / +448 (getter `sub_83381AE8`, setter
`sub_83381B00` -> `sub_83403400`). Everything on the ice follows it: faceoff lineups, line changes, the AI
(`MyTeamHas3SkatersOnIce`), the strength banner. Its writers: `sub_83311BA8` (5 and 5 at a game's or a period's
start), `sub_83311140` (a penalty), `sub_8330BEA0` (a penalty over), `sub_8331B508` (overtime strength). Rig:
writing 3 and 3 there in a Play Now game made the next faceoff a 3 on 3.

The penalty box is `sub_833FBE90` (game state + 504): per team 20 roster slots of 4 penalties x 12 bytes at
+148 + (team * 20 + slot) * 48 (+1 counts toward the strength, +2 in the box, +3 place in the team's queue of
stacked penalties, 0 = being served, +4 time left), +2171 + team the team's stacked count, +2168 the penalties
called and not yet in the box (`sub_83310128`, put in the box at the stoppage by `sub_83324440`).

## Dev

- `NHL_3V3=1` forces 3 on 3 in any mode (offline Play Now to test the strength).
- `NHL_3V3_TEST_PENALTIES=0,0,1,...` calls a minor on that team (0 home, 1 away) at each of the next stoppages,
  at most one every 20 s (with `NHL_3V3=1` in Play Now: 3 on 2, 3 on 1, 3 on 0, a stacked penalty, 2 on 2).
- `NHL_3V3_TEST_GAP=<ticks>` the shortest gap between those (default 1200); `NHL_3V3_TRACE=1` logs each line kept and the banner.
- `NHL_SESSION_TRACE=1` logs the session settings' rows and flags.
- `tools/e2e/winter_rink_test.ps1 -Open`: the before/after test, two 3 on 3 matches (fix off with `NHL_3V3_OUTDOOR_ICE=0`, then on) and
  `out/bench/winter-rink-test/before_after.png` side by side; it fails unless only the second run laid the decals.
- `tools/e2e/rink_shots.ps1 -ThreeOnThree` plays a 3 on 3 Play Now match and saves rink shots as a contact sheet;
  `-Diag "a;b"` steps `NHL_VK_DIAG_FILE` draw skips (by texture size or address) between shots to find which draws paint
  something in one match.
