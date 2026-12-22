//! A GM's lines (docs/online/gm-connected.md 1.7). How they can go wrong:
//! - Edit Lines posts only half of a swap with another line: the player he moved is in two slots, the one he replaced in
//!   none. The server's repair keeps the first slot, so a player moved down a line goes back up (rig 2026-12-21);
//! - the other half is guessed for a roster that is no swap: one from the bench, one inside a line, a goalie;
//! - an advance makes all the lines anew because one dressed player was hurt: the GM's are gone;
//! - keeping them dresses a player who is hurt or gone, or leaves a dressed one without a slot, a defenceman at centre;
//! - a CPU team, which has no lines to keep, stays on old ones;
//! - lines a GM saves while the advance runs are lost to the ones the advancing game read before it.

use super::gmc::{arr, int, template, Gm, P};
use crate::check::{Check, Ctx};
use crate::util::R;
use crate::{ensure, eq};
use serde_json::{json, Value};

pub fn checks() -> Vec<Check> {
    vec![
        Check { name: "gmc.lines_swap", run: swap, covers: &[] },
        Check { name: "gmc.lines_advance", run: advance, covers: &[] },
    ]
}

pub const NOT_BLACK_BOX: &[(&str, &str)] = &[];

const FORWARDS: [&str; 12] = ["l1lw", "l1c", "l1rw", "l2lw", "l2c", "l2rw", "l3lw", "l3c", "l3rw", "l4lw", "l4c", "l4rw"];
const DEFENCE: [&str; 6] = ["l1ld", "l1rd", "l2ld", "l2rd", "l3ld", "l3rd"];

fn regular() -> Vec<&'static str> {
    FORWARDS.iter().chain(&DEFENCE).chain(&["g1", "g2"]).copied().collect()
}

/// Teams 0 and 1 with 23 players, `base + 1..`: 13 forwards, 7 defencemen, 3 goalies; the last of each is not dressed.
fn full() -> Value {
    let mut tpl = template();
    let like = tpl["players"][2].clone();
    for team in 0..2 {
        let base = 200 + 100 * team;
        let mut roster = json!({"numPlayers": 23, "teamId": team});
        let ids: Vec<i64> = (1..=23).map(|k| base + k).chain(std::iter::repeat_n(-1, 17)).collect();
        let dressed = |k: i64| i64::from(![13, 20, 23].contains(&k));
        roster["playerID"] = json!(ids);
        roster["rosterStatus"] = json!((1..=23).map(dressed).chain(std::iter::repeat_n(0, 17)).collect::<Vec<_>>());
        let slots = (1..=12).chain(14..=19).chain(21..=22);
        for (s, k) in regular().into_iter().zip(slots) {
            roster[s] = json!(base + k);
        }
        for (s, k) in [("pp1lw", 1), ("pp1c", 2), ("pp1rw", 3), ("pp1ld", 14), ("pp1rd", 15), ("s1", 2), ("s2", 1), ("s3", 5)] {
            roster[s] = json!(base + k);
        }
        tpl["teams"][team as usize]["roster"] = roster;
        for k in 1..=23 {
            let mut p = like.clone();
            for (f, v) in [("playerId", base + k), ("teamID", team), ("proTeamID", team),
                           ("position", if k <= 13 { k % 3 } else if k <= 20 { 3 } else { 4 })] {
                p["bio"][f] = json!(v);
            }
            tpl["players"].as_array_mut().unwrap().push(p);
        }
    }
    tpl
}

fn read(g: &Gm, p: &P, l: i64, team: i64) -> R<Value> {
    g.lg(p, l, &format!("team/{team}/roster"), None)
}
fn save(g: &Gm, p: &P, l: i64, team: i64, roster: &Value, slots: &[(&str, i64)]) -> R<Value> {
    let mut r = roster.clone();
    for (s, k) in slots {
        r[*s] = json!(200 + 100 * team + k);
    }
    r.as_object_mut().ok_or("no roster")?.remove("teamId");
    g.lg(p, l, "team/roster/update", Some(json!({"teamIds": [team], "rosters": [r]})))?;
    read(g, p, l, team)
}
/// The players in `slots`, counted from their team's first.
fn at(r: &Value, slots: &[&str]) -> Vec<i64> {
    slots.iter().map(|s| int(&r[*s]) % 100).collect()
}
/// Every dressed player has one regular slot, and nobody else.
fn whole(r: &Value) -> R {
    let mut on = at(r, &regular());
    on.sort_unstable();
    let mut dressed: Vec<i64> = arr(&r["playerID"]).iter().zip(arr(&r["rosterStatus"])).filter(|(_, s)| int(s) == 1).map(|(p, _)| int(p) % 100).collect();
    dressed.sort_unstable();
    eq!(on, dressed, "the dressed players, once each");
    Ok(())
}

