"""Build native outline packs. Requires fonttools and the installed game's font metrics.

Only fitted outlines from the project's OFL fonts are written. The client supplies
unmatched glyphs from the player's original file and retains its character map.
"""
import argparse
from pathlib import Path
import struct

from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont

FONTS = Path(__file__).resolve().parents[2] / "shared/assets/branding/fonts"


def build(path, face):
    native = TTFont(path)
    source = TTFont(FONTS / (face + ".ttf"))
    glyphs = source.getGlyphSet()
    mapping = source.getBestCmap()
    outlines = {}
    for code, name in native.getBestCmap().items():
        if code not in mapping or not chr(code).isalnum():
            continue
        old = native["glyf"][name]
        new = source["glyf"][mapping[code]]
        if old.numberOfContours <= 0 or new.numberOfContours == 0:
            continue
        sx = (old.xMax - old.xMin) / (new.xMax - new.xMin)
        sy = (old.yMax - old.yMin) / (new.yMax - new.yMin)
        pen = TTGlyphPen(None)
        transform = (sx, 0, 0, sy, old.xMin - sx * new.xMin, old.yMin - sy * new.yMin)
        recording = DecomposingRecordingPen(glyphs)
        glyphs[mapping[code]].draw(recording)
        recording.replay(TransformPen(pen, transform))
        glyph = pen.glyph()
        if (len(glyph.coordinates) > native["maxp"].maxPoints or
                glyph.numberOfContours > native["maxp"].maxContours):
            continue
        data = glyph.compile(native["glyf"])
        outlines[native.getGlyphID(name)] = data + bytes(len(data) % 2)

    assert native["head"].indexToLocFormat == 0
    assert all(not native["glyf"][g].isComposite() for g in native.getGlyphOrder())
    offsets = native["loca"].locations
    size = sum(len(outlines[i]) if i in outlines else offsets[i+1] - offsets[i]
               for i in range(len(offsets)-1))
    assert size <= native.reader.tables["glyf"].length, size
    pack = bytearray(struct.pack(">II", native["head"].checkSumAdjustment, len(outlines)))
    for index, data in sorted(outlines.items()):
        pack.extend(struct.pack(">HH", index, len(data)))
        pack.extend(data)
    (FONTS / (face + ".outlines")).write_bytes(pack)
    print(face, len(outlines), "glyphs", size, "bytes fitted")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path, help="Game directory containing _compiled")
    args = parser.parse_args()
    for suffix, face in [("conbol", "BarlowCondensed-Bold"), ("hv", "Archivo-ExtraBold"),
                         ("med", "Archivo-SemiBold")]:
        build(args.game / f"_compiled/fe/ion/fonts/eahelveticaneue{suffix}-mod.ttf", face)

