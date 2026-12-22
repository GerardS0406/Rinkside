"""Compares probe_statics_*.bin (NHL_PROBE_STATICS=1) of one rig run: the game's global data after each faceoff's
restore. Prints what every copy of one group has alike and every copy of the other group has otherwise, pointers
aside, so what a mid-match joiner's checkpoint lacks.

  python tools/analysis/statics_diff.py <run folder> <players, e.g. 3,4> <joiners, e.g. 1,2> [<record>]
"""
import collections
import glob
import os
import struct
import sys


def load(run, player, wanted=None):
    """{record: {address: bytes}}; what a global points at is under (global address, 1)."""
    out = collections.defaultdict(dict)
    for path in sorted(glob.glob(os.path.join(run, f"p{player}_probe_statics_*.bin")), key=os.path.getmtime):
        with open(path, "rb") as f:
            while head := f.read(12):
                if len(head) < 12:
                    break
                record, address, size = struct.unpack("<3I", head)
                linked = bool(size & 0x80000000)
                size &= 0x7FFFFFFF
                if wanted is not None and record != wanted:
                    f.seek(size, 1)
                    out[record]
                else:
                    out[record][(address, linked)] = f.read(size)
    return out


def pointer(v):
    return 0xA0000000 <= v < 0xC0000000


def main():
    run, first, second = sys.argv[1], sys.argv[2].split(","), sys.argv[3].split(",")
    records = [set(load(run, p, -1)) for p in first + second]
    common = sorted(set.intersection(*records))
    print("faceoffs all copies have:", common)
    record = int(sys.argv[4]) if len(sys.argv) > 4 else common[0]
    data = {p: load(run, p, record)[record] for p in first + second}
    keys = set.intersection(*(set(d) for d in data.values()))
    for key in sorted(keys):
        blocks = {p: data[p][key] for p in data}
        n = len(blocks[first[0]]) // 4
        words = {p: struct.unpack(f">{n}I", b) for p, b in blocks.items()}
        a0, b0 = words[first[0]], words[second[0]]
        for i in range(n):
            a, b = a0[i], b0[i]
            if a == b or (pointer(a) and pointer(b)):
                continue
            if any(words[p][i] != a for p in first) or any(words[p][i] == a for p in second):
                continue
            if len(second) > 1 and any(words[p][i] != b for p in second):
                continue
            fa, fb = (struct.unpack(">f", struct.pack(">I", v))[0] for v in (a, b))
            where = f"*{key[0]:08X} +{4 * i:X}" if key[1] else f"{key[0] + 4 * i:08X}"
            print(f"{where:22} {a:08x} {b:08x}  {fa:.5g} {fb:.5g}")


if __name__ == "__main__":
    main()
