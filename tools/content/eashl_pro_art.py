"""The pictures of My Pro for the website, the launcher and the F1 menu, from the game's own files: each piece of equipment, head and
color in eashl-pro.json, the Hockey Shop's equipment, boost badges and boost packs, and the editor's tab icons.

The game's tiles show the top left of each 256x128 picture; the rest is smeared padding.

    python tools/content/eashl_pro_art.py --game "<the game folder>"     (writes online/matchserver/web/pro)
"""
import argparse
import concurrent.futures
import json
import pathlib

import art_x360

ROOT = pathlib.Path(__file__).parents[2]
TILE, BADGE, ICON = (0, 0, 138, 104), (20, 4, 116, 100), (0, 0, 72, 72)
# The game's folder of each kind, where it isn't the kind's name.
FOLDERS = {"stick": "sticks", "skate": "skates"}


def wanted():
    """(folder, file, name here, part)"""
    catalog = json.loads((ROOT / "tools/content/eashl-pro.json").read_text(encoding="utf-8"))
    for setting in catalog["settings"]:
        for option in setting.get("options", []):
            if isinstance(option, dict) and "pic" in option:
                kind, n = option["pic"].split("/")
                yield FOLDERS.get(kind, kind), f"{kind}{n}", f"{kind}/{n}", TILE
    for slot in catalog["boost_slots"]:
        yield "proshop", f"proshop{slot['pic']}", f"shop/{slot['pic']}", TILE
    for n in (2, 3, 4, *range(5, 9), *range(10, 14), 9):
        yield "boost_applied", f"boost_applied{n}", f"boost/{n}", BADGE
    # Every skater's pack has one picture, every goalie's another.
    yield "max", "max0", "pack/1", TILE
    yield "max", "max10", "pack/2", TILE
    for n in range(6):
        yield "cp_roottoggle", f"icon_{n}", f"icon/{n}", ICON


def export(game, out, item):
    folder, file, name, part = item
    # The project's own files come before the game's, as in the game.
    layers = [game / layer / "fe/ion/artassets/createplayer" / folder / f"{file}.big" for layer in ("_mods", "_compiled")]
    source = next((p for p in layers if p.is_file()), None)
    if not source:
        return f"{folder}/{file}"
    to = out / f"{name}.webp"
    to.parent.mkdir(parents=True, exist_ok=True)
    art_x360.pixels(source.read_bytes()).crop(part).save(to, quality=88)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--game", required=True, type=pathlib.Path)
    parser.add_argument("--out", type=pathlib.Path, default=ROOT / "online/matchserver/web/pro")
    args = parser.parse_args()
    items = sorted(set(wanted()))
    with concurrent.futures.ProcessPoolExecutor(4) as pool:
        missing = [m for m in pool.map(export, [args.game] * len(items), [args.out] * len(items), items, chunksize=16) if m]
    print(f"{len(items) - len(missing)} pictures in {args.out}")
    if missing:
        raise SystemExit("not in the game folder: " + ", ".join(missing))


if __name__ == "__main__":
    main()
