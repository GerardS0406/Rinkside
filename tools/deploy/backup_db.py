#!/usr/bin/env python3
"""Daily copies of the match server's databases (nhl-backup.timer, installed by setup.sh): accounts and stats
(matchserver.db) and GM Connected's leagues (gmconnected.db). SQLite's online backup, so the server keeps running;
each copy is checked, compressed and only then named. Restore: README.md "Restoring a database".

    backup_db.py [--from /opt/nhl/match] [--to /opt/nhl/backups] [--keep 7]
"""
import argparse
import gzip
import pathlib
import shutil
import sqlite3
import sys
import time

NAMES = ("matchserver.db", "gmconnected.db")


def backup(src: pathlib.Path, out: pathlib.Path, keep: int) -> pathlib.Path:
    size = src.stat().st_size
    if shutil.disk_usage(out).free < 2 * size + (512 << 20):
        raise OSError(f"not enough room in {out} for a copy of {size >> 20} MB")
    plain = out / f".{src.name}.tmp"
    packed = out / f".{src.name}.gz.tmp"
    try:
        plain.unlink(missing_ok=True)
        db = sqlite3.connect(f"{src.as_uri()}?mode=ro", uri=True, timeout=60)
        copy = sqlite3.connect(plain)
        try:
            db.backup(copy)  # in one step: a copy in parts starts again at each write by the server
            copy.execute("PRAGMA journal_mode=DELETE")
            check = copy.execute("PRAGMA quick_check").fetchone()[0]
        finally:
            copy.close()
            db.close()
        if check != "ok":
            raise OSError(f"the copy of {src} is damaged: {check}")
        with open(plain, "rb") as f, gzip.open(packed, "wb", compresslevel=3) as z:
            shutil.copyfileobj(f, z, 1 << 20)
        done = out / f"{src.stem}-{time.strftime('%Y%m%d-%H%M%S', time.gmtime())}.db.gz"
        packed.rename(done)
    finally:
        plain.unlink(missing_ok=True)
        packed.unlink(missing_ok=True)
    for old in sorted(out.glob(f"{src.stem}-*.db.gz"))[:-keep]:
        old.unlink()
    return done


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--from", dest="src", type=pathlib.Path, default=pathlib.Path("/opt/nhl/match"))
    ap.add_argument("--to", dest="out", type=pathlib.Path, default=pathlib.Path("/opt/nhl/backups"))
    ap.add_argument("--keep", type=int, default=7, help="copies kept of each database (at least 1)")
    a = ap.parse_args()
    failed = 0
    for name in NAMES:
        src = (a.src / name).resolve()
        if not src.exists():
            print(f"{name}: none here")
            continue
        try:
            done = backup(src, a.out, max(a.keep, 1))
            print(f"{name}: {done} ({done.stat().st_size >> 10} KB)")
        except (OSError, sqlite3.Error) as e:
            print(f"{name}: backup failed: {e}", file=sys.stderr)
            failed += 1
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
