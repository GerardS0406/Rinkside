"""A community jersey pack ("360", 2026-12) as our jerseys, the Hometown Remix ones kept.

The pack is a drag-and-drop `game/_mods` folder made on our roster (every roster table but three is byte-identical
to the shipped one): 1,897 picture and texture files (fe/ion/artassets/jerseys, rendering/{jersey,pant,sock,logo})
and its own db/nhlng.db, whose stockteamjerseys (wgjx) lists the jerseys and whose stockteamequipmenttable (vbHh)
colours the gear to match. Its roster dropped the Hometown Remix rows (tools/content/hometown_remix.py), and for six
teams it uses the remix's version number for a jersey of its own. So:

  * every pack file goes to --out (the same paths under _mods);
  * a team whose remix version the pack took (a pack file on a remix path, or a pack row at that version) gets the
    remix at the lowest version no row and no file of any root (_compiled, _mods, pack) uses. Its texture files are
    renamed inside too (the game finds a raster by name, `jersey_1_<team>_<version>_cm`): the header of a file of the
    same kind whose version is as long as the new one, with that version written in, and every raster copied from
    the remix file (tools/content/rx2.py Rx2.copy; same size, format and place, checked);
  * the roster is ours with the pack's wgjx and vbHh: ours gets the pack's rows, then the 32 remix rows (our values,
    the new version where it moved, the team's next jerseyindex). vbHh: rows of a team the pack lists none of stay
    ours (the pack wrote over the custom teams' ones). ttOk (the pack changed 11 audio ids) stays ours;
  * a pack row named by the season text (locstring 6, "Vintage_<style>_<art>_<variant>") that has no text, or whose
    text is the remix's name (the six moved versions), is named Alternate (locstring 2): the pack carries no texts;
  * a row whose jersey texture no root has is left out (the pack lists 7, which would play as a blank jersey);
    one missing only its menu picture stays (3). Each team's jerseyindex is numbered 0.. again;
  * "Hometown Remix" goes into every text file for the moved versions (not nhl_lng_lg, which the game never reads).

Nothing is written into --game: --out holds only what changes (files, db/nhlng.db, fe/loc/*.db) and is copied into
_mods when the roster and art packs are built. Run after tools/content/hometown_remix.py (its rows must be in the
roster); do not run hometown_remix.py on the result, which would put the remix back on the pack's six versions.

    python tools/content/jersey_pack.py --game "<...>/game" --puckpeak <puckpeak repo> --pack <pack folder> --out <dir>
"""
import argparse
import collections
import json
import pathlib
import re
import shutil

import hometown_remix as remix
import roster_default
import rx2

JERSEYS, EQUIPMENT, TEAMS_TABLE = "wgjx", "vbHh", "ttOk"
TAKEN = {JERSEYS, EQUIPMENT}            # the pack's tables
KEPT = {TEAMS_TABLE: {"audioid"}}       # ours kept; the pack may differ only in these fields
VINTAGE, ALTERNATE = 6, 2
FILLER = 255                            # vbHh rows of no team
SKIPPED_LOC = ("nhl_lng_lg.db",)
ID = re.compile(rb"(?<=_)(1_\d+_\d+)(?=[_.])")


def kinds(team, v):
    """{rel path: kind} of a jersey version's files (the remix's five)."""
    return {rel: rel.rsplit("/", 1)[0] + "/" + re.sub(r"\d+_\d+_\d+", "{}", rel.rsplit("/", 1)[1])
            for rel in remix.pack_files(team) for rel in [rel.replace(f"_{remix.STYLE}_{team}_{remix.variant(team)}",
                                                                      f"_{remix.STYLE}_{team}_{v}")]}


def pack_root(path):
    for cand in (path, path / "360", path / "_mods", path / "game" / "_mods"):
        if (cand / "rendering").is_dir() and (cand / "nhlng.db").is_file():
            return cand
    raise SystemExit(f"{path}: no rendering folder with nhlng.db next to it")


def pack_files(root):
    return sorted(p.relative_to(root).as_posix() for p in root.rglob("*") if p.is_file() and p.name != "nhlng.db")


