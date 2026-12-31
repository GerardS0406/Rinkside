"""Builds the main menu's animated players (shared/media/menu_players.cpp).

    python tools/content/menu_players.py --clips <folder> --shadows <02 player shadows.png> \
        --ffmpeg <ffmpeg.exe with libvpx> --out shared/assets/branding/dark [--still]

The source clips (VP9 with alpha) show a still player with moving paint strokes and ice spray.
Each player is laid out on the menu's 1918 x 1078 design stage with shadows under the skates;
the part of the stage the players use becomes one looping clip, 12 s a player, with a
dissolve between them. Each frame has the colour in its upper half and the alpha in its lower
half. The colour continues past the player's outline, so filtering cannot pull in a dark edge.
"""
import argparse
import pathlib
import subprocess
import tempfile
import zlib

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

STAGE = (1918, 1078)
BOX = (544, 48, 1280, 896)  # kept in sync with kPlayers in native_menu_arena.inc
FPS, SECONDS, FADE = 30, 12, 15
# name, clip size, scale, stage position, shadows (centre x, y, width)
PLAYERS = [
    ("Datsyuk", (838, 774), 1.13, (699, 82), None),
    ("McDavid", (1278, 900), 1.06, (520, 80), [(768, 834, 170), (882, 848, 180)]),
    ("McKenna", (1494, 728), 0.97, (330, 184), [(708, 824, 160), (848, 850, 180)]),
    ("Demidov", (1346, 904), 0.95, (220, 52), [(850, 866, 150), (952, 860, 130)]),
]


def shadow_layer(spots, art):
    """The supplied shadows belong to the first player; the others get matching ones."""
    layer = Image.new("RGBA", STAGE)
    if spots is None:
        layer.paste(Image.open(art).convert("RGBA"), (690, 815))
        return layer
    mask = Image.new("L", STAGE)
    draw = ImageDraw.Draw(mask)
    for x, y, w in spots:
        draw.ellipse((x - w * .4, y - 9, x + w * .4, y + 9), fill=200)
    wide = mask
    for _ in range(3):
        wide = wide.filter(ImageFilter.BoxBlur((11, 4)))
    layer = Image.new("RGBA", STAGE, (10, 18, 52, 255))
    layer.putalpha(wide)
    return layer


def premultiplied(image):
    a = np.asarray(image.crop((BOX[0], BOX[1], BOX[0] + BOX[2], BOX[1] + BOX[3])).convert("RGBa"))
    return a.astype(np.float32)


def frames(args, name, size, scale, at, shadow, count):
    clip = args.clips / f"{name}_Player_With_Paint.webm"
    w, h = size
    pipe = subprocess.Popen([args.ffmpeg, "-v", "error", "-threads", "4", "-c:v", "libvpx-vp9", "-i", str(clip), "-r", str(FPS),
                             "-frames:v", str(count), "-pix_fmt", "rgba", "-f", "rawvideo", "-"],
                            stdout=subprocess.PIPE)
    ramp = np.clip((np.arange(BOX[2]) + BOX[0] - 560) / 110, 0, 1).astype(np.float32)
    ramp = (ramp * ramp * (3 - 2 * ramp))[None, :, None]  # spray fades out before the menu text
    for _ in range(count):
        raw = pipe.stdout.read(w * h * 4)
        if len(raw) < w * h * 4:
            break
        rgba = np.frombuffer(raw, np.uint8).reshape(h, w, 4).copy()
        a = rgba[..., 3].astype(np.float32)
        rgba[..., 3] = np.clip((a - 5) * 255 / 245, 0, 255)  # codec noise in clear and solid areas
        img = Image.fromarray(rgba, "RGBA").convert("RGBa")
        img = img.resize((round(w * scale), round(h * scale)), Image.LANCZOS)
        layer = Image.new("RGBa", STAGE)
        layer.paste(img, at)
        c = np.asarray(layer.crop((BOX[0], BOX[1], BOX[0] + BOX[2], BOX[1] + BOX[3]))).astype(np.float32)
        yield (c + shadow * (1 - c[..., 3:] / 255)) * ramp
    pipe.stdout.close()
    pipe.wait()


