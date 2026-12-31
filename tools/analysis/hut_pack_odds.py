"""HUT pack odds by the overall a card shows, from packs.yml and the card set the servers load.

    py tools/analysis/hut_pack_odds.py            the table
    py tools/analysis/hut_pack_odds.py --check    exit 1 when a pack leaves TARGETS

Run --check after any change to packs.yml or the player cards (tools/content/hut_cards.py): the 2026-12-22 card set
raised the overalls under filters on hidden grades, and nothing noticed that three in four Jumbos held an 87+.
Exact: a slot's chance is its category's weight times the share of its cards at that overall. Left out: the
re-rolls of a card the pack already has and the Coach and Stadium limits (both move the result by under 0.3 points)."""
import pathlib, sys

ROOT = pathlib.Path(__file__).resolve().parents[2] / "online/zamboni/ZamboniUltimateTeam"
OVERALLS = (80, 85, 87, 90)
# Percent of packs with at least one player at 80+, 85+, 87+, 90+ (documentation/servers/zamboni-hut.md, pack odds).
TARGETS = {"Starter Pack": (0, 0, 0, 0), "Peewee Pack": (13, 0.6, 0.15, 0.02), "Standard Pack": (35, 3, 1, 0.1),
           "Premium Pack": (60, 7, 2.5, 0.3), "Jumbo Pack": (100, 18, 7, 1), "Legacy Pack": (100, 35, 14, 2.5)}

# Percent of packs with at least one Change Team card (training cards of Zcat 5, one an NHL team); 0 for any other pack.
CHANGE_TEAM_ZCAT = 5
# The same percents hold for the captain and assistant captain cards together (Zcat 6: one captain, two assistants).
CAPTAINCY_ZCAT = 6
CHANGE_TEAM = {"Peewee Pack": 1, "Standard Pack": 3, "Premium Pack": 5, "Jumbo Pack": 10, "Consumables Pack": 2}


def parse(text):
    """The YAML packs.yml uses: maps, lists whose dashes sit at their key's indent, plain scalars."""
    lines = []
    for raw in text.splitlines():
        s = raw.strip()
        if not s or s.startswith("#"):
            continue
        indent = len(raw) - len(raw.lstrip())
        if s.startswith("- "):
            lines += [(indent, "-"), (indent + 2, s[2:])]
        else:
            lines.append((indent, s))

    def block(i, indent):
        if lines[i] == (indent, "-"):
            items = []
            while i < len(lines) and lines[i] == (indent, "-"):
                item, i = block(i + 1, indent + 2)
                items.append(item)
            return items, i
        out = {}
        while i < len(lines) and lines[i][0] == indent and lines[i][1] != "-":
            key, _, value = lines[i][1].partition(":")
            i += 1
            if value.strip():
                out[key] = value.strip().strip("'")
            elif i < len(lines) and (lines[i][0] > indent or lines[i] == (indent, "-")):
                out[key], i = block(i, lines[i][0])
        return out, i

    doc, end = block(0, 0)
    assert end == len(lines), f"packs.yml: cannot read {lines[end]}"
    return doc


def players():
    rows, columns = [], None
    for line in (ROOT / "Static/fcc12_playercards.sql").read_text(encoding="utf-8").splitlines():
        if line.startswith("COPY"):
            columns = [c.strip() for c in line[line.index("(") + 1:line.index(")")].split(",")]
        elif line.startswith("\\."):
            columns = None
        elif columns:
            rows.append(dict(zip(columns, line.split("\t"))))
    return rows


def share(cards, filters, overall):
    """The part of the cards the filters let in that shows `overall` or more."""
    def fits(c):
        for key in ("Rating", "ZRating"):
            if key in filters and not int(filters[key]["RangeStart"]) <= int(c[key.lower()]) <= int(filters[key]["RangeEnd"]):
                return False
        if any(key in filters and c[key.lower()] != filters[key] for key in ("Rare", "ZVictory", "ZLegendary", "PreferredPosition")):
            return False
        return (c["legacy"] == "1") == (filters.get("Legacy") == "true")
    pool = [c for c in cards if fits(c)]
    assert pool, f"no player card fits {filters}"
    return sum(int(c["rating"]) >= overall for c in pool) / len(pool)


