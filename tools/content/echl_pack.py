"""Build the Play Now ECHL overlay from an expanded save and local uniform sources."""

import argparse
import hashlib
import json
import os
import struct
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

DATABASE = "9760446376DB9A2550B24CC11F3848342C29ED17865E0C02F0B2492BDB3FB754"
SCREEN = "5f99d391ec1a403144b1b0ddd1f47f62ef40b5121890dc20a6af03ce471bb673"
clubs = json.loads(Path(__file__).with_name("data").joinpath("echl.json").read_bytes())


def init(game, workshop, assets, stage):
    """Initialize the owner's installed Workshop codecs once per worker."""
    global u, kit, W, out, pose, y, x, gray, light
    os.environ["RINKSIDE_GAME"] = str(game)
    sys.path[:0] = [str(workshop), str(workshop / "Reference")]
    import uniforms as u

    kit = u.kit
    u.R = stage
    W = assets
    out = stage / "art"
    pose = Image.open(W / "menu-preview.png").convert("RGBA")
    pose = pose.crop(
        pose.getchannel("A").point(lambda a: 255 if a > 30 else 0).getbbox()
    ).resize((759, 1145), 1)
    y, x = np.indices((1145, 759))
    gray = np.asarray(pose, dtype=float)[:, :, :3] @ [0.31, 0.52, 0.17]
    cloth = Image.fromarray(
        np.where((gray < 73) & (gray > 14), gray, 31).astype("uint8")
    ).filter(ImageFilter.GaussianBlur(7))
    light = np.clip(0.74 + np.array(cloth, dtype=float) / 117, 0.72, 1.25)[..., None]


def trenton(mark, v):
    dark = (15, 42, 78)
    white = (238, 239, 240)
    red = (181, 34, 49)
    base, shoulder = (white, dark) if v else (dark, white)
    im = Image.new("RGB", (2048, 2048), base)
    d = ImageDraw.Draw(im)
    for a, b, col in [
        (0, 155, shoulder),
        (155, 172, red),
        (890, 1120, red),
        (902, 1108, shoulder),
        (1900, 1916, red),
        (1916, 2048, shoulder),
    ]:
        d.rectangle((0, a, 2047, b), fill=col)
    for z in [389, 1659]:
        for width, color in [
            (77, red),
            (61, base),
            (48, shoulder),
            (16, (152, 163, 182)),
        ]:
            d.line((z, 155, z, 1690), color, width)
    d.ellipse((917, 938, 1131, 1215), fill=(12, 17, 30), outline=white, width=22)
    im = im.convert("RGBA")
    u.crest(im, mark, (1024, 1480), 334)
    return im.convert("RGB")


def gear(folder, base):
    for f in sorted(folder.glob("sock*.dds")):
        im = Image.open(f).convert("RGB").resize((512, 512), 1)
        probe = np.array(im.resize((12, 24)))
        if (
            np.abs(probe[3, 2].astype(int) - base).mean() < 38
            and np.max(np.ptp(probe[:, 2].astype(float), axis=0)) > 15
        ):
            return im.crop((0, 144, 512, 482)).resize((1024, 512), 1)
    return None


def sample(a, xx, yy):
    h, w = a.shape[:2]
    return a[
        np.clip((yy * h).astype(int), 0, h - 1), np.clip((xx * w).astype(int), 0, w - 1)
    ]


