"""tools/content/spectate_texts.py against a stand-in for Puck Peak's loc.LocFile.

    cd tools; python -m unittest test_spectate_texts
"""
import json
import pathlib
import re
import unittest

from spectate_texts import TEXTS, spectate_texts


class FakeLoc:
    def __init__(self, existing, alphabet):
        self.values = dict(existing)
        self.tree = None
        self.alphabet = alphabet

    def _codes(self, tree):
        return {b: "0" for b in self.alphabet}

    def get(self, key):
        return self.values.get(key)

    def set(self, key, value):
        self.values[key] = value


class SpectateTextsTest(unittest.TestCase):
    def test_skips_unencodable_text(self):
        loc = FakeLoc({}, (b"RS_SPECTATEGBLIVWHNOPMUQAKYXF0123456789abcdefghijklmnopqrstuvwxyz"))
        spectate_texts(loc)
        self.assertIsNone(loc.get("RS_GB_LIVE_WATCHING"))  # "<", ">", "-" and " " are missing

    def test_version_refusal_text(self):
        loc = FakeLoc({}, bytes(range(256)))
        spectate_texts(loc)
        text = "Client version and server version out of sync, please update your game."
        self.assertEqual(loc.get("RS_VERSION_OUT_OF_SYNC"), text)

    def test_game_has_every_text(self):
        """The game's English fallbacks, for an install whose text files lack a key."""
        src = pathlib.Path(__file__).resolve().parents[2] / "online" / "client" / "network" / "rs_texts.h"
        rows = re.findall(r'^    \{("RS_[^"]*"), ("(?:[^"\\]|\\.)*")\},$', src.read_text(encoding="utf-8"), re.M)
        self.assertEqual({json.loads(k): json.loads(v) for k, v in rows}, TEXTS)


if __name__ == "__main__":
    unittest.main()
