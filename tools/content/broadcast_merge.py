"""Classic Broadcast: the community "RinkSide Classic Broadcast 0.33.7" overlays as RinkSide's own match presentation.

The update (documentation/game/broadcast-overlays.md) is a _mods folder of 12 match overlay movies
(fe/ion/game/overlays/overlay_{0,1,2,23,24,26,27,32,33,34,58,64}.big: scorebug, matchup, goal card, recap, replay,
call banners, shootout bug, intermission, opening crests, stats pairs) and 5 videos (replay wipe, the three replay /
EA transitions, and fe/movies/ntsc/rinkside_open.vp6, a new opening that overlay_58 plays).

Its overlays were made from our pack's (the PWHL merge's, tools/content/pwhl_merge.py): each archive keeps every
entry ours has, byte for byte, and its movie script (entry "0") has every instruction of ours, in order, in the same block, plus the new code. That is checked here,
so a later change to our overlays is not lost under theirs: when a check fails the script stops, and the update
must be redone on our new files.

    python tools/content/broadcast_merge.py --ours "<game>/_mods" --broadcast "<update>/game/_mods" --out <folder>

--out gets the 17 files at their _mods paths (put them in the game's _mods: the roster pack carries fe/, the art pack
rendering/). Our startup patches still go on top at every launch (src: branding_assets.cpp `Source()` reads _mods
first): the RinkSide logo redraws (kSlots, kScore*) and the spectating tag (overlay_0, overlay_27).
"""
import argparse
import difflib
import pathlib
import re
import struct
import sys

TOOLS = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(TOOLS / "content"))
sys.path.insert(0, str(TOOLS / "re"))
from ui_patch import big_entries, refpack_decode  # noqa: E402
import apt_disasm  # noqa: E402

OVERLAYS = tuple(f"fe/ion/game/overlays/overlay_{n}.big" for n in (0, 1, 2, 23, 24, 26, 27, 32, 33, 34, 58, 64))
VIDEOS = ("fe/movies/ntsc/replaywipe.vp6", "fe/movies/ntsc/rinkside_open.vp6",
          "rendering/transition/transition_eas.vp6", "rendering/transition/transition_replayin.vp6",
          "rendering/transition/transition_replayout.vp6")
OPENING = ("fe/ion/game/overlays/overlay_58.big", b"fe/movies/ntsc/rinkside_open.vp6")


def entries(raw):
    """{name: bytes} of a BIGF archive, RefPack entries unpacked."""
    out = {}
    for name, off, size in big_entries(raw):
        data = raw[off:off + size]
        if len(data) > 5 and data[1] == 0xFB:
            data = refpack_decode(data)[0]
        out[name] = data
    return out


def script_blocks(path):
    """{owner: [instruction]} of an archive's movie (tools/re/apt_disasm.py), addresses and numbers left out (new
    code moves ours and renumbers jumps, registers sizes and constant indexes)."""
    e = apt_disasm.big_entries(path)
    apt = apt_disasm.Apt(e["0"], e["1"])
    apt.walk()
    out = {}
    for ptr, owner in apt.blocks:
        if owner in out:
            continue
        lines = []
        apt.pool = None
        apt.disasm(ptr, lines)
        out[owner] = [re.sub(r"0x[0-9a-f]+|\b\d+\b", "#", re.sub(r"^[0-9a-f]{6} ", "", ln.strip())) for ln in lines]
    return out


def check_overlay(ours, theirs):
    """(problems, entries added, instructions added); no problem: theirs is ours plus additions."""
    try:
        a, b = entries(ours.read_bytes()), entries(theirs.read_bytes())
        sa, sb = script_blocks(ours), script_blocks(theirs)
    except (ValueError, struct.error, IndexError, KeyError) as e:
        return [f"not a readable Apt archive ({e})"], 0, 0
    problems = []
    if not b.get("0", b"").startswith(b"Apt Data:1:7"):
        problems.append("entry 0 is not an Apt movie")
    for name, data in a.items():
        if name == "0":
            continue
        if name not in b:
            problems.append(f"entry {name} of ours is missing")
        elif b[name] != data:
            problems.append(f"entry {name} differs from ours")
    for owner, lines in sa.items():
        if owner not in sb:
            problems.append(f"script block '{owner}' of ours is missing")
            continue
        ops = difflib.SequenceMatcher(None, lines, sb[owner], autojunk=False).get_opcodes()
        gone = sum(i2 - i1 for tag, i1, i2, _, _ in ops if tag in ("delete", "replace"))
        if gone:
            problems.append(f"script block '{owner}': {gone} of our instructions are not in theirs")
    added = sum(len(v) for v in sb.values()) - sum(len(v) for v in sa.values())
    return problems, len(b) - len(a), added


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--ours", required=True, help="our _mods (the installed roster pack's overlays)")
    ap.add_argument("--broadcast", required=True, help="the update's game/_mods")
    ap.add_argument("--out", required=True, help="folder for the merged files (_mods layout)")
    args = ap.parse_args()
    ours, theirs, out = (pathlib.Path(p) for p in (args.ours, args.broadcast, args.out))

    failed = []
    extra = sorted(str(p.relative_to(theirs)).replace("\\", "/") for p in theirs.rglob("*") if p.is_file())
    unknown = [r for r in extra if r not in OVERLAYS + VIDEOS]
    if unknown:
        failed.append(f"files this script does not know: {unknown}")
    for rel in OVERLAYS + VIDEOS:
        if not (theirs / rel).is_file():
            failed.append(f"{rel}: not in the update")
    for rel in OVERLAYS:
        if not (ours / rel).is_file() or not (theirs / rel).is_file():
            if not (ours / rel).is_file():
                failed.append(f"{rel}: not in --ours")
            continue
        problems, added, grown = check_overlay(ours / rel, theirs / rel)
        failed += [f"{rel}: {p}" for p in problems]
        print(f"{rel}: +{added} entries, +{grown} script instructions{'' if problems else ', all of ours kept'}")
    for rel in VIDEOS:
        p = theirs / rel
        if p.is_file() and p.read_bytes()[:4] != b"MVhd":
            failed.append(f"{rel}: not a VP6 movie (no MVhd)")
    if (theirs / OPENING[0]).is_file() and OPENING[1] not in entries((theirs / OPENING[0]).read_bytes()).get("0", b""):
        failed.append(f"{OPENING[0]} does not play {OPENING[1].decode()}")
    if failed:
        for f in failed:
            print("FAIL:", f)
        return 1
    for rel in OVERLAYS + VIDEOS:
        dst = out / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes((theirs / rel).read_bytes())
    print(f"wrote {len(OVERLAYS) + len(VIDEOS)} files to {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