def odds(pack, cards, overall):
    none = 1.0
    for spec in pack["Loot"].get("Guaranteed", []):
        if spec["CardType"] == "Player":
            none *= (1 - share(cards, spec.get("Filters", {}), overall)) ** int(spec.get("Count", 1))
    for pool in pack["Loot"].get("Randomized", []):
        weights = {k: float(v) for k, v in pool["Weights"].items()}
        hit = sum(weights[i["Category"]] * share(cards, i.get("Filters", {}), overall)
                  for i in pool["Items"] if i["CardType"] == "Player")
        none *= (1 - hit / sum(weights.values())) ** int(pool["Count"])
    return 100 * (1 - none)


def of_zcat(pack, own):
    """The chance of a training card of Zcat `own` (5 or 6), which no pack's guaranteed training may name."""
    def holds(item):
        zcat = item.get("Filters", {}).get("Zcat", {"RangeStart": 0, "RangeEnd": 99})
        return item["CardType"] == "Training" and int(zcat["RangeStart"]) <= own <= int(zcat["RangeEnd"])
    assert not any(holds(s) for s in pack["Loot"].get("Guaranteed", [])), pack["Name"]
    none = 1.0
    for pool in pack["Loot"].get("Randomized", []):
        weights = {k: float(v) for k, v in pool["Weights"].items()}
        items = [i for i in pool["Items"] if holds(i)]
        assert all(i["Filters"]["Zcat"] == {"RangeStart": str(own), "RangeEnd": str(own)} for i in items if "Filters" in i), pack["Name"]
        none *= (1 - sum(weights[i["Category"]] for i in items) / sum(weights.values())) ** int(pool["Count"])
    return 100 * (1 - none)


def never(pack):
    """What a pack may not hold, or lacks: healing cards (none since 2026-12-31), a Jumbo with no sure 80+."""
    loot = pack["Loot"]
    specs = loot.get("Guaranteed", []) + [i for pool in loot.get("Randomized", []) for i in pool["Items"]]
    wrong = ["holds healing"] if any(s["CardType"] == "Healing" for s in specs) else []
    if pack["Name"] == "Jumbo Pack" and not any(s["CardType"] == "Player" and int(s["Filters"]["Rating"]["RangeStart"]) >= 80
                                                for s in loot["Guaranteed"]):
        wrong.append("no sure 80+")
    return wrong


def main():
    cards = players()
    failed = False
    print(f"{'percent of packs with a player at':34}" + "".join(f"{o}+".rjust(9) for o in OVERALLS) + "  team change  one team's  captaincy")
    for pack in parse((ROOT / "packs.yml").read_text(encoding="utf-8"))["Packs"]:
        got = [odds(pack, cards, o) for o in OVERALLS]
        target = TARGETS.get(pack["Name"])
        # A tenth of the target either way: the weights are rounded.
        bad = target is not None and any(abs(g - t) > max(t * 0.1, 0.005) for g, t in zip(got, target))
        change, change_target = of_zcat(pack, CHANGE_TEAM_ZCAT), CHANGE_TEAM.get(pack["Name"], 0)
        letters = of_zcat(pack, CAPTAINCY_ZCAT)
        bad_change = any(abs(x - change_target) > change_target * 0.1 for x in (change, letters))
        wrong = never(pack)
        failed |= bad or bad_change or bool(wrong)
        print(f"{pack['Name']:20}{pack['CoinCost']:>8} coins" + "".join(f"{g:9.2f}" for g in got) + f"{change:13.2f}{change / 32:12.3f}{letters:11.2f}"
              + (f"   not the target {target}" if bad else "")
              + (f"   team change or captaincy not {change_target}%" if bad_change else "") + "".join(f"   {w}" for w in wrong))
    return 1 if failed and "--check" in sys.argv[1:] else 0


if __name__ == "__main__":
    sys.exit(main())
