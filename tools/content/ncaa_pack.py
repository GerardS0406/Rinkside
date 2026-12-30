"""Build home and away school uniforms from local transparent crests."""

from pathlib import Path
from concurrent.futures import ProcessPoolExecutor
import json
from PIL import Image, ImageDraw, ImageFont, ImageOps, ImageFilter
import echl_pack as e


def programs():
    return json.loads(
        Path(__file__).with_name("data").joinpath("ncaa.json").read_bytes()
    )


def badge(label):
    mark = Image.new("RGBA", (512, 512))
    pen = ImageDraw.Draw(mark)
    pen.ellipse((10, 10, 502, 502), fill="#0b5597", outline="white", width=13)
    for y, size, line in [(214, 126, "NCAA"), (342, 58, label.upper())]:
        font = ImageFont.truetype("arialbd.ttf", size)
        pen.text((256, y), line, font=font, fill="white", anchor="mm")
    return mark


def leagues():
    clubs = programs()
    return [
        dict(
            id=i,
            name=name,
            teams=[c for c in clubs if c["league"] == i],
            badge=badge(label),
        )
        for i, name, label in [(18, "NCAA Men", "Men"), (19, "NCAA Women", "Women")]
    ]


def initialize(config, folder):
    global crests
    crests = folder
    e.init(*config)


def build(config, folder, groups, jobs):
    clubs = [team for group in groups for team in group["teams"]]
    if len(clubs) != 107 or len(set(c["art"] for c in clubs)) != len(clubs):
        raise ValueError("Expected 107 distinct school art IDs")
    for team in clubs:
        path = folder / f"{team['art']}.png"
        if not path.is_file():
            raise FileNotFoundError(path)
    (config[-1] / "previews").mkdir(exist_ok=True)
    with ProcessPoolExecutor(
        jobs, initializer=initialize, initargs=(config, folder)
    ) as pool:
        list(pool.map(make, clubs))


def make(t):
    u = e.u
    kit = e.kit
    mark = Image.open(crests / f"{t['art']}.png").convert("RGBA")
    art = t["art"]
    u.badge = lambda _: mark
    u.build(dict(t, uniforms=[]), e.out, {})
    e.puck(art, mark)
    primary, accent = ["#" + s for s in t["colors"]]
    white = "#f3f4ef"
    style = sum(map(ord, t["code"])) % 4
    for v in range(2):
        base, contrast = (white, primary) if v else (primary, white)
        trim = accent if accent not in ["#f5f6f2", "#f1eeea"] else contrast
        # The two halves of the atlas run in opposite directions at the hem.
        im = Image.new("RGB", (2048, 2048), base)
        p = ImageDraw.Draw(im)
        bands = (
            [(0, 58, contrast), (68, 92, trim), (106, 131, contrast)]
            if style == 0
            else (
                [(54, 75, trim), (81, 165, contrast), (171, 192, trim)]
                if style == 1
                else (
                    [(0, 110, contrast), (110, 141, trim)]
                    if style == 2
                    else [(30, 55, contrast), (65, 90, contrast), (100, 125, contrast)]
                )
            )
        )
        for lo, hi, col in bands:
            for y1, y2 in [(lo, hi), (2047 - hi, 2047 - lo)]:
                p.rectangle((540, y1, 1508, y2), fill=col)
            for a, b in [(120 + lo, 120 + hi), (1928 - hi, 1928 - lo)]:
                p.rectangle((a, 0, b, 2047), fill=col)
        if style in (0, 2):
            for a in (450, 1598):
                p.ellipse((a - 310, 746, a + 312, 1262), fill=contrast if v else trim)
        p.polygon([(882, 1020), (1166, 1020), (1024, 1210)], fill=trim)
        p.polygon(
            [(900, 1020), (1148, 1020), (1024, 1178)], fill=primary if v else "#171a20"
        )
        emblem = ImageOps.contain(
            mark.crop(mark.getbbox()), (356, 325), Image.Resampling.LANCZOS
        )
        outline = Image.new("L", (emblem.width + 24, emblem.height + 24))
        outline.paste(emblem.getchannel("A"), (12, 12))
        im.paste(
            contrast,
            (
                1024 - outline.width // 2,
                1485 - outline.height // 2,
                1024 - outline.width // 2 + outline.width,
                1485 - outline.height // 2 + outline.height,
            ),
            outline.filter(ImageFilter.MaxFilter(17)),
        )
        im.paste(emblem, (1024 - emblem.width // 2, 1485 - emblem.height // 2), emblem)
        sock = Image.new("RGB", (1024, 512), base)
        p = ImageDraw.Draw(sock)
        for lo, hi, col in bands:
            p.rectangle((0, 205 + lo, 1023, 205 + hi), fill=col)
        pants = tuple(bytes.fromhex(t["colors"][0]))
        jersey, preview = e.surfaces(im, sock, pants, False)
        preview.save(e.out.parent / "previews" / f"{art}_{v}.png")
        fe = Image.new("RGBA", (256, 256))
        fe.alpha_composite(preview.resize((132, 200), 1), (62, 9))
        layers = {
            k: (*pic.size, pic.convert("RGBA").tobytes())
            for k, pic in dict(
                jersey_cm=jersey,
                sock_cm=sock,
                pant_cm=Image.new("RGB", (512, 512), pants),
                fe=fe,
            ).items()
        }
        for rel, data in kit.build_kit(
            kit.Kit(0, 324, v), kit.Kit(0, art, v), layers, log=None
        ).items():
            u.write(e.out / rel, data)
