"""What the website's lineup editor needs of each Hockey Ultimate Team player and the Blaze server does not have: his hand,
player type and ratings (line chemistry and the team's ratings; blazeserver hut/lineup_math.rs), and each team's league.

From the roster the card set was made from (hut_cards.py), so run it again with that; the ratings are HUT's own
(hut_ratings.inc, hut_legacy_ratings.inc):

    python tools/content/hut_lineup_data.py --game "<...>/NHL Legacy/game"

Lines: `T <team> <league>`, `P <player> <hand> <type> <ratings>`, `L <player> <ratings>` (a Legacy card's). A rating is one
character, '0' + the rating less 36, in the game's own order (hut_cards.py SKATER_SLOTS); goalies have none.
"""
import argparse
import pathlib
import re

import gmc_template
import hut_cards

REPO = pathlib.Path(__file__).resolve().parents[2]
OUT = REPO / "online" / "rust" / "crates" / "blazeserver" / "data" / "hut-players.txt"


def card_players():
    """The ids of the players the card set has cards of."""
    rows = hut_cards.DEFAULT_OUT.read_text(encoding="utf-8").split("COPY ", 1)[1].splitlines()[1:]
    return {int(r.split("\t", 1)[0]) & 0xFFFFFF for r in rows if r[:1].isdigit()}


def ratings(line):
    """A skater's ratings of a hut_cards.write_ratings line; a goalie's are none."""
    goalie, values = re.match(r"\{\d+, (\d), \{([^}]*)\}\}", line).groups()
    return "" if goalie == "1" else "".join(chr(48 + int(r)) for r in values.split(","))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--game", required=True, type=pathlib.Path)
    p.add_argument("--out", type=pathlib.Path, default=OUT)
    a = p.parse_args()
    mods = a.game / "_mods" / "db"
    tables = gmc_template.load(mods / "nhlng.db", mods / "nhlng-meta.xml")
    bio = tables["exhibitionplayerbiotable"]
    skaters = {r["game_id"]: r for r in tables["exhibitionskaterai"]}
    goalies = {r["game_id"]: r for r in tables["exhibitiongoalieai"]}
    wanted, lines = card_players(), []
    hut = {who: ratings(line) for who, line in hut_cards.match_ratings(hut_cards.MATCH_RATINGS).items()}
    teams = {t["index"]: t["league"] for t in tables["exhibitionteams"]}
    lines += [f"T {team} {league}" for team, league in sorted(teams.items())]
    for b in sorted(bio, key=lambda b: b["game_id"]):
        who = b["game_id"]
        if who not in wanted:
            continue
        ai = skaters.get(who)
        lines.append(f"P {who} {b['handedness']} {(ai or goalies[who])['playerstyle']} {hut.get(who, '')}".rstrip())
    for who, line in hut_cards.match_ratings(hut_cards.LEGACY_RATINGS).items():
        if ratings(line):
            lines.append(f"L {who} {ratings(line)}")
    a.out.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"{a.out}: {len(teams)} teams, {len(lines) - len(teams)} players")


if __name__ == "__main__":
    main()
