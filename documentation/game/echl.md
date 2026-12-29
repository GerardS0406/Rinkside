# ECHL expansion

The expansion uses league 17, group 50, team IDs 736–765 and art IDs 700–729. The existing
PWHL-capable runtime handles these IDs. This change uses the upstream overall calculation
and adds no engine hooks. Team and league labels are supplied in English.

## Inputs

Run `tools/content/echl_pack.py` with Python 3.10+, NumPy, Pillow with DDS support
(tested with 12.3), Roster Suite and the owner's Roster Workshop tools. The compiler
checks the base database and each modified menu against known hashes before using their layouts.

* `--game` selects the base installation with 999 jersey rows and 6,058 equipment rows.
* `--workshop` points at the Tools directory containing uniforms.py and Reference.
* `--suite` points at the Roster Suite Python sources, including the equipment capacity fix.
* `--roster` supplies the expanded RosterFile from the roster build. It must already contain
  all 30 teams and their players. The compiler does not fetch or rate players.
* Optional `--roster-date YYYY-MM-DD` calculates ages for ECHL Player Info at that
  cutoff using the save birthdays and Roster Suite's `blues.json` birth year shift.
  The stock popup receives season ages without birthdays. Only the front-end
  popup for the matching team and player IDs uses the calculated value. Rebuild
  the overlay with the save when updating dates or assignments. Career modes
  keep the game's own age and development calculations.
* `--assets` contains the extracted echl/ tree, logos/CODE.png files, league.png and the
  menu-preview.png mannequin used for Hometown Remix. The club codes and two exact
  diffuse files per club are in [the manifest](../../tools/content/data/echl.json).
  File suffixes in the archive do not reliably identify the diffuse layer. Trenton has
  no source textures and uses a procedural kit with its own badge.
* `--out` must be a new directory outside the game installation.

```powershell
python tools/content/echl_pack.py --game $game --workshop $workshop --suite $suite `
  --assets $assets --roster $roster --roster-date 2026-12-29 --out out/echl-release
```

## Menu and art integration

[echl_menus.py](../../tools/content/echl_menus.py) inserts an ECHL case before
each corresponding PWHL case in the roster menus and the shared online
TeamStrategy. It relocates branches and function sizes, then parses the result.
For a new menu revision, locate the PWHL cases again before updating hashes and
instruction ranges. The main menu also needs the English ECHL localization key.

The uniform compiler samples the torso and sleeve sections separately. The
front, back and side seam mappings follow the style 0 jersey mesh. Kansas City
and the Savannah light jersey have a tapered chest band in the source atlas.
Check those designs from the side and rear as well as the front. The compiler
also builds a puck for each team art ID and applies the league badge to the
stock NHL officials' uniform. This build requests referee assets under both
league 17 and the fallback filename with decimal ID 16843009.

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

In Customize, check Team Rosters, both sides of Player Movement, Edit Lines
and Jersey Numbers in Roster Management. Check Edit Player in Creation Zone.
Verify the ECHL label and the first and last clubs. Open Player Info for
a player whose birthday falls between the season start and roster date.
Check age, nationality flag and position. Switch back to PWHL and check a
player there to confirm the regular popup still works.

Use matching overlays on both clients for local online tests. The shared
selector affects team choices and leaves online roster loading unchanged.
Online Versus uses the built-in roster. Local save edits stay offline.
From NHL, press LT twice through PWHL to reach ECHL. Start a Versus game
and check the puck and officials in the game log. In Team Play, pick a side
and ready a position before pressing Y to select a team and X for uniforms.
In EASHL, open Create Club, Select Team Uniform, then Existing Team. Confirm
the club name and crest appear on the form without submitting it.

Keep the game files, saves, licensed feeds, credentials and generated previews outside Git.
