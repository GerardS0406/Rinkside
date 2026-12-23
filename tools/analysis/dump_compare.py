"""Compare the probe's raw object dumps (NHL_PROBE_DUMP, probe_dump_<pid>.bin) of three copies of
one match: two players that agree, and a third copy (documentation/online/mid-match-join.md, run 42).

A 32-bit word counts only where the two reference copies hold the same value (a word they differ
on is per-copy: a heap pointer, a timer); it is reported where the third copy differs from them.

Usage: py tools/analysis/dump_compare.py <ref1.bin> <ref2.bin> <other.bin> [--from N] [--to N] [--max K]
"""
import argparse
import struct
import sys


def load(path):
    """{(index, tag): bytes}; the last block for a key wins (a joiner's rows before its restore)."""
    out = {}
    with open(path, "rb") as f:
        data = f.read()
    pos = 0
    while pos + 16 <= len(data):
        index, tag, _va, n = struct.unpack_from("<4I", data, pos)
        pos += 16
        if pos + n > len(data):
            break
        out[(index, tag)] = data[pos:pos + n]
        pos += n
    return out


def words(b):
    return struct.unpack(f">{len(b) // 4}I", b[: len(b) // 4 * 4])


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("ref1")
    ap.add_argument("ref2")
    ap.add_argument("other")
    ap.add_argument("--from", dest="lo", type=int, default=0)
    ap.add_argument("--to", dest="hi", type=int, default=1 << 32)
    ap.add_argument("--max", type=int, default=24, help="offsets listed per block")
    a = ap.parse_args(argv)
    r1, r2, o = load(a.ref1), load(a.ref2), load(a.other)
    first_seen = {}
    for key in sorted(set(r1) & set(r2) & set(o)):
        index, tag = key
        if not a.lo <= index <= a.hi:
            continue
        w1, w2, w3 = words(r1[key]), words(r2[key]), words(o[key])
        diffs = [(4 * i, x, z) for i, (x, y, z) in enumerate(zip(w1, w2, w3)) if x == y and x != z]
        name = f"o{tag & 0xFF}" + (" body" if tag & 0x100 else "")
        if not diffs:
            print(f"{index:6d} {name}: same")
            continue
        for off, _, _ in diffs:
            first_seen.setdefault((name, off), index)
        shown = " ".join(f"+{off:04X}:{x:08X}/{z:08X}" for off, x, z in diffs[: a.max])
        more = f" (+{len(diffs) - a.max} more)" if len(diffs) > a.max else ""
        print(f"{index:6d} {name}: {len(diffs)} words differ: {shown}{more}")
    if first_seen:
        print("\nfirst record each offset differed (earliest first):")
        for (name, off), index in sorted(first_seen.items(), key=lambda kv: (kv[1], kv[0]))[:60]:
            print(f"  {index:6d} {name} +{off:04X}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
