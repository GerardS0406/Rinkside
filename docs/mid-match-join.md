# Joining an EASHL match in progress

Branch `feature/eashl-mid-match-join`. A player takes an open position in a running EASHL match
(Drop-In, lobby session with club rules, or club game) from the game's own lobby and plays from
the next faceoff.

**Status: the server side is built and tested; the game side and the lobby screens are not.**
Off by default (`MidMatchJoins` in `zamboni-config.yml`): with it off nothing below changes
anything.

## Built: the Blaze server

| Piece | Where |
|---|---|
| Positions, the claim, who played when, the outcomes | `tools/blazeserver/MidMatch.cs` (one per game: `ServerGame.MidMatch`) |
| Stored outcomes and the stats' SQL | `tools/blazeserver/MidMatchResults.cs` (table `eashl_outcomes`), `EashlStats.cs` |
| Match start / end, leaves, the club rule | `ServerGame.cs` (`NoteState`, `EndMatch`, `RemoveParticipant`, `MayPlayFor`) |
| The lobby's list and the join | `GameManager.cs` (`ListedAttributes`: `RSOPEN`; `JoinSeat`: `RSSEAT`) |
| Tests | `tools/test_mid_match.ps1` (needs `dotnet build tools/blazeserver/BlazeServer.csproj -c Debug`) |

- **Positions** are `H:` / `A:` (home, away) and `G LD RD LW C RW`, e.g. `H:LW`. An open
  position is one no human holds or waits for: a leaver's, or one the CPU had from the start.
- **The list.** A match in progress that takes joins carries `RSOPEN`, e.g. `H:LD,H:RW,A:G`,
  beside `RSLIVE` in the game browser's entry. Nothing is open until the game's own lineup
  reached the server (`MidMatch.Lineup`).