def check_tables(ours, theirs):
    """Every table but the pack's two and ttOk byte-equal; ttOk only in KEPT fields."""
    problems = []
    if sorted(ours.tables) != sorted(theirs.tables):
        problems.append("table lists differ")
    for name in ours.tables:
        a, b = ours.tables[name], theirs.tables.get(name)
        if b is None:
            continue
        if a.field_defs != b.field_defs or a.max_rec != b.max_rec or a.rec_len != b.rec_len:
            problems.append(f"{name}: layout differs")
            continue
        if name in TAKEN:
            continue
        if a.cur_rec != b.cur_rec:
            problems.append(f"{name}: {a.cur_rec} rows, pack {b.cur_rec}")
            continue
        n = a.cur_rec * a.rec_len
        if a.records[:n] == b.records[:n]:
            continue
        allowed = {a.field(f).name for f in KEPT.get(name, ())}
        for i in range(a.cur_rec):
            for f in a.fields:
                if f not in allowed and a.get(i, f) != b.get(i, f):
                    problems.append(f"{name} row {i}: {f} {a.get(i, f)} -> {b.get(i, f)}")
    if problems:
        raise SystemExit("the pack's roster is not ours apart from its jerseys:\n  " + "\n  ".join(problems[:20]))


def remix_rows(t):
    """{team: row dict} of our Hometown Remix rows."""
    F = remix.F
    out = {}
    for i in range(t.cur_rec):
        team = t.get(i, F["team"])
        if (team in remix.TEAMS and t.get(i, F["art"]) == team and t.get(i, F["style"]) == remix.STYLE
                and t.get(i, F["variant"]) == remix.variant(team) and t.get(i, F["word"]) == remix.VINTAGE_WORD):
            out[team] = t.row(i)
    missing = sorted(set(remix.TEAMS) - set(out))
    if missing:
        raise SystemExit(f"our roster has no Hometown Remix row for teams {missing}: run hometown_remix.py first")
    return out


def used_versions(roots, t, team):
    """Versions of art `team`, style 1 that a row or a file of any root uses."""
    F = remix.F
    used = {t.get(i, F[k]) for i in range(t.cur_rec) for k in ("variant", "fevariant")
            if t.get(i, F["art"]) == team and t.get(i, F["style"]) == remix.STYLE}
    pat = re.compile(rf"_{remix.STYLE}_{team}_(\d+)(?:_cm)?\.(?:rx2|big)$")
    for root in roots:
        for d in ("rendering/jersey", "rendering/pant", "rendering/sock", "fe/ion/artassets/jerseys"):
            if (root / d).is_dir():
                used |= {int(m.group(1)) for p in (root / d).iterdir() for m in [pat.search(p.name)] if m}
    return used


def shape(r):
    return {n: {k: v for k, v in d.items() if k not in ("name",)} for n, d in r.rasters.items()}


def renamed(raw, old, new, kind, roots):
    """`raw` (a texture file of version id `old`, e.g. 1_4_9) as version `new`: a same-kind file's header whose
    version id is as long, rasters copied from `raw`."""
    src = rx2.Rx2(raw)
    want = shape(src)
    want_n = {n.replace(old, "#"): d for n, d in want.items()}
    folder, pattern = kind.split("/")[:-1], kind.split("/")[-1]
    rx = re.compile("^" + re.escape(pattern).replace(r"\{\}", r"(1_\d+_\d+)") + "$")
    for root in roots:
        d = root.joinpath(*folder)
        if not d.is_dir():
            continue
        for p in sorted(d.iterdir()):
            m = rx.match(p.name)
            if not m or len(m.group(1)) != len(new) or p.stat().st_size != len(raw):
                continue
            tid = m.group(1)
            cand = bytearray(p.read_bytes())
            try:
                tr = rx2.Rx2(bytes(cand))
            except rx2.Rx2Error:
                continue
            if {n.replace(tid, "#"): d for n, d in shape(tr).items()} != want_n:
                continue
            hs = tr.header
            head = bytes(cand[:hs])
            head = ID.sub(lambda mm: new.encode() if mm.group(1) == tid.encode() else mm.group(1), head)
            if tid.encode() in head:
                continue
            out = rx2.Rx2(head + bytes(cand[hs:]))
            for n in src.rasters:
                out.copy(n.replace(old, new), src, n)
            got = out.build()
            check = rx2.Rx2(got)
            if ({n.replace(new, "#"): d for n, d in shape(check).items()} != want_n
                    or any(got[check.rasters[n.replace(old, new)]["at"]:][:src.rasters[n]["size"]]
                           != raw[src.rasters[n]["at"]:][:src.rasters[n]["size"]] for n in src.rasters)
                    or old.encode() in got[:hs]):
                continue
            return got, p
    raise SystemExit(f"{kind.format(old)}: no file of the same kind and layout with a version as long as {new}")


