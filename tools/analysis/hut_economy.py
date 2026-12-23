"""How long the HUT grind is: games to a better team, from hut-config.yml, packs.yml and the card set.

    py tools/analysis/hut_economy.py                       the shipped config
    py tools/analysis/hut_economy.py --check               exit 1 when it leaves GOALS
    py tools/analysis/hut_economy.py 800,250 1000,300      other Completion,online-% pairs beside it

A player opens Jumbo Packs only (the most players per coin), fields the best card he owns at each of 20 positions and
quick-sells the rest. The auction house is left out, so real players get there sooner. A game's pay is Completion plus
EXTRA, the rest of the Game Awards screen: means of 138 production games, 2026-12-22/23, with the award rates
unchanged since; change those rates and EXTRA has to be measured again."""
import random, statistics, sys
import hut_pack_odds as packs_

# Coins on top of Completion at 100%, (win, loss); online at the online percent.
EXTRA = {"offline": (291, 73), "online": (310, 15)}
MINUTES = 18  # a game, start to Game Awards: the median of 98 offline and 43 online games
GAMES_A_DAY = 3  # the mean of the days a player played
DAILY = 543  # the daily reward, a week's mean (daily.rs DAILY_COINS)
SEASON = 90  # Online Seasons' rewards a game: ten games for 500-1,000 (seasons.rs), an even record
# preferredposition: cards dressed (the game's C, LW, RW, two defense sides, G)
LINEUP = {0: 4, 1: 4, 2: 4, 3: 3, 4: 3, 5: 2}
MILESTONES = {"every position 80+": lambda t: min(t) >= 80, "five 85+": lambda t: sum(r >= 85 for r in t) >= 5,
              "ten 85+": lambda t: sum(r >= 85 for r in t) >= 10, "every position 85+": lambda t: min(t) >= 85,
              "a 90+": lambda t: max(t) >= 90}
# (what, fewest, most), an even record.
GOALS = [("online win / offline win", 2.2, 3.0), ("online loss / offline win", 1.5, 2.5),
         ("win / loss, offline", 1.2, 1.5), ("win / loss, online", 1.2, 1.5),
         ("online games a Standard Pack", 0.5, 1), ("online games a Jumbo Pack", 2, 3.5), ("offline games a Jumbo Pack", 5, 8),
         ("online games to every position 80+", 25, 60), ("offline games to every position 80+", 60, 130),
         ("online games to every position 85+", 250, 450)]


def read_config():
    text = (packs_.ROOT / "hut-config.yml").read_text(encoding="utf-8").splitlines()
    values = [int(l.split("#")[0].strip()[2:]) for l in text if l.strip().startswith("- ")]
    completion = next(int(l.split(":")[1]) for l in text if l.strip().startswith("Completion:"))
    return completion, values[1]


def pay(completion, percent, mode):
    scale = percent / 100 if mode == "online" else 1
    return [(completion + extra) * scale for extra in EXTRA[mode]]


def jumbo_careers(cards, pack, players=150, limit=500):
    """Packs until each milestone, a list for each; and a pack's mean quick-sell value."""
    rnd = random.Random(1)

    def pool(filters):
        r = filters["Rating"]
        return [c for c in cards if c["legacy"] == "0" and int(r["RangeStart"]) <= int(c["rating"]) <= int(r["RangeEnd"])]
    slots = []  # (rolls, [(weight, pool or None)])
    for spec in pack["Loot"]["Guaranteed"]:
        slots.append((int(spec["Count"]), [(1, pool(spec["Filters"]))]))
    for group in pack["Loot"]["Randomized"]:
        slots.append((int(group["Count"]), [(float(group["Weights"].get(i["Category"], 0)),
                      pool(i["Filters"]) if i["CardType"] == "Player" else i["CardType"]) for i in group["Items"]]))
    reached, sold, opened = {m: [] for m in MILESTONES}, 0, 0
    for _ in range(players):
        best, left = {p: [70] * n for p, n in LINEUP.items()}, dict(MILESTONES)
        owned = set()
        for n in range(1, limit + 1):
            opened += 1
            for rolls, items in slots:
                for got in rnd.choices([i[1] for i in items], [i[0] for i in items], k=rolls):
                    if isinstance(got, str):
                        sold += 0 if got in ("Kit", "Badge") else 15
                        continue
                    card = rnd.choice(got)
                    rating = int(card["rating"])
                    team = best[int(card["preferredposition"])]
                    if card["carddbid"] not in owned and rating > min(team):
                        owned.add(card["carddbid"])
                        team[team.index(min(team))] = rating
                    else:
                        sold += (120 if rating >= 80 else 60 if rating >= 70 else 30) * (2 if card["rare"] == "1" else 1)
            team = [r for t in best.values() for r in t]
            for name in [m for m, done in left.items() if done(team)]:
                reached[name].append(n)
                del left[name]
            if not left:
                break
        for name in left:
            reached[name].append(limit)
    return reached, sold / opened