- **The join.** `joinGame` with the player attribute `RSSEAT=<position>`. The server checks again
  and takes the position in one step (`MidMatch.Claim`): of two players asking at once, one gets
  it. Refusals: `GAMEMANAGER_ERR_INVALID_GAME_STATE_ACTION` (the match ended),
  `GAMEMANAGER_ERR_SLOT_OCCUPIED` (taken first), `GAMEMANAGER_ERR_GAME_ENTRY_CRITERIA_FAILED`
  (a club game's side the player is not a member of), `GAMEMANAGER_ERR_ALREADY_GAME_MEMBER`,
  `GAMEMANAGER_ERR_JOIN_PLAYER_FAILED` (anything else). A player who got the position is set up as
  a spectator of the match, with `RSSEAT` in their setup: they watch until the faceoff.
- **Cancelled** when the waiting player leaves or drops, the match ends, or the game's lineup
  shows a human in the position. A cancelled join leaves no trace in anyone's stats.
- **The faceoff.** `MidMatch.Enter(player)` makes the position theirs. Nothing calls it yet (see
  "Not built").

### Results

Decided once, when the match leaves `IN_GAME` (or the game is removed), from who was in play at
the end. Nothing is written while the match is on, so leaving and coming back changes nothing in
between.

| The player | Counts as |
|---|---|
| There at the start and at the end (also after leaving and rejoining) | The game's result, as before: no row stored |
| Played, and not there at the end (replaced or not; a replacement who left too) | A loss: their win does not count, the game is a loss, and they get a line (their position) if no report brings one |
| Came in during the match and there at the end | A win counts; a lost game is a game played, not a loss |
| Only waited for a faceoff | Nothing |

`eashl_outcomes` has one row per game and player (`ON CONFLICT DO NOTHING`), and `MidMatch.TrySettle`
gives the outcomes once, so a repeated end, a repeated event or a restart cannot count twice. As
for every EASHL game, a game counts only once it has a result (someone won, or it was played to
the end).

## Not built

1. **The lineup's way to the server.** The Blaze server and the relay do not know who plays
   where: lineups are lobby messages the relay forwards unread. Plan: each player's copy adds
   its lineup (slot to team and position; CPU positions) to what it already sends the relay at
   every faceoff (`src/online/c1_capture.cpp`, the checkpoint side channel), the relay passes
   it to Blaze over the game server link, and Blaze calls `MidMatch.Lineup`.
2. **The game: giving a skater back to a human.** The faceoff itself is a reliable event: every
   copy leaves the SYNCHING barrier on the same input record (X) and restores on the next (R),
   and a spectator already joins a running match there (`docs/spectating-live-join.md`). What
   does not exist is the reverse of a drop. The stock drop (`sub_831423E0`) marks the slot gone
   in the QueueManager, moves the sync checker, clears the input system's valid byte, recounts
   the humans, gives the slot's lineup entries code -1 and writes the lineup and GameTeam; no
   stock path undoes it. The game does apply a remote lineup write during a match, though: a
   pause-menu lineup change travels as a type-2 lobby message and `sub_832122C8` /
   `sub_82C38DE0` apply it with the entries' controller settings
   (`docs/netcode-research/r8-feeder-seam.md`, findings 17-19), so a lineup entry can change
   owner mid-match by a stock path. It applies when it arrives, not on a record, so host code
   must hold it and apply it on X on every copy. Plan: the joiner's copy loads and catches up as a spectator; the relay
   names a faceoff; on that X every copy marks the slot present again and writes the lineup with
   the joiner's code, and from R the joiner's copy sends inputs as that slot. To prove on the
   3-copy rig with per-tick digests, as the spectator join was. Until it holds, nothing here is
   reachable by players (`MidMatchJoins` stays off).
3. **The lobby screens.** The game browser row of a match in progress (patched for spectating in
   `src/spectate_ui_assets.inc`) gets the open positions from `RSOPEN`; A offers Join and
   Spectate, then the positions to pick from; the refusals above show the game's message popup.
4. **The relay.** Admit the waiting player's slot at the named faceoff, tell Blaze
   (`MidMatch.Enter`, and the observer becomes a participant), and cancel on a drop.

## Rig findings (2026-11-10)

Probe: `NHL_MIDJOIN_PROBE=1` (`src/online/midjoin_probe.cpp`) logs the state below at every
FACEOFF enter and around a drop. Two-copy Team Play matches, one human a side
(`scripts\otp_match.ps1 -Env NHL_MIDJOIN_PROBE=1`).

- **Slot list.** `QM+0x4C[0..11]` holds 0..11 from the start; `QM+0x44` is how many are live (2).
  The checker `QM+0xD74` was 0. The input system's 12 flag entries (`NHLInputSystem+0x14`,
  `{u32 flags, u8 valid}`) have valid = 1 for the live slots only. A new slot is therefore the
  count and one valid byte, not a rebuilt list (to prove: nothing else keys on the count).
- **Lineup.** `gd+0x68` / `+0x6C`: six 48-byte entries per team and 4 more bytes (292). An entry:
  +0 the owner (`FFFFFFFF` CPU; 0 the local player; the game index << 8 a remote one, so each
  copy holds its own form), +4 the gamertag, +0x1C 1, +0x1D 0 local / 6 remote, +0x24 1,
  +0x28 1, +0x2C `01010101`. A CPU entry: `FFFFFFFF`, no name, +0x1D `FF`, +0x28 `FFFFFFFF`.
  Both players' entries were entry 0 of their team.
- **Controllers.** The list at `*NHLInputSystem` has one controller per human entry (+0x54 the
  owner code as this copy holds it).
- **A lineup entry can change owner mid-match on every copy alike.** `NHL_MIDJOIN_TEST_LINEUP=1`:
  at the second faceoff both copies wrote team 0's entry 1 as owned by index 3 ("Player3", not
  in the game) with the stock `sub_82C37508(gd, 0, 5, buf, 292)`, the drop's own write. Both
  lineups took it, nothing crashed, and the copies' per-tick digests stayed identical from that
  record (5874) to the end of the run (6273) (`tools\digest_compare.py`). No controller was
  made for the new owner: that, the live-slot count and real inputs for the slot are the next
  steps.