def move_remix(game, roots, team, old_v, new_v):
    """{rel: bytes} of the remix files of `team` as version `new_v`."""
    old, new = f"{remix.STYLE}_{team}_{old_v}", f"{remix.STYLE}_{team}_{new_v}"
    files, templates = {}, {}
    for rel, kind in kinds(team, old_v).items():
        raw = (game / "_mods" / rel).read_bytes()
        target = rel.replace(f"_{old}", f"_{new}")
        if rel.endswith(".big"):
            if old.encode() in raw:
                raise SystemExit(f"{rel}: holds its version id; renaming the file alone is not enough")
            files[target] = raw
            continue
        files[target], templates[target] = renamed(raw, old, new, kind, roots)
    return files, templates


def drop_textureless(t, roots):
    """Removes rows whose jersey texture no root has (the pack lists 7: a blank jersey in game), then numbers each
    team's jerseyindex 0.. again in the old order. A row missing only its menu picture stays (it plays)."""
    F = remix.F
    have = set()
    for root in roots:
        if (root / "rendering" / "jersey").is_dir():
            have |= {p.name for p in (root / "rendering" / "jersey").iterdir()}
    dropped = []
    for i in reversed(range(t.cur_rec)):
        name = f"texlib_{t.get(i, F['style'])}_{t.get(i, F['art'])}_{t.get(i, F['variant'])}.rx2"
        if name in have:
            continue
        if t.get(i, F["default"]):
            raise SystemExit(f"team {t.get(i, F['team'])}: its default jersey has no texture ({name})")
        dropped.append((t.get(i, F["team"]), name))
        t.delete_record(i)
    teams = collections.defaultdict(list)
    for i in range(t.cur_rec):
        teams[t.get(i, F["team"])].append(i)
    for rows in teams.values():
        for n, i in enumerate(sorted(rows, key=lambda i: t.get(i, F["index"]))):
            t.set(i, F["index"], n)
    return sorted(dropped)


def merge_roster(ours, theirs, rows, moved, text, roots):
    """`ours` gets the pack's wgjx/vbHh, the remix rows (moved versions applied) and Alternate for unnamed season
    rows. `text` is our English text file (loc.LocFile). Returns a report."""
    F = remix.F
    old_eq = ours.tables[EQUIPMENT]
    kept_eq = collections.defaultdict(list)
    for i in range(old_eq.cur_rec):
        kept_eq[old_eq.get(i, "team")].append(old_eq.record_bytes(i))
    for name in TAKEN:
        a, b = ours.tables[name], theirs.tables[name]
        a.records[:] = b.records
        a.cur_rec = b.cur_rec
    eq = ours.tables[EQUIPMENT]
    listed = {eq.get(i, "team") for i in range(eq.cur_rec)}
    filler = [i for i in range(eq.cur_rec) if eq.get(i, "team") == FILLER]
    back = {team: recs for team, recs in kept_eq.items() if team != FILLER and team not in listed}
    for team, recs in sorted(back.items()):
        for rec in recs:
            if not filler:
                raise SystemExit(f"{EQUIPMENT}: no filler row left for team {team}'s gear")
            i = filler.pop(0)
            index = eq.get(i, "index")
            a = i * eq.rec_len
            eq.records[a:a + eq.rec_len] = rec
            eq.set(i, "index", index)
    t = ours.tables[JERSEYS]
    dropped = drop_textureless(t, roots)
    alternate = []
    for i in range(t.cur_rec):
        if t.get(i, F["word"]) != VINTAGE:
            continue
        key = f"Vintage_{t.get(i, F['style'])}_{t.get(i, F['art'])}_{t.get(i, F['variant'])}"
        if not text.get(key) or text.get(key) == remix.NAME:
            t.set(i, F["word"], ALTERNATE)
            alternate.append((t.get(i, F["team"]), key))
    added = []
    for team in remix.TEAMS:
        row = dict(rows[team])
        v = moved.get(team, remix.variant(team))
        index = max((t.get(i, F["index"]) for i in range(t.cur_rec) if t.get(i, F["team"]) == team), default=-1) + 1
        if index >= 32:
            raise SystemExit(f"team {team}: no jersey index left")
        row.update({F["variant"]: v, F["fevariant"]: v, F["index"]: index})
        t.add_record(row)
        added.append((team, v, index))
    return {"equipment_kept_teams": sorted(back), "alternate": alternate, "remix_rows": added, "dropped": dropped}


