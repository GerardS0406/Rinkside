"""Rig screenshots on one labelled sheet: shot_sheet.py <run dir> <out.png> [shot name ...]

Without names: every .png of the folder, oldest first. Needs Pillow.
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw

WIDTH, HEIGHT, LABEL, COLUMNS = 960, 540, 18, 2


def main(folder, out, names):
    shots = [Path(folder) / f"{n}.png" for n in names] or sorted(
        Path(folder).glob("*.png"), key=lambda p: p.stat().st_mtime)
    if not shots:
        sys.exit(f"no shots in {folder}")
    rows = -(-len(shots) // COLUMNS)
    sheet = Image.new("RGB", (WIDTH * COLUMNS, (HEIGHT + LABEL) * rows))
    draw = ImageDraw.Draw(sheet)
    for i, path in enumerate(shots):
        x, y = i % COLUMNS * WIDTH, i // COLUMNS * (HEIGHT + LABEL)
        draw.text((x + 4, y + 3), path.stem, fill="white")
        with Image.open(path) as shot:
            sheet.paste(shot.convert("RGB").resize((WIDTH, HEIGHT)), (x, y + LABEL))
    sheet.save(out)


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2], sys.argv[3:])
