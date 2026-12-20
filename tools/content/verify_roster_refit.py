"""Checks a roster save the game refitted at boot (offline/rosters/roster_upgrade.h RefitRoster): tools/tests/test_roster_refit.ps1.

verify_roster_refit.py <puckpeak repo> <old.db> <upgraded.db> <loaded.db> <current.db> (the NHL_ROSTER_UPGRADE_DUMP files):
the refitted roster has the game's size, tables and room with intact CRCs, keeps every saved row of every table but the
jerseys and gear colours (byte for byte), takes those two from the game, and the game's load keeps the jerseys and the
players. Prints ok / FAIL lines, exits 1 on a failure.
"""
import sys

sys.path.insert(0, sys.argv[1])
from legacy_roster import tdb

CONTENT = {"wgjx", "vbHh"}   # stockteamjerseys, stockteamequipmenttable


def load(p):
    f = tdb.RosterFile.__new__(tdb.RosterFile)
    f._parse_db(open(p, 'rb').read())          # raises on any header / table CRC mismatch
    return f


def rows(t):
    return bytes(t.records[:t.cur_rec * t.rec_len])


old, up, loaded, cur = (load(p) for p in sys.argv[2:6])
fails = []


def ok(c, what):
    print(("ok   " if c else "FAIL ") + what)
    if not c:
        fails.append(what)


ok(len(open(sys.argv[3], 'rb').read()) == len(open(sys.argv[5], 'rb').read()), "refitted: the size of the game's roster")
ok(up.order == cur.order, "refitted: the game's tables, in its order")
ok(all(up.tables[t].max_rec == cur.tables[t].max_rec and up.tables[t].rec_len == cur.tables[t].rec_len for t in up.order),
   "refitted: every table has the game's room")
grown = [f"{t} {old.tables[t].max_rec}->{cur.tables[t].max_rec}" for t in cur.order if old.tables[t].max_rec != cur.tables[t].max_rec]
print(f"     room that changed: {', '.join(grown) or 'none'}")
kept = [t for t in up.order if t not in CONTENT and (up.tables[t].cur_rec != old.tables[t].cur_rec or rows(up.tables[t]) != rows(old.tables[t]))]
ok(not kept, f"refitted: every saved row kept ({len(up.order) - len(CONTENT)} tables){'; differ: ' + ', '.join(kept) if kept else ''}")
for t in CONTENT:
    ok(rows(up.tables[t]) == rows(cur.tables[t]), f"{t}: the game's {cur.tables[t].cur_rec} rows (the save had {old.tables[t].cur_rec})")
    ok(rows(loaded.tables[t]) == rows(cur.tables[t]), f"{t}: the game's load keeps them")
bio = "cPbu"
ok(loaded.tables[bio].cur_rec == up.tables[bio].cur_rec, f"loaded: the saved roster's {up.tables[bio].cur_rec} players")
sys.exit(1 if fails else 0)