Building in this worktree (no shared build view from a sandboxed session): junctions for
`generated\` and `third_party\*` to the main checkout, `REXGLUE_SDK_SRC` = the patched SDK
(`Downloads\nhl-sdk-fix`), CMake's `FETCHCONTENT_SOURCE_DIR_PLUME_DXC` / `_GLSLANG` = the main
build's `_deps`, and `amd_fidelityfx_vk.dll`, `ffmpeg.exe`, `nhl_enhancements.ini` copied beside
the exe.

### The owner's controller (run 3)

- A controller is made by `sub_8360E0F8(NHLInputSystem, code)` (find it in the list, else
  allocate 100 bytes, construct with `sub_8360DBB8(controller, code)`, link). It is reached only
  through the flag setter `sub_8360E9F0(NHLInputSystem, code, flag, on)` with flag 1, 2 or 4.
- The remote lineup apply `sub_82C38DE0` and the entry setter `sub_82C362D8(lineup, entry,
  code, local index)` only set flags 0x10 to 0x400 on a controller that exists (`sub_8360D598`
  finds it, and an entry without one is skipped), so neither makes one.
- `sub_8313D6F0()` (no arguments; called once, from setup state 3 `sub_83217878`) walks both
  lineups and, for every entry with an owner, sets the owner's flags 1 and 2 (making its
  controller) and applies the entry's settings (+0x20 scheme, +0x24, +0x2C..+0x2F). It finds or
  makes, so running it again is safe.
- **Run 3:** the run 2 write, then `sub_8313D6F0()`, at the second faceoff (X 5949) on both
  copies. Both got a fourth list entry with code `0x300`; the digests stayed identical to the end
  (record 7445, 50 s of play, through the next faceoff at X 7392), and both copies' checkpoints
  for X 5949 and X 7392 had the same archive hash, now with the new controller in them.

So on the copies already in the match the hand-over is: the lineup write, then
`sub_8313D6F0()`, on the same record. Still to do there: make the slot live (`QM+0x44`, the valid
byte) on the record its first input arrives, and prove the skater takes that input.

## Design for the rest of the game side (decided 2026-11-10, not built)

The joiner stays on the relay's spectator stream for everyone's inputs (its own too) and only
sends its own; it never switches to the players' CombinedInputs. Its controls take one more hop
than the others'; converting it to a full player link is a later step only if that is felt.

1. **Who and where, ahead of time.** Blaze sets a game attribute (`RSJOIN`: relay slot, team,
   lineup entry, gamertag) when the claim is made; every copy reads it as it reads `RSWCH`
   (`src/online/match_rules.cpp`).
2. **The relay** (`Dedicated.cs`): on Blaze's word, at the next faceoff checkpoint it receives
   (`RSC1`), the waiting spectator's game connection becomes the player in that slot: roster
   update, its inputs in every tick (CombinedInputs and the spectator stream's TICK frames).
3. **The record.** The slot's first real input marks it: the merged record that first carries a
   valid flag entry for the slot. On that record's staging every copy writes the lineup entry and
   runs `sub_8313D6F0()` (rig-proven above); the valid byte comes with the record's flags.
4. **Players' copies, the merge.** The QueueManager handler `sub_8313E540(QM, message, slot)`
   takes inputs for any slot whose `QM+0x4C[slot]` is not -1 (all 12 are), decodes against
   `QM+0x19C + slot x 0xFC` and pushes to the queue at `QM+8 + 4 x slot` (vtable +0x18 room,
   +0x14 push); only the merge `sub_8313EA38` goes by the live count `QM+0x44`, which it reads
   every pass. The merge pairs each slot's n-th queued record, so the new slot's first input
   must sit as deep in its queue as the same tick's inputs sit in the others'. Plan: the handler
   holds a not-yet-live slot's messages; after the receive `sub_83210B60` returns, the slot's
   queue gets (another live queue's depth - held messages) blank records (0xFC, byte3 2), the
   live count goes up and the held messages go through the stock handler. To settle first: the
   queue object's depth fields, `QM+0x3C`, the human counts and the sync checker's view of the
   new slot.
5. **The joiner's copy.** Its feeder gives the new relay slot a game index and a queue with the
   same blank fill (frames are whole ticks there), and from the record in 3 its local slot and
   index are the new slot's, its lineup entry is the local form (owner 0). Sending: the stock
   input driver `sub_8313A930` -> `sub_83142DF0` is off on a spectator and does much more than
   build and send (sync records, the checker, its own queue push); what of it a joiner runs is
   open.
6. Then: the lineup's way to Blaze, `MidMatch.Enter` and the spectator-to-player change on Blaze,
   the lobby screens, and three-copy rig runs (`otp_match.ps1 -WatchAt` is the base).

## Built since (2026-11-10, evening): the join end to end, not yet run in a match

More facts from the image and probe runs:
- `sub_8313AA50(QM)` is the game's "add a slot": it makes the slot's input queue (200 records)
  at `QM+8 + 4 x count` and raises `QM+0x44`. Setup calls it once per player
  (`sub_83214768`). Queues exist only for live slots, so the handler must never see a message
  for a slot that is not live.
- A slot queue is a ring: +4 the records, +8 a pointer to the read index, +0x18 the write
  index, +0x10 its size (201); vtable `0x822C645C`, push `sub_8360B320(queue, record)`.
- The comm's receive `sub_83210B60` walks the 12 relay slots in order for each round and sends
  the QueueManager one message per row that is active in `comm+0xC60` (the row gives the game
  index): type 3 for an input (an Empty repeats the saved one), type 6 for a slot that is
  disconnected or not in the roster. The recipient's own slot is one of the 12.
- A spectator's copy: local slot = the players' count (free index N + 1), its own comm row is
  row 11 with index -1, and it already has a controller for owner 0.

Code (all behind `NHL_TEST_JOIN=<team>:<entry>:<gamertag>`, the rig's stand-in for the Blaze
attribute; without it nothing runs):
- `src/online/midjoin.cpp`: players' copies give the joiner's relay slot its comm row, drop
  what comes for it until its first real input, then add the slot, pad its queue with blank
  records and let the input through (`sub_8313E540` hook); every copy hands the lineup entry over
  on the first staged record whose flag entry for the slot is valid (`sub_8360E7D8` hook); the
  joiner's copy starts (`JoinerStart`) when a relay tick lists its slot.
- `observer_feed.cpp`: the feeder admits the new relay slot the same way (`FeedAdmit`).
- `observer.cpp`: a joiner that is in (`midjoin::Playing`) runs the stock input driver and comm
  receive.
- Relay (`Dedicated.cs`): `PromoteAtFaceoff(name, slot)` / `CancelPromotion`; at the first
  faceoff checkpoint after the request the spectator's game connection becomes the player's
  (`Promote`), and that player is sent every slot's entry each round, its own too (its game
  still holds the index it watched under). `NHL_DEDICATED_TEST_PROMOTE=<s>` for rigs.
  Tested: `tools\test_observer_relay.ps1` ("a spectator takes a slot at a faceoff").

Rig command (three copies; needs the PC's GPU to itself, another running game makes the
scripted menu presses miss):
`scripts\otp_match.ps1 -Out <dir> -Exe out\build\win-amd64-vk-ffx\nhllegacy.exe -GameRoot <game> -Seconds 260 -WatchAt 15 -Lock <file> -Env "NHL_PROBE=1,NHL_MIDJOIN_PROBE=1,NHL_TEST_JOIN=0:1:Player3,NHL_DEDICATED_TEST_PROMOTE=20"`

Known gaps before it can pass: the joiner's spectator-only behaviours (camera, HUD tag, pause
menu, intermission A taps, the 0x4 flag answer in `observer_alias.cpp`) are still on; its
lineup and strategy changes are not sent; the sync vote's view of the new slot is untested.

## Rig runs 7-9 (2026-11-10)

- Run 7: relay promotion and the joiner's side worked (the joiner sent inputs, read them back
  through the stream, owned its skater), but players' copies never admitted the slot: DirtySDK's
  input queue (`comm+12`) reads entries only for indices below its player count (+1500) and gives
  kind 5 past the roster it knows (+6799). Fix in `BeforeReceive`: raise +1500 to the joiner's row + 1.
- Run 8: with that fix every copy admitted slot 2 and handed over the skater on the same faceoff
  (X 7893). But the joiner's copy (p3) differed from the players from kickoff (index 187), before
  any join: a spectator-side divergence unrelated to the join, so this run cannot judge the join.
  P1 and p2 stayed identical; the relay's sync vote then flagged the joiner out of step. Also: the
  blank padding differed between p1 (1 record) and p2 (9): the queue-depth alignment is not right
  yet and must be fixed before the copies can agree after a join.
- Run 9 (longer match): failed before the match; not read.

Next: (1) find why the spectator copy diverged from kickoff in run 8 (it matched in run 4);
(2) make the blank padding deterministic: count from relay ticks, not queue depth at receive time.

## Rig runs 10-17 (2026-11-10, evening): the join holds when the joiner's skater is held remote

Fixed along the way:
- Players' copies: DirtySDK's input queue (`comm+12`) only reads entries for indices below its
  player count (+1500); `BeforeReceive` raises it for the joiner's row.
- The joiner's copy crashed (run 11): once in, its own comm receive passed its old spectator
  row (game index -1) to the QueueManager handler. On the joined copy the handler now takes
  nothing (its merge is the feeder's); a spectator that has not joined stays stock (dropping
  those made it drift at its live join, runs 8 and 9).
- Padding: the players' copies pad from another player's queue (their own fills on its own
  clock). The feeder now ends its merge pass when it admits a slot: merging on with the old
  slot list put the joiner's first input 3 ticks late on its own copy (run 14: records 2245 vs
  2248), invisible until a faceoff's flags (runs 12, 13: the joiner missed the SYNCHING exit).
- Relay: a promoted spectator's leftover packets no longer reach the spectator code (it threw
  NullReferenceException).
- Promotion must wait until the joiner's copy is live: promoted while it still fast-forwarded
  after its spectator join (run 16), its first input came 13 s late and the relay dropped it.
  The rig uses `NHL_DEDICATED_TEST_PROMOTE=60`.

Results:
- Run 15: all three copies take the joiner's first input on the same record (4118) and hand the
  skater over there; the joiner's copy then differs from the players 158 records into play,
  first in the joiner's team's skaters.
- Run 17 (`NHL_TEST_JOIN_REMOTE=1`: the joiner's copy holds its own entry in the remote form,
  0x300, as the players do): all three copies identical from the join (X 4296) to the end of the
  match, about 5,500 records and four more faceoffs. So the relay, the admission, the padding
  and the hand-over are right; what differs is the game treating a local (code 0) owner
  differently from a remote one. The remote form is no fix: the joiner's input builder then
  owns no position and sends no pads.

Next: find where a local code 0 owner simulates differently from a stamped remote one (static
read in progress), and make the joiner's local controller behave as a remote one in the sim
while its builder still sends its pads.

## Rig runs 18-27 (2026-11-10, night): in sync; the joiner's stick does not reach its input yet

- The drift of run 15 was the joiner's own controller: its copy reuses the local controller it
  has had since its spectator setup, with that time's pads and heading (+0x58), where the other
  copies make a fresh one (run 18's controller dumps). Reset at the hand-over (pads +0x14..+0x53,
  heading, +0x61 to 0, pad field +0x10 to 0): runs 19-25 all three copies identical from the join
  to the end of the match, through every later faceoff, with the joiner in the local form.
  (+0x61 left at 1, as on a player's own controller, drifted: run 27, record 7560.)
- `otp_match.ps1 -JoinerStick`: once the relay promotes Player3, Player3's pad (and Player1's,
  for comparison) push the left stick around for ~40 s. The joiner's feeder logs every slot's
  sent position mask and pads (`[midjoin] slot N tick T`).
- Result (runs 23-27): Player1's sent pads follow the stick; the joiner's copy sends a pad for
  its position (mask 0002, team 0 entry 1) but it stays neutral. So the joiner's local
  controller is not bound to its pad. Player1's local controller holds live pad values; the
  joiner's does not, even with +0x10 at 0. Lead: the pad-to-controller binding is made in
  `sub_8360E9F0` when flag 1 is set on a local code (from `sub_8313D6F0` in setup), through the
  input objects' vfn 260/40 calls; on the joiner the flag may already be set from its spectator
  setup, so the binding is never redone. Next: clear the local controller's flags 1/2 before
  `sub_8313D6F0` runs at the hand-over (or call the binding directly), then rerun -JoinerStick.
- Run 28: clearing the local code's flags 1/2 (NHLInputSystem + 140: 07E9 -> 07E8) before the
  controller pass: still in sync, the joiner's sent pad changed (no 0x1000 default bit) but still
  carries no stick. The pad sampling path for local controllers needs a trace (which function
  reads XInput into a controller, and what selects the controller per signed-in user), not more
  field guesses.