def write_texts(gloc, out, keys):
    """`keys` into every text file of `gloc` (fe/loc) that lacks them; written to `out`/fe/loc."""
    from legacy_roster.art import loc
    written = []
    for path in sorted(gloc.glob("nhl_*.db")):
        if path.name in SKIPPED_LOC:
            continue
        raw = path.read_bytes()
        text = loc.LocFile(raw)
        if all(text.get(k) == v for k, v in keys.items()):
            continue
        before = {e[1]: e[2] for e in text.entries if e[1]}
        for k, v in keys.items():
            text.set(k, v)
        built = roster_default.build_in_place(text, raw)
        if built is None:
            raise SystemExit(f"{path.name}: the name needs a character this file cannot store")
        check = loc.LocFile(built)
        assert all(check.get(k) == v for k, v in {**before, **keys}.items())
        (out / "fe" / "loc").mkdir(parents=True, exist_ok=True)
        (out / "fe" / "loc" / path.name).write_bytes(built)
        written.append(path.name)
    return written


def run(game, pack, out, puckpeak):
    tdb = roster_default.load_puckpeak(puckpeak)[3]
    from legacy_roster.art import loc
    mods = game / "_mods"
    ours = roster_default.parse_db(tdb, (mods / "db" / "nhlng.db").read_bytes())
    theirs = roster_default.parse_db(tdb, (pack / "nhlng.db").read_bytes())
    check_tables(ours, theirs)
    rows = remix_rows(ours.tables[JERSEYS])
    files = pack_files(pack)
    roots = [pack, mods, game / "_compiled"]
    pt = theirs.tables[JERSEYS]
    F = remix.F
    moved, new_files, templates = {}, {}, {}
    for team in remix.TEAMS:
        v = remix.variant(team)
        on_path = [rel for rel in kinds(team, v) if rel in files]
        in_rows = any(pt.get(i, F["art"]) == team and pt.get(i, F["style"]) == remix.STYLE
                      and pt.get(i, F["variant"]) == v for i in range(pt.cur_rec))
        if not on_path and not in_rows:
            continue
        free = next(n for n in range(64) if n not in used_versions(roots, pt, team))
        moved[team] = free
        got, tpl = move_remix(game, roots, team, v, free)
        new_files.update(got)
        templates.update({k: str(p) for k, p in tpl.items()})
    if out.exists():
        shutil.rmtree(out)
    for rel in files:
        dst = out / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(pack / rel, dst)
    for rel, raw in new_files.items():
        if rel in files:
            raise SystemExit(f"{rel}: the moved remix would land on a pack file")
        (out / rel).parent.mkdir(parents=True, exist_ok=True)
        (out / rel).write_bytes(raw)
    english = loc.LocFile((mods / "fe" / "loc" / "nhl_eng_us.db").read_bytes())
    report = merge_roster(ours, theirs, rows, moved, english, [out] + roots)
    built = ours.build_db()
    check = roster_default.parse_db(tdb, built)
    assert check.tables[JERSEYS].cur_rec == ours.tables[JERSEYS].cur_rec
    (out / "db").mkdir(parents=True, exist_ok=True)
    (out / "db" / "nhlng.db").write_bytes(built)
    keys = {f"Vintage_{remix.STYLE}_{t}_{v}": remix.NAME for t, v in moved.items()}
    report["texts"] = write_texts(mods / "fe" / "loc", out, keys)
    report.update(moved={str(t): [remix.variant(t), v] for t, v in moved.items()}, templates=templates,
                  pack_files=len(files), moved_files=sorted(new_files))
    (out.parent / f"{out.name}-report.json").write_text(json.dumps(report, indent=1), encoding="utf-8")
    print(f"{len(files)} pack files, {len(new_files)} remix files moved, roster + {len(report['texts'])} text files")
    for t, v in sorted(moved.items()):
        print(f"  team {t:2}: Hometown Remix version {remix.variant(t)} -> {v}")
    print(f"  {len(report['alternate'])} unnamed pack jerseys named Alternate; "
          f"gear rows kept for teams {report['equipment_kept_teams']}")
    print(f"  {len(report['dropped'])} pack jerseys without a texture left out: {report['dropped']}")
    print(f"report: {out.parent / (out.name + '-report.json')}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--game", required=True, help="the game folder (holds _compiled and _mods); only read")
    ap.add_argument("--puckpeak", required=True, help="the Puck Peak roster updater repo (table and text code)")
    ap.add_argument("--pack", required=True, help="the jersey pack folder (rendering/, fe/, nhlng.db)")
    ap.add_argument("--out", required=True, help="folder for the files that change (laid out as _mods)")
    args = ap.parse_args()
    game, out = pathlib.Path(args.game).resolve(), pathlib.Path(args.out).resolve()
    if game in out.parents or out == game:
        raise SystemExit("--out must not be inside --game")
    run(game, pack_root(pathlib.Path(args.pack).resolve()), out, args.puckpeak)


if __name__ == "__main__":
    main()