def surfaces(im, sock, pants):
    a = np.asarray(im)
    # Map the source torso, collar and arm strips into the older jersey UV islands.
    j, i = np.indices((1024, 1024)) / 1024
    uvx = np.interp(
        i,
        [0, 0.124, 0.174, 0.217, 0.24, 0.5, 0.76, 0.783, 0.826, 0.876, 1],
        [0, 0.105, 0.19, 0.257, 0.301, 0.5, 0.699, 0.743, 0.81, 0.895, 1],
    )
    uvy = np.interp(
        j,
        [0, 0.06, 0.1, 0.407, 0.51, 0.621, 0.736, 0.87, 0.937, 1],
        [0, 0.029, 0.069, 0.40, 0.49, 0.592, 0.73, 0.88, 0.957, 1],
    )
    sleeve = (i < 0.24) | (i > 0.76)
    uv_y = np.where(sleeve, np.clip((j - 0.282) * 1.22 + 0.17, 0.17, 0.684), uvy)
    jersey = Image.fromarray(sample(a, uvx, uv_y))
    # Project the same fabric onto the Hometown Remix mannequin.
    left = np.minimum(x, 758 - x)
    arm = (left < 231 - np.maximum(y - 164, 0) * 0.12) & (y > 103) & (y < 432)
    hem = y + 10 * ((x - 379) / 230) ** 2
    front_x = np.clip(0.5 + (x - 379) / 1410, 0.30, 0.70)
    front_y = np.interp(
        hem,
        [0, 78, 145, 270, 396, 510, 542],
        [0.44, 0.585, 0.625, 0.725, 0.838, 0.959, 0.994],
    )
    palette = sample(a, front_x, front_y)
    arm_x = np.interp(
        y - 0.52 * left, [-20, 90, 190, 260, 390], [0.30, 0.25, 0.19, 0.127, 0.07]
    )
    palette[arm] = sample(
        a,
        np.where(x < 380, arm_x, 1 - arm_x),
        np.clip(0.49 - (left - 122) / 550, 0.325, 0.63),
    )[arm]
    palette[(y > 542) & (y < 800)] = pants
    legs = sample(np.asarray(sock), x / 759, np.clip((y - 795) / 350, 0, 1))
    palette[y >= 800] = legs[y >= 800]
    palette[(y < 62) & (x > 296) & (x < 462) & (gray < 14)] = [12, 15, 21]
    preview = Image.fromarray(np.clip(palette * light, 0, 255).astype("uint8"))
    preview.putalpha(pose.getchannel("A"))
    return jersey, preview


def make(team):
    art = team["art"]
    code = team["code"]
    mark = Image.open(W / "logos" / (code + ".png")).convert("RGBA")
    u.badge = lambda t: mark
    u.build(dict(team, uniforms=[]), out, {})
    for v, spec in enumerate(team["kits"]):
        source = W / "echl" / spec if spec else None
        folder = source.parent if spec else W / "echl"
        im = Image.open(source).convert("RGB") if source else trenton(mark, v)
        base = np.array(
            max(im.resize((100, 100)).crop((32, 60, 68, 89)).getcolors(1200))[1],
            dtype=int,
        )
        islight = v == 1
        sock = gear(folder, base)
        if sock is None:
            sock = (
                im.crop(
                    (
                        int(im.width * 0.091),
                        int(im.height * 0.36),
                        int(im.width * 0.33),
                        int(im.height * 0.39),
                    )
                )
                .rotate(90, expand=True)
                .resize((1024, 512), 1)
            )
        pants = (15, 42, 78) if code == "TRE" else (24, 24, 28)
        for f in sorted(folder.glob("pant*.dds")):
            if Image.open(f).width < 1024:
                continue
            p = Image.open(f).convert("RGB").resize((8, 8))
            tone = np.array(p, dtype=int).reshape(-1, 3)
            m = np.median(tone, axis=0)
            if (
                m.mean() < 92
                and not (m[0] > 78 and m[1] > 78 and m[2] < 32)
                and m.max() > 10
                and m[1] < max(m[0], m[2]) + 36
                and np.median(np.abs(tone - m)) < 9
            ):
                pants = tuple(map(int, m))
                break
        jersey, preview = surfaces(im, sock, pants)
        path = out.parent / "previews" / f"{art}_{v}.png"
        path.parent.mkdir(exist_ok=True)
        preview.save(path)
        fe = Image.new("RGBA", (256, 256))
        fe.alpha_composite(preview.resize((132, 200), 1), (62, 9))
        images = dict(
            jersey_cm=jersey,
            sock_cm=sock,
            pant_cm=Image.new("RGB", (512, 512), pants),
            fe=fe,
        )
        layers = {
            k: (*pic.size, pic.convert("RGBA").tobytes()) for k, pic in images.items()
        }
        for rel, data in kit.build_kit(
            kit.Kit(0, 324, int(islight)), kit.Kit(0, art, v), layers, log=None
        ).items():
            u.write(out / rel, data)
        print(code, v, base, pants, flush=True)


