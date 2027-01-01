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


def check_league(section, meta, key, profile):
    import gmc_template

    db = gmc_template.load(None, meta, zlib.decompress(section[4:]), live_only=True)
    role = "goalie" if profile[121] == 4 else "skater"

    def player_row(table):
        rows = [row for row in db[table] if row["index"] == key]
        if len(rows) != 1:
            raise ValueError(f"Expected one {table} row at {key}, found {len(rows)}")
        return rows[0]

    bio = player_row("leagueplayerbiotable")
    player_row(f"league{role}ai")
    equipment = player_row(f"league{role}equipment")
    if (bio["game_id"], bio["table"], bio["position"], bio["headid"]) != (
            -1, 1, profile[121], struct.unpack_from(">H", profile, 98)[0]):
        raise ValueError(f"League bio differs from the created pro at {key}")
    for start, field in ((0, "firstname"), (25, "lastname")):
        name = bytes(profile[start:start + 25]).split(b"\0", 1)[0]
        if bio[field] not in (name.decode("utf-8", "replace"), name.decode("cp1252", "replace")):
            raise ValueError(f"League {field} differs from the created pro at {key}")
    links = [row for row in db["leaguecustomplayerremap"]
             if row["index"] == -1 or row["playerid"] == key]
    if len(links) != 1 or links[0]["index"] != -1 or links[0]["playerid"] != key:
        raise ValueError(f"Missing or ambiguous custom pro link at {key}")
    teams = [row["team"] for row in db["leaguerostertable"] if row["playerindex"] == key]
    if teams != [bio["team"]]:
        raise ValueError(f"League team {bio['team']} differs from lineup {teams}")
    faces = [row for row in db["leaguecustomfacetable"] if row["index"] == -1]
    fields = ("skintexture", "hairstyle", "haircolor", "facialhairstyle", "facialhaircolor",
              "eyebrowshape", "eyebrowcolor", "wrinkles", "cutsscars", "blackeye", "freckles")
    face = bytes(profile[421:428]) + bytes(profile[429:433])
    if len(faces) != 1 or bytes(faces[0][k] for k in fields) != face:
        raise ValueError(f"Missing or different custom face at {key}")
    if role == "skater":
        gear = ("helmetbrand", "visortype", "visorcolor", "pantstypecode", "gloves", "stick", "skatebrand")
        if bytes(equipment[k] for k in gear) != profile[435:442]:
            raise ValueError(f"Skater equipment differs at {key}")
    print(f"Verified link, face, bio, {role} AI, equipment and lineup at {key} on team {teams[0]}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("save", type=Path)
    parser.add_argument("--meta", type=Path, help="check league records with nhlng-meta.xml")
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
    if args.meta:
        try:
            check_league(chunks[1][1], args.meta, key, profile)
        except (ValueError, zlib.error, KeyError) as error:
            parser.error(str(error))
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