fn swap(c: &Ctx) -> R {
    let g = Gm::start(c, &full())?;
    let u7 = g.user("user_7")?;
    let l = g.create(&u7, "L", 0)?;
    let r = read(&g, &u7, l, 0)?;
    eq!(at(&r, &["l1c", "l3c", "l2lw", "l4rw"]), vec![2, 8, 4, 12]);
    // The first line's centre to the third: the game posts him in both.
    let r = save(&g, &u7, l, 0, &r, &[("l3c", 2)])?;
    eq!(at(&r, &["l1c", "l3c"]), vec![8, 2], "moved down a line");
    whole(&r)?;
    // And one up.
    let r = save(&g, &u7, l, 0, &r, &[("l2lw", 12)])?;
    eq!(at(&r, &["l2lw", "l4rw", "l1c", "l3c"]), vec![12, 4, 8, 2], "moved up a line");
    whole(&r)?;
    // A forward on defence.
    let r = save(&g, &u7, l, 0, &r, &[("l3rd", 9)])?;
    eq!(at(&r, &["l3rd", "l3rw"]), vec![9, 19]);
    whole(&r)?;
    // Inside a line both halves come; the goalies the same.
    let r = save(&g, &u7, l, 0, &r, &[("l1lw", 3), ("l1rw", 1), ("g1", 22), ("g2", 21)])?;
    eq!(at(&r, &["l1lw", "l1rw", "g1", "g2"]), vec![3, 1, 22, 21]);
    whole(&r)?;
    // One from the bench for one on the lines.
    let mut sub = r.clone();
    for (p, s) in [(13, 1), (5, 0)] {
        let i = arr(&sub["playerID"]).iter().position(|x| int(x) == 200 + p).ok_or("not on the team")?;
        sub["rosterStatus"][i] = json!(s);
    }
    let before = at(&r, &regular());
    let r = save(&g, &u7, l, 0, &sub, &[("l2c", 13)])?;
    let want: Vec<i64> = before.iter().map(|p| if *p == 5 { 13 } else { *p }).collect();
    eq!(at(&r, &regular()), want, "nothing else moves");
    whole(&r)?;
    // A player may be in two special units.
    let r = save(&g, &u7, l, 0, &r, &[("pp2c", 2)])?;
    eq!(at(&r, &["pp1c", "pp2c"]), vec![2, 2]);
    Ok(())
}

/// What the advancing game posts for a team whose player `hurt` is out: all lines made anew, `fresh` dressed for him.
fn made(roster: &Value, team: i64, hurt: i64, fresh: i64) -> Value {
    let (base, mut r) = (200 + 100 * team, roster.clone());
    for group in [&FORWARDS[..], &DEFENCE[..]] {
        let mut on: Vec<i64> = group.iter().map(|s| int(&r[*s])).map(|p| if p == base + hurt { base + fresh } else { p }).collect();
        on.reverse();
        for (s, p) in group.iter().zip(on) {
            r[*s] = json!(p);
        }
    }
    for s in ["pp1lw", "pp1c", "pp1rw"] {
        r[s] = r[&s.replace("pp1", "l1")].clone();
    }
    for (p, s) in [(hurt, 0), (fresh, 1)] {
        if let Some(i) = arr(&r["playerID"]).iter().position(|x| int(x) == base + p) {
            r["rosterStatus"][i] = json!(s);
        }
    }
    r
}

fn advance(c: &Ctx) -> R {
    let g = Gm::start(c, &full())?;
    let (u7, u9) = (g.user("user_7")?, g.user("user_9")?);
    let l = g.create(&u7, "L", 0)?;
    // Team 1 is the CPU's: it plays the lines the game made.
    let mine = save(&g, &u7, l, 0, &read(&g, &u7, l, 0)?, &[("l3c", 2)])?;
    let cpu = read(&g, &u7, l, 1)?;
    g.lg(&u7, l, "tickprocessing/start", None)?;
    let theirs = made(&cpu, 1, 5, 13);
    let r = save(&g, &u7, l, 1, &theirs, &[])?;
    eq!(at(&r, &regular()), at(&theirs, &regular()), "a CPU team");
    // The commissioner's own: only the hurt man's slots change, twice posted or not.
    for _ in 0..2 {
        save(&g, &u7, l, 0, &made(&mine, 0, 5, 13), &[])?;
    }
    g.lg(&u7, l, "tickprocessing/end", None)?;
    let r = read(&g, &u7, l, 0)?;
    let want: Vec<i64> = at(&mine, &regular()).iter().map(|p| if *p == 5 { 13 } else { *p }).collect();
    eq!(at(&r, &regular()), want, "the GM's lines, the hurt player's slot apart");
    eq!(at(&r, &["pp1lw", "pp1c", "pp1rw", "pp1ld", "s1", "s2"]), vec![1, 2, 3, 14, 2, 1], "and his power play");
    ensure!(!at(&r, &["s3"]).contains(&5), "a hurt player shoots");
    whole(&r)?;
    // A GM saves his lines while the advance runs; two of his men are hurt, a forward and a defenceman.
    g.join(&u7, &u9, l, 1)?;
    let old = read(&g, &u7, l, 1)?;
    g.lg(&u7, l, "tickprocessing/start", None)?;
    let his = save(&g, &u9, l, 1, &read(&g, &u9, l, 1)?, &[("l1lw", 1), ("l4rw", 12)])?;
    let his = save(&g, &u9, l, 1, &his, &[("g1", 22), ("g2", 21)])?;
    let new = made(&made(&old, 1, 7, 5), 1, 16, 20);
    save(&g, &u7, l, 1, &new, &[])?;
    g.lg(&u7, l, "tickprocessing/end", None)?;
    let r = read(&g, &u9, l, 1)?;
    let want: Vec<i64> = at(&his, &regular()).iter().map(|p| match p { 7 => 5, 16 => 20, p => *p }).collect();
    eq!(at(&r, &regular()), want, "the lines he saved meanwhile");
    whole(&r)
}
