//! A GM's lines: a swap the game sends half of, and the lines an advance makes anew (docs 1.7).

use super::json::J;
use super::rules::{position_group, slot_position, slot_unit, D_SLOTS, F_SLOTS, G_SLOTS, ROSTER_FIELDS};
use std::collections::{HashMap, HashSet};

type Positions = HashMap<i64, Option<i64>>;

/// The 20 slots every dressed player has one of, the goalies' first.
fn regular() -> impl Iterator<Item = &'static str> {
    G_SLOTS.iter().chain(D_SLOTS).chain(F_SLOTS).copied()
}

/// The player in a slot; 0 is an empty one.
fn at(r: &J, slot: &str) -> Option<i64> {
    r.get(slot).and_then(J::as_id).filter(|p| *p > 0)
}

/// Edit Lines puts a player of another line in a slot and posts only that: he is in both, and the one he replaced in
/// none (the game reads the roster back before it sends the other half). `was`: the roster as the game had read it.
pub(super) fn finish_swap(was: &J, r: &mut J) {
    for s in regular() {
        let (Some(new), Some(old)) = (at(r, s), at(was, s)) else { continue };
        if new == old || regular().any(|x| at(r, x) == Some(old)) || !super::advance::listed(r).contains(&old) {
            continue;
        }
        let from = regular().find(|x| *x != s && at(r, x) == Some(new) && at(was, x) == Some(new));
        if let Some(x) = from.filter(|x| (slot_position(x) == 'G') == (slot_position(s) == 'G')) {
            r.set(x, J::Int(old));
        }
    }
}

/// An advance makes all of a team's lines anew when one of its dressed players was hurt or has left. The GM's (`was`)
/// stay: each player still dressed keeps his slots, and those now dressed for the others get what is left.
pub(super) fn keep(was: &J, r: &mut J, positions: &Positions) {
    let made = r.clone();
    let dressed: HashSet<i64> = regular().filter_map(|s| at(&made, s)).collect();
    if dressed.len() != regular().count() {
        return;
    }
    let goalies: HashSet<i64> = G_SLOTS.iter().filter_map(|s| at(&made, s)).collect();
    let mut left = dressed.clone();
    let mut empty = Vec::new();
    for s in regular() {
        match at(was, s).filter(|p| goalies.contains(p) == (slot_position(s) == 'G') && left.contains(p)) {
            Some(p) => {
                left.remove(&p);
                r.set(s, J::Int(p));
            }
            None => empty.push(s),
        }
    }
    let group = |p: i64| positions.get(&p).copied().flatten().and_then(|n| position_group(Some(n)));
    // each empty slot: the player the game put there, else one of the slot's position, else any
    for pass in 0..3 {
        empty.retain(|s| {
            let goalie = slot_position(s) == 'G';
            let fits = |p: &i64| left.contains(p) && goalies.contains(p) == goalie;
            let own = |p: &i64| pass == 2 || group(*p) == Some(slot_position(s));
            let pick = if pass == 0 {
                at(&made, s).filter(|p| fits(p) && own(p))
            } else {
                regular().filter_map(|x| at(&made, x)).find(|p| fits(p) && own(p))
            };
            if let Some(p) = pick {
                left.remove(&p);
                r.set(s, J::Int(p));
            }
            pick.is_none()
        });
    }
    // the special units: the same, but a player may be in several (0: `served_roster` fills it)
    let units: Vec<String> = made
        .as_obj()
        .map(|o| o.iter().filter(|(k, v)| v.int_like().is_some() && !ROSTER_FIELDS.contains(&&***k)).map(|(k, _)| k.to_string()))
        .into_iter()
        .flatten()
        .filter(|k| !regular().any(|s| s == k))
        .collect();
    let mut used: HashSet<(String, i64)> = HashSet::new();
    let mut take = |r: &mut J, from: &J, s: &str| {
        let p = at(from, s).filter(|p| dressed.contains(p) && used.insert((slot_unit(s).to_string(), *p)));
        r.set(s, J::Int(p.unwrap_or(0)));
        p.is_some()
    };
    let rest: Vec<String> = units.into_iter().filter(|s| !take(r, was, s)).collect();
    for s in rest {
        take(r, &made, &s);
    }
}