def screen(game):
    import menu, names

    path = game / "_mods/fe/ion/game/screens/playnow/01_selectteams08.big"
    if hashlib.sha256(path.read_bytes()).hexdigest() != SCREEN:
        raise ValueError("Unsupported Play Now screen")

    # Use the PWHL screen's existing array and pair the league label with
    # the same team list in the picker and random-team shortcut.
    def extend(d, ins):
        add = menu.Code(0x2DA6C, d)
        logo = menu.Code(0x2DC6C, d)
        teams = menu.Code(0x331A8, d)
        key = menu.num(17)
        add.emit(key + d[0x2DA6F:0x2DA74])
        add.string("push")
        add.emit(b"\x52\x17")
        logo.emit(d[0x2DC6C:0x2DC73] + key + b"\x49\x12")
        j = logo.jump(0x9D)
        logo.emit(b"\x74")
        logo.string("ECHL")
        logo.emit(key + d[0x2DC8B:0x2DC91])
        logo.jump(0x99, 0x2DCBC)
        logo.here(j)
        teams.emit(menu.reg(5) + key + b"\x49\x12")
        j = teams.jump(0x9D)
        for t in reversed(clubs):
            teams.emit(menu.num(t["team"]))
        teams.emit(menu.num(len(clubs)) + b"\x42\x3e")
        teams.here(j)
        random = menu.Code(0x319BF, d)
        random.emit(d[0x319BF:0x319C0] + key + b"\x49")
        random.jump(0x9D, 0x319CC)
        return {a.o: a for a in (add, logo, teams, random)}

    menu.R = names.R = out.parent
    names.SOURCE = game / "_mods"
    names.build_names([dict(teams=clubs)])
    menu.badge = lambda team: Image.open(W / "league.png").convert("RGBA")
    menu.logos([dict(id=17, name="ECHL")])
    u.write(out / path.relative_to(game / "_mods"), menu.modify(path, extend))


