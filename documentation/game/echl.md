# ECHL in Play Now

The expansion uses league 17, group 50, team IDs 736–765 and art IDs 700–729. The existing
PWHL-capable runtime handles these IDs. This change uses the upstream overall calculation
and adds no engine hooks. Scope is offline Play Now with English team text.

## Inputs

Run `tools/content/echl_pack.py` with Python 3.10+, NumPy, Pillow with DDS support
(tested with 12.3), Roster Suite and the owner's Roster Workshop tools. The compiler
checks the base database and Play Now screen hashes before using their layouts.

* `--game` selects the base installation with 999 jersey rows and 6,058 equipment rows.
* `--workshop` points at the Tools directory containing uniforms.py and Reference.
* `--suite` points at the Roster Suite Python sources, including the equipment capacity fix.
* `--roster` supplies the expanded RosterFile from the roster build. It must already contain
  all 30 teams and their players. The compiler does not fetch or rate players.
* `--assets` contains the extracted echl/ tree, logos/CODE.png files, league.png and the
  menu-preview.png mannequin used for Hometown Remix. The club codes and two exact
  diffuse files per club are in [the manifest](../../tools/content/data/echl.json).
  File suffixes in the archive do not reliably identify the diffuse layer. Trenton has
  no source textures and uses a procedural kit with its own badge.
* `--out` must be a new directory outside the game installation.

```powershell
python tools/content/echl_pack.py --game $game --workshop $workshop --suite $suite `
  --assets $assets --roster $roster --out out/echl-release
```

## Packaging and checks

The output contains an additive database overlay under `_mods`, the separate
`RosterFile` and full resolution previews. The compiler checks that every existing
live database record is unchanged. It allocates separate links where the base
roster already uses a player. The save carries transfers, contracts, ratings and
lines. Use the overlay and save together. A stock save alone has insufficient room.

Merge the overlay into a separate copy of the matching game's `_mods`. Register the
save in a dedicated profile with `python tools/content/roster_xbox.py install
out/echl-release/RosterFile $profile --name ECHL`. Launch with that game data root
and user data root. In Play Now open either league list, choose ECHL, check wraparound
from Adirondack to Worcester, then play an ECHL matchup. Check both uniform previews,
the center ice logo, the score bug and live play. Use `NHL_ROSTER_UPGRADE_DUMP` to compare
the loaded roster tables against the supplied save. The engine can initialize unset
skater growth speeds on load.

Keep the game files, saves, licensed feeds, credentials and generated previews outside Git.
