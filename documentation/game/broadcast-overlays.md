# Classic Broadcast overlays

The community update "RinkSide Classic Broadcast 0.33.7" restyles the match presentation: scorebug, matchup and
opening, goal card, recap, replay, call banners, shootout bug, intermission, stats pairs, plus the replay wipe and
transition videos and a new opening video. It came as a `game/_mods` folder (12 overlay archives, 5 videos). This page
is how it ships as RinkSide's own overlays.

Summary
- Content only: no engine code. The files go in `<game>/_mods` (served over `_compiled`), so they ship in the roster
  pack (`fe/`) and the art pack (`rendering/`), like the PWHL merge's files, and online stays on (packs are not mods,
  [mods.md](mods.md)).
- Tool: `tools/content/broadcast_merge.py` checks the update against our overlays and writes the merged files.
- Test: `tools/e2e/broadcast_check.ps1`.

## Files

| File | What the update changes |
|---|---|
| `fe/ion/game/overlays/overlay_0.big` | scorebug: team codes, power-play strip ("5 ON 3"), shots last PP, "THIS GAME" stat panels (hits, faceoffs, SOG; `NHLGameServices` / `ION_RosterManagement` reads) |
| `overlay_1.big` | matchup / "NHL ON RINKSIDE" open: arena, city, club and logo pieces (4 new 256x256 textures) |
| `overlay_2.big` | goal card: power-play / shorthanded / empty-net / penalty-shot goal headlines, assists, starting goalie |
| `overlay_23.big`, `overlay_24.big` | recap and replay bugs (`rsRecap`, `rsReplay`) |
| `overlay_26.big`, `overlay_32.big`, `overlay_34.big` | call banners (icing, offside, face-off, delayed penalty: `rsCall`) |
| `overlay_27.big` | shootout scorebug: rounds, shooters, goal / miss marks (`rsSO`) |
| `overlay_33.big` | intermission card (`rsBreak`) |
| `overlay_58.big` | opening crests; plays `fe/movies/ntsc/rinkside_open.vp6` (new file) |
| `overlay_64.big` | stats pairs (`rsPair`), PWHL-aware (`rsPwhlMatch`) |
| `fe/movies/ntsc/replaywipe.vp6`, `rendering/transition/transition_{eas,replayin,replayout}.vp6` | replay wipe and transitions |

The scripts only read game state (stat queries, team art); they set nothing the simulation uses, so online matches
cannot split over them.

## How it was made, and the check

The update's overlays were made from our pack's (the ones `tools/content/pwhl_merge.py` put in `_mods`): every
archive entry of ours is in theirs byte for byte, and every instruction of our movie scripts is in theirs, in order,
in the same script block (they inserted code; that moves our bytes, so a byte comparison does not work: the tool
compares disassembly from `tools/re/apt_disasm.py` with addresses and numbers left out). Measured 2026-12-19: 12 of
12 archives keep all of ours, +118 to +17,469 instructions each.

    python tools/content/broadcast_merge.py --ours "<game>/_mods" --broadcast "<update>/game/_mods" --out <folder>

It stops (FAIL lines, nothing written) when a file is missing, unknown, not a VP6 (`MVhd`), when overlay_58 does not
play the new opening, or when anything of ours is not in theirs: then our overlays changed after the update was made,
and the update must be redone on the new files (or our change added to theirs).

Our startup patches still go on top at every launch, because `branding_assets.cpp` `Source()` reads `_mods` first:
the RinkSide logo redraws (`kSlots`, `kScore*`) and the spectating tag on `overlay_0` / `overlay_27`
([../online/spectating.md](../online/spectating.md)).

## Test: `tools/e2e/broadcast_check.ps1`

```powershell
powershell -ExecutionPolicy Bypass -File tools\e2e\broadcast_check.ps1 -Exe <nhllegacy.exe> -GameRoot <game> -Merged <merge --out>
powershell -ExecutionPolicy Bypass -File tools\e2e\broadcast_check.ps1 -Exe <nhllegacy.exe> -GameRoot <game> -Control
```

A light copy of the game root (junctions, hard links; real folders only on the merged files' paths) gets the merged
files in `_mods`. One offline Play Now match (`bench_playnow.ps1 -Classic`, 640x360) with forced events
(`NHL_TEST_EVENTS` goals at 600 / 1800 live ticks and the clock run out at 3600; `NHL_3V3_TEST_PENALTIES=0g1` a minor
and a power-play goal) and `NHL_LOG_ASSET_OPENS=1`; 40 shots over 240 s. Checks: live play, no exit / dump, the goals
counted, each overlay the match opened came at the merged file's size (or its generated copy's), the generated
`overlay_0` / `overlay_27` hold the broadcast code and `rsSpecPatched`, no `[branding]` / `[spectate-ui]` patch left
stock. `-Control` plays the same match on the root's own overlays (shots to compare; the broadcast-code check is
reversed). Report: `out\broadcast\<tag>\report.txt`, shots `play_NN.png`.