def overlay(game, suite_dir, roster):
    sys.path.insert(0, str(suite_dir))
    import workshop_leagues as wl
    from legacy import (
        LegacyDatabase,
        TEAM,
        ROSTER,
        BIO,
        SKATER,
        GOALIE,
        EQUIPMENT,
        GOALIE_EQUIPMENT,
        LINK,
        FREE_AGENTS,
    )
    from offline import OfflineRoster

    sys.path.remove(str(suite_dir))
    metadata = game / "_mods/db/nhlng-meta.xml"
    raw = (game / "_mods/db/nhlng.db").read_bytes()
    if hashlib.sha256(raw).hexdigest().upper() != DATABASE:
        raise ValueError("Unsupported base DB")
    payload = roster.read_bytes()
    q = LegacyDatabase(OfflineRoster(payload).db, metadata)
    d = LegacyDatabase(raw, metadata)
    q.verify()
    d.verify()
    ids = {club["team"] for club in clubs}
    mapping = {team: art for team, (league, art) in wl.clubs(q).items() if league == 17}
    if mapping != {c["team"]: c["art"] for c in clubs}:
        raise ValueError("Expected 30 ECHL clubs")
    wl.validate(q, q)
    jerseys = "stockteamjerseys"
    for team, art in mapping.items():
        variants = sorted(
            tuple(
                q.get(jerseys, i, field)
                for field in ("teamartid", "variant", "fevariant", "islightcolor")
            )
            for i in q.rows(jerseys)
            if q.get(jerseys, i, "teamid") == team
        )
        if variants != [(art, 0, 0, 0), (art, 1, 1, 1)]:
            raise ValueError(f"Expected home and away only for team {team}")
    # Only append expansion records. Transfers, new ratings, contracts and
    # updated lines for existing players travel in the separate RosterFile.
    source = LegacyDatabase(raw, metadata)
    for t in [
        TEAM,
        "exhibitionteamstrategies",
        "stockteamjerseys",
        "stockteamequipmenttable",
    ]:
        start = len(list(d.rows(t)))
        used = len(list(q.rows(t)))
        extra = 60 if t == jerseys else 120 if t == "stockteamequipmenttable" else 30
        if used != start + extra or used > d.tables[t].capacity:
            raise ValueError(f"Unexpected expansion count for {t}")
        if any(q.record(t, i) != d.record(t, i) for i in d.rows(t)):
            raise ValueError(f"Roster was built against a different {t} baseline")
        for i in range(start, used):
            d.set(t, i, {}, template=q.record(t, i))
        struct.pack_into(">HHH", d.data, d.tables[t].start + 22, used, 0, 65535)
    assigned = {
        q.get(BIO, i, "game_id") for i in q.rows(BIO) if q.get(BIO, i, "team") in ids
    }
    for t in [BIO, SKATER, GOALIE, EQUIPMENT, GOALIE_EQUIPMENT]:
        have = d.index(t, "game_id")
        for p, i in q.index(t, "game_id").items():
            if p in assigned and p not in have:
                d.append(t, {}, template=q.record(t, i))
    links = d.index(LINK, "index")
    updated = q.index(LINK, "index")
    already = {d.get(ROSTER, r, "playerindex") for r in d.rows(ROSTER)} | set(
        d.index(FREE_AGENTS, "playerindex")
    )
    alternate = iter(sorted(set(range(30000, 40000)) - links.keys() - updated.keys()))
    for i in q.rows(ROSTER):
        if q.get(ROSTER, i, "team") in ids:
            k = q.get(ROSTER, i, "playerindex")
            p = q.get(LINK, updated[k], "playerid")
            if p not in assigned:
                raise ValueError("Unassigned ECHL player")
            if k not in links:
                links[k] = d.append(LINK, {}, template=q.record(LINK, updated[k]))
            if d.get(LINK, links[k], "playerid") != p:
                raise ValueError("Unrelated stock player link")
            if k in already:
                k = next(alternate)
                d.append(LINK, dict(index=k, playerid=p, table=0))
            d.append(ROSTER, dict(playerindex=k), template=q.record(ROSTER, i))
    for t in source.tables:
        if any(source.record(t, i) != d.record(t, i) for i in source.rows(t)):
            raise ValueError(f"Changed original {t} record")
    result = d.finish(source)
    wl.verify_save_layout(q, d)
    u.write(out / "db/nhlng.db", result)
    u.write(out.parent / "RosterFile", payload)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("game", "workshop", "suite", "assets", "roster", "out"):
        parser.add_argument(
            "--" + flag, required=True, type=lambda s: Path(s).resolve()
        )
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if args.out == args.game or args.game in args.out.parents:
        raise ValueError("Use a separate staging folder")
    args.out.mkdir(parents=True, exist_ok=False)
    config = (args.game, args.workshop, args.assets, args.out)
    init(*config)
    overlay(args.game, args.suite, args.roster)
    screen(args.game)
    with ProcessPoolExecutor(args.jobs, initializer=init, initargs=config) as pool:
        list(pool.map(make, clubs))
    (args.out / "art").rename(args.out / "_mods")
    print("Built 30 ECHL teams and 60 uniforms in", args.out)


if __name__ == "__main__":
    main()