def packed(p):
    """Straight colour above, alpha below. Clear texels take the colour of their surroundings."""
    a = p[..., 3]
    levels, cur = [], p
    while min(cur.shape[:2]) > 1 and len(levels) < 8:
        levels.append(cur)
        h, w = cur.shape[0] // 2 * 2, cur.shape[1] // 2 * 2
        cur = (cur[:h:2, :w:2] + cur[1:h:2, :w:2] + cur[:h:2, 1:w:2] + cur[1:h:2, 1:w:2]) / 4
    low = cur
    for fine in reversed(levels):
        up = np.repeat(np.repeat(low, 2, 0), 2, 1)
        up = np.pad(up, ((0, fine.shape[0] - up.shape[0]), (0, fine.shape[1] - up.shape[1]), (0, 0)), "edge")
        low = fine + up * (1 - np.clip(fine[..., 3:] / 255, 0, 1))
    rgb = low[..., :3] * 255 / np.maximum(low[..., 3:], 1)
    solid = np.repeat(np.rint(a)[..., None], 3, 2)
    return np.clip(np.rint(np.concatenate([rgb, solid])), 0, 255).astype(np.uint8)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--clips", type=pathlib.Path, required=True)
    ap.add_argument("--shadows", type=pathlib.Path, required=True)
    ap.add_argument("--ffmpeg", required=True)
    ap.add_argument("--out", type=pathlib.Path, required=True)
    ap.add_argument("--crf", default="37")
    ap.add_argument("--work", help="folder for about 2 GB of temporary frames")
    ap.add_argument("--still", action="store_true", help="only the still picture")
    args = ap.parse_args()
    if args.still:
        for name, size, scale, at, spots in PLAYERS:
            shadow = premultiplied(shadow_layer(spots, args.shadows))
            for p in frames(args, name, size, scale, at, shadow, 60):
                still = p
            Image.fromarray(packed(still)).save(args.out / f"player-{name.lower()}.png")
        return
    # Lay out every frame first, then encode: only one ffmpeg runs at a time.
    with tempfile.TemporaryDirectory(dir=args.work, ignore_cleanup_errors=True) as work:
        store = pathlib.Path(work) / "frames"
        with open(store, "wb") as out:
            for p in sequence(args):
                raw = zlib.compress(packed(p).tobytes(), 1)
                out.write(len(raw).to_bytes(4, "little") + raw)
        encode(args, store)


def sequence(args):
    length = FPS * SECONDS
    first, tail = [], []
    for name, size, scale, at, spots in PLAYERS:
        shadow = premultiplied(shadow_layer(spots, args.shadows))
        # The player holds still while it fades in, then the paint sweeps across it.
        source = frames(args, name, size, scale, at, shadow, length + 1)
        start = next(source)
        fading, tail = tail, []
        for i in range(length + FADE):
            p = start if i < FADE else next(source)
            if i < FADE:
                if not fading:
                    first.append(p)  # the loop's last player dissolves into the first
                    continue
                t = (i + 1) / (FADE + 1)
                p = fading[i] * (1 - t) + p * t
            if i >= length:
                tail.append(p)
            else:
                yield p
        source.close()
        print(name, flush=True)
    for i, p in enumerate(first):
        t = (i + 1) / (FADE + 1)
        yield tail[i] * (1 - t) + p * t


def encode(args, store):
    encoder = subprocess.Popen(
        [args.ffmpeg, "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{BOX[2]}x{BOX[3] * 2}",
         "-r", str(FPS), "-i", "-", "-vf", "scale=out_color_matrix=bt709:out_range=full,format=yuv420p",
         "-c:v", "libvpx-vp9", "-crf", args.crf, "-b:v", "0", "-g", "60", "-row-mt", "1", "-threads", "4",
         "-cpu-used", "3", "-tile-columns", "1", "-colorspace", "bt709", "-color_range", "pc",
         str(args.out / "menu-players.webm")], stdin=subprocess.PIPE)
    count = 0
    with open(store, "rb") as f:
        while size := int.from_bytes(f.read(4), "little"):
            encoder.stdin.write(zlib.decompress(f.read(size)))
            count += 1
    encoder.stdin.close()
    if encoder.wait() or count != FPS * SECONDS * len(PLAYERS):
        raise SystemExit(f"encode failed ({count} frames)")
    print("encoded", count, flush=True)


if __name__ == "__main__":
    main()
