"""Make a disposable Be a Pro load fixture or inspect a game-written save.

The profile player can point at another career, lose its appearance, or both.
Keep the league and career tracker intact. Reject bad checksums, unknown
layouts and an already mismatched source. Never overwrite a save.
"""
import argparse
from pathlib import Path
import struct
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "content"))
from roster_xbox import crc32_bzip2


def sections(data):
    if data[:8] != b"BeAPros\0" or zlib.crc32(data[28:]) != struct.unpack_from(">I", data, 16)[0]:
        raise ValueError("Invalid Be a Pro save or checksum")
    pos = 28
    chunks = {}
    while pos < len(data):
        tag, version, size, crc = struct.unpack_from(">4I", data, pos)
        pos += 16
        payload = memoryview(data)[pos:pos + size]
        if tag in chunks or version != 1 or len(payload) != size or crc32_bzip2(payload) != crc:
            raise ValueError(f"Invalid section {tag}")
        chunks[tag] = (pos, payload)
        pos += size
    return chunks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("save", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--original", type=Path, help="compare a new save with the original healthy pro")
    mode.add_argument("--output", type=Path, help="new file in a disposable profile")
    parser.add_argument("--wrong-key", type=int, help="another existing league player index")
    parser.add_argument("--blank", action="store_true", help="clear the active player except for the index")
    args = parser.parse_args()
    data = bytearray(args.save.read_bytes())
    chunks = sections(data)
    pos, profile = chunks[8]
    _, tracker = chunks[20]
    if len(profile) != 1150588 or len(tracker) != 6468:
        parser.error("Unknown player or career tracker layout")
    key, = struct.unpack_from(">I", tracker)
    active, game_id, _, head = struct.unpack_from(">4H", profile, 92)
    print(f"tracker={key} active={active} head={head} position={profile[121]} table={profile[122]}")
    if key != active or not head or game_id != 65535 or profile[122] != 1:
        parser.error("Expected a healthy created pro")
    if not args.output:
        if args.wrong_key is not None or args.blank:
            parser.error("Provide --output for a damaged copy")
        if args.original:
            original = sections(args.original.read_bytes())[8][1]
            for start, end in ((0, 50), (92, 96), (98, 100), (121, 123), (435, 442)):
                if original[start:end] != profile[start:end]:
                    parser.error(f"Created pro differs at bytes {start}..{end - 1}")
            print("Identity, head, position and equipment IDs match the original")
            print(f"Full 556-byte record identical: {profile[:556] == original[:556]}")
        return
    other = key if args.wrong_key is None else args.wrong_key
    if not 0 <= other < 6000 or (other == key and not args.blank):
        parser.error("Choose a different league index or use --blank")
    if args.blank:
        profile[:556] = bytes(556)
    struct.pack_into(">H", profile, 92, other)
    struct.pack_into(">I", data, pos - 4, crc32_bzip2(profile))
    struct.pack_into(">I", data, 16, zlib.crc32(data[28:]))
    with args.output.open("xb") as output:
        output.write(data)
    print(f"Wrote {args.output} with active={other}, blank={args.blank}")


if __name__ == "__main__":
    main()
