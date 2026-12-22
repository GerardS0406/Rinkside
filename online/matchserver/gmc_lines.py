"""A GM's lines: a swap the game sends half of, and the lines an advance makes anew (docs 1.7)."""
import gmc_advance

# The 20 slots every dressed player has one of, the goalies' first.
GOALIES = ("g1", "g2")
REGULAR = (*GOALIES, *(f"l{n}{s}" for n in (1, 2, 3) for s in ("ld", "rd")),
           *(f"l{n}{s}" for n in (1, 2, 3, 4) for s in ("c", "lw", "rw")))


def at(r, slot):
    """The player in a slot; None when it is empty (0)."""
    p = r.get(slot)
    return p if isinstance(p, int) and p > 0 else None


def finish_swap(was, r):
    """Edit Lines puts a player of another line in a slot and posts only that: he is in both, and the one he replaced
    in none (the game reads the roster back before it sends the other half). `was`: the roster as the game had read it."""
    for s in REGULAR:
        new, old = at(r, s), at(was, s)
        if new is None or old is None or new == old or any(at(r, x) == old for x in REGULAR) \
                or old not in gmc_advance.listed(r):
            continue
        x = next((x for x in REGULAR if x != s and at(r, x) == new and at(was, x) == new), None)
        if x is not None and (x in GOALIES) == (s in GOALIES):
            r[x] = old


def has_gm(members, team):
    """Whether a member (not one still asking to join) has the team."""
    return any(m.get("role") != "pending" and m.get("teamid") == team for m in members)


def keep(was, r, group, slot_position, slot_unit, fields):
    """An advance makes all of a team's lines anew when one of its dressed players was hurt or has left. The GM's
    (`was`) stay: each player still dressed keeps his slots, and those now dressed for the others get what is left.
    `group`: a player's position as slot_position gives a slot's."""
    made = dict(r)
    dressed = {at(made, s) for s in REGULAR} - {None}
    if len(dressed) != len(REGULAR):
        return
    goalies = {at(made, s) for s in GOALIES}
    left, empty = set(dressed), []
    for s in REGULAR:
        p = at(was, s)
        if p in left and (p in goalies) == (s in GOALIES):
            left.remove(p)
            r[s] = p
        else:
            empty.append(s)
    # each empty slot: the player the game put there, else one of the slot's position, else any
    for step in range(3):
        for s in list(empty):
            pick = next((p for p in ([at(made, s)] if step == 0 else [at(made, x) for x in REGULAR])
                         if p in left and (p in goalies) == (s in GOALIES)
                         and (step == 2 or group(p) == slot_position(s))), None)
            if pick is not None:
                left.remove(pick)
                empty.remove(s)
                r[s] = pick
    # the special units: the same, but a player may be in several (0: served_roster fills it)
    used, rest = set(), []
    units = [k for k, v in made.items() if isinstance(v, int) and k not in fields and k not in REGULAR]
    for source, slots in ((was, units), (made, rest)):
        for s in list(slots):
            p = at(source, s)
            if p in dressed and (slot_unit(s), p) not in used:
                used.add((slot_unit(s), p))
                r[s] = p
            else:
                r[s] = 0
                if source is was:
                    rest.append(s)