def main():
    cards = packs_.players()
    packs = {p["Name"]: p for p in packs_.parse((packs_.ROOT / "packs.yml").read_text(encoding="utf-8"))["Packs"]}
    price = {n: int(p["CoinCost"]) for n, p in packs.items()}
    reached, sold = jumbo_careers(cards, packs["Jumbo Pack"])
    shipped = read_config()
    args = sys.argv[1:]
    tries = [tuple(map(int, a.split(","))) for a in args if "," in a]
    failed = False
    for completion, percent in [shipped, *tries]:
        coins = {m: pay(completion, percent, m) for m in EXTRA}
        mean = {m: statistics.mean(c) for m, c in coins.items()}
        total = {"offline": mean["offline"] + DAILY / GAMES_A_DAY, "online": mean["online"] + DAILY / GAMES_A_DAY + SEASON}
        print(f"\nCompletion {completion}, online {percent}%{' (shipped)' if (completion, percent) == shipped else ''}")
        for m in EXTRA:
            print(f"  {m:8} win {coins[m][0]:5.0f}  loss {coins[m][1]:5.0f}  even record {mean[m]:5.0f} a game, "
                  f"{total[m]:5.0f} with the daily reward{' and seasons' if m == 'online' else ''}")
        got = {"online win / offline win": coins["online"][0] / coins["offline"][0],
               "online loss / offline win": coins["online"][1] / coins["offline"][0],
               "win / loss, offline": coins["offline"][0] / coins["offline"][1],
               "win / loss, online": coins["online"][0] / coins["online"][1],
               "online games a Standard Pack": price["Standard Pack"] / mean["online"],
               "online games a Jumbo Pack": price["Jumbo Pack"] / mean["online"],
               "offline games a Jumbo Pack": price["Jumbo Pack"] / mean["offline"]}
        print(f"  {'games to (median, slowest tenth), Jumbos only':46} {'online':>12} {'offline':>12}   weeks online at {GAMES_A_DAY} a day")
        for name, counts in reached.items():
            counts = sorted(counts)
            half, slow = counts[len(counts) // 2], counts[9 * len(counts) // 10]
            games = {m: [n * (price["Jumbo Pack"] - sold) / total[m] for n in (half, slow)] for m in total}
            got[f"online games to {name}"], got[f"offline games to {name}"] = games["online"][0], games["offline"][0]
            print(f"  {name + f' ({half} packs)':46} {games['online'][0]:6.0f} {games['online'][1]:5.0f} {games['offline'][0]:6.0f} "
                  f"{games['offline'][1]:5.0f}   {games['online'][0] / GAMES_A_DAY / 7:.1f}")
        for name, low, high in GOALS:
            ok = low <= got[name] <= high
            failed |= not ok and (completion, percent) == shipped
            if not ok:
                print(f"  outside the goal: {name} {got[name]:.2f} (want {low} to {high})")
    return 1 if failed and "--check" in args else 0


if __name__ == "__main__":
    sys.exit(main())
