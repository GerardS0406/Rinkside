//! What a head-to-head game's set-up reads (docs/online/gm-connected.md 1.5a): each console reads both teams, the match
//! is a lockstep simulation, so both must get the same bytes. How it can go wrong:
//! - a trade, a line-up or a rating saved between the two reads, or while both are answered, reaches one console only;
//! - the server restarts between the two reads and forgets the first;
//! - an answer is kept that should not be: a later game's, another league's, one without the id (an older client, a
//!   menu), a save, one that says who asks, an error;
//! - someone outside the league fixes what its GMs will read, or a member fills the disk;
//! - a console saves a roster it got as a kept answer, and undoes another member's move.

use super::gmc::{arr, int, template, Gm, P};
use crate::check::{Check, Ctx};
use crate::http;
use crate::util::R;
use crate::{ensure, eq};
use serde_json::{json, Value};
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::Duration;

pub fn checks() -> Vec<Check> {
    vec![
        Check { name: "gmc.game_reads_same_for_both", run: same_for_both, covers: &[] },
        Check { name: "gmc.game_reads_at_once", run: at_once, covers: &[] },
        Check { name: "gmc.game_reads_not_kept", run: not_kept, covers: &[] },
        Check { name: "gmc.game_reads_expire", run: expire, covers: &[] },
    ]
}

pub const NOT_BLACK_BOX: &[(&str, &str)] = &[];

const GAME: &str = "18446744073709551615"; // the largest id

/// The set-up's reads of teams 0 and 1 (their farm teams are 2 and 3).
fn reads() -> Vec<(String, Option<Value>)> {
    let teams = json!({"listTeamId": [0, 1, 2, 3]});
    let mut out = vec![
        ("teamstrategy/list".to_string(), Some(teams.clone())),
        ("states/list".to_string(), Some(json!({"states": [{"type": 83, "tier": 0}, {"type": 90, "tier": 0}]}))),
        ("settings/info".to_string(), None),
        ("team/info".to_string(), Some(teams.clone())),
        ("team/roster".to_string(), Some(teams)),
        ("player/11/info".to_string(), None),
    ];
    for t in 0..2 {
        out.push((format!("team/{t}/players?firstResult=0&maxResults=50"), None));
        out.push((format!("team/{t}/roster"), None));
        out.push((format!("team/{t}/teambyaisettings/info"), None));
        out.push((format!("proteam/{t}/roster/org/player"), None));
    }
    out
}

/// A league request's status and bytes, with a game's id when `game` is not empty.
fn ask(port: u16, p: &P, league: i64, game: &str, path: &str, body: Option<&Value>) -> R<(u16, Vec<u8>)> {
    let mut h = vec![("X-RinkSide-Ticket", p.ticket.as_str())];
    if !game.is_empty() {
        h.push(("X-RinkSide-Game", game));
    }
    let raw = body.map(|b| b.to_string().into_bytes()).unwrap_or_default();
    let method = if body.is_some() { "POST" } else { "GET" };
    let r = http::request(port, method, &format!("/nhl16_hm/2016/protected/competition/{league}/{path}"), &h, &raw)?;
    Ok((r.status, r.body))
}

fn all(g: &Gm, p: &P, league: i64, game: &str) -> R<Vec<(String, Vec<u8>)>> {
    let mut out = Vec::new();
    for (path, body) in reads() {
        let (st, text) = ask(g.s.http_port, p, league, game, &path, body.as_ref())?;
        eq!(st, 200, "{path}");
        out.push((path, text));
    }
    Ok(out)
}

/// Changes what every kind of read answers: a rating, a line-up, a strategy, a setting and a state.
fn change(g: &Gm, boss: &P, gm: &P, league: i64, n: i64) -> R {
    g.lg(gm, league, "player/11/update", Some(json!({"bio": {"playerId": 11, "jersey": n}})))?;
    g.lg(gm, league, "team/1/teambyaisettings/update", Some(json!({"forecheck": n})))?;
    g.lg(boss, league, "settings/update", Some(json!({"gametimeticklength": n})))?;
    g.lg(boss, league, "states/update", Some(json!({"states": [{"type": 83, "tier": 0, "value": n}]})))?;
    g.lg(gm, league, "team/roster/update", Some(line_up(n)))?;
    Ok(())
}

/// Team 1's roster, its two players in one order or the other.
fn line_up(n: i64) -> Value {
    let mut ids = vec![json!(10), json!(11)];
    ids.extend(std::iter::repeat_n(json!(-1), 38));
    if n % 2 == 1 {
        ids.swap(0, 1);
    }
    json!({"teamIds": [1], "rosters": [{"numPlayers": 2, "playerID": ids}]})
}

fn start(c: &Ctx) -> R<(Gm, P, P, i64)> {
    let g = Gm::start(c, &template())?;
    let (boss, gm) = (g.user("user_1")?, g.user("user_2")?);
    let l = g.create(&boss, "L", 0)?;
    g.join(&boss, &gm, l, 1)?;
    Ok((g, boss, gm, l))
}

fn same_for_both(c: &Ctx) -> R {
    let (mut g, boss, gm, l) = start(c)?;
    change(&g, &boss, &gm, l, 1)?;
    let first = all(&g, &boss, l, GAME)?;
    change(&g, &boss, &gm, l, 2)?;
    g.s.restart()?;
    let second = all(&g, &gm, l, GAME)?;
    let live = all(&g, &gm, l, "")?;
    let mut changed = 0;
    for ((path, a), ((_, b), (_, now))) in first.iter().zip(second.iter().zip(&live)) {
        eq!(String::from_utf8_lossy(b), String::from_utf8_lossy(a), "{path}: the other console");
        changed += (a != now) as i32;
    }
    // Every read whose record changed differs live: the equality above is not two unchanged answers.
    ensure!(changed >= 7, "only {changed} of {} reads changed", first.len());
    // The next game, and a lost reply asked for again.
    let next = all(&g, &gm, l, "77")?;
    ensure!(next == live, "another game reads the league as it is");
    ensure!(all(&g, &boss, l, GAME)? == first, "asked again");
    Ok(())
}

fn at_once(c: &Ctx) -> R {
    // Both consoles read within a few milliseconds of each other while a GM keeps saving line-ups and ratings.
    let (g, boss, gm, l) = start(c)?;
    let port = g.s.http_port;
    let body = json!({"listTeamId": [0, 1]});
    let done = AtomicBool::new(false);
    let (boss, gm, body, done) = (&boss, &gm, &body, &done);
    let mut moved = 0;
    std::thread::scope(|s| -> R {
        let writer = s.spawn(move || -> R {
            let mut n = 0;
            while !done.load(Ordering::SeqCst) {
                n += 1;
                let save = json!({"bio": {"playerId": 11, "jersey": n % 99}});
                eq!(ask(port, gm, l, "", "player/11/update", Some(&save))?.0, 200);
                eq!(ask(port, gm, l, "", "team/roster/update", Some(&line_up(n)))?.0, 200);
            }
            Ok(())
        });
        let mut read = || -> R {
            for game in 1..=60 {
                let id = game.to_string();
                for path in ["team/roster", "team/1/players?firstResult=0&maxResults=50"] {
                    let b = path.ends_with("roster").then_some(body);
                    let one = s.spawn({ let id = id.clone(); move || ask(port, boss, l, &id, path, b) });
                    std::thread::sleep(Duration::from_millis(game % 6 * 2));
                    let two = ask(port, gm, l, &id, path, b)?;
                    let live = ask(port, gm, l, "", path, b)?;
                    let one = one.join().map_err(|_| "a reader panicked")??;
                    eq!((one.0, String::from_utf8_lossy(&one.1)), (200, String::from_utf8_lossy(&two.1)), "game {id} {path}");
                    moved += (live.1 != two.1) as i32;
                }
            }
            Ok(())
        };
        let result = read();
        done.store(true, Ordering::SeqCst);
        writer.join().map_err(|_| "the writer panicked")??;
        result
    })?;
    // Else the reads were the same because nothing changed between them.
    ensure!(moved >= 20, "the league had changed after only {moved} of 120 reads");
    Ok(())
}

fn not_kept(c: &Ctx) -> R {
    let (g, boss, gm, l) = start(c)?;
    let port = g.s.http_port;
    let stranger = g.user("user_3")?;
    let rows = |why: &str| -> R<i64> {
        g.count("SELECT COUNT(*) FROM gmc_game_reads WHERE league = ?", l).map_err(|e| format!("{why}: {}", e.0).into())
    };
    let jersey = |p: &P, game: &str| -> R<i64> {
        let v: Value = serde_json::from_slice(&ask(port, p, l, game, "player/11/info", None)?.1)?;
        Ok(int(&v["bio"]["jersey"]))
    };
    let save = |n: i64| g.lg(&gm, l, "player/11/update", Some(json!({"bio": {"playerId": 11, "jersey": n}}))).map(|_| ());
    save(5)?;
    // No id, one that is none, and one from outside the league: the league as it is, nothing kept.
    for game in ["", "0", "-1", "+7", "abc", "18446744073709551616", "000000000000000000007"] {
        eq!(jersey(&gm, game)?, 5, "{game:?}");
    }
    eq!(jersey(&stranger, "7")?, 5);
    eq!(rows("nothing kept")?, 0);
    save(6)?;
    eq!(jersey(&gm, "7")?, 6, "a stranger fixed nothing");
    // Saves go through with the id; what says who asks is not kept; an error is not.
    eq!(ask(port, &gm, l, "7", "player/11/update", Some(&json!({"bio": {"playerId": 11, "jersey": 8}})))?.0, 200);
    eq!((jersey(&gm, "")?, jersey(&boss, "7")?), (8, 6), "saved, and the game's answer stays");
    eq!(jersey(&stranger, "7")?, 6, "a spectator sees the same teams");
    let mine = |p: &P| -> R<Value> { Ok(serde_json::from_slice(&ask(port, p, l, "7", "member/info", None)?.1)?) };
    ensure!(mine(&boss)?["member"][0]["personaid"] != mine(&gm)?["member"][0]["personaid"], "each member's own record");
    eq!(ask(port, &gm, l + 1, "7", "settings/info", None)?.0, 404);
    eq!(rows("one read")?, 1);

    // A kept roster is not a reading of the list as it is now: the boss moves player 11 away between the gm's own
    // reading and his kept answer, and the gm's save of that old list does not bring him back.
    let teams = json!({"listTeamId": [1]});
    ask(port, &gm, l, "", "team/roster", Some(&teams))?;
    ask(port, &boss, l, "8", "team/roster", Some(&teams))?;
    let mut ids = vec![json!(10)];
    ids.extend(std::iter::repeat_n(json!(-1), 39));
    g.lg(&boss, l, "team/roster/update", Some(json!({"teamIds": [1], "rosters": [{"numPlayers": 1, "playerID": ids}]})))?;
    let old: Value = serde_json::from_slice(&ask(port, &gm, l, "8", "team/roster", Some(&teams))?.1)?;
    ensure!(arr(&old["rosters"][0]["playerID"]).contains(&json!(11)), "the kept list has him: {old}");
    let mut posted = old["rosters"][0].clone();
    posted.as_object_mut().ok_or("no roster")?.remove("teamId");
    g.lg(&gm, l, "team/roster/update", Some(json!({"teamIds": [1], "rosters": [posted]})))?;
    let now = g.lg(&boss, l, "team/roster", Some(teams))?;
    ensure!(!arr(&now["rosters"][0]["playerID"]).contains(&json!(11)), "the boss's move was undone: {now}");
    Ok(())
}

fn expire(c: &Ctx) -> R {
    let (mut g, boss, gm, l) = start(c)?;
    let first = all(&g, &boss, l, GAME)?;
    change(&g, &boss, &gm, l, 3)?;
    // Eleven minutes later. The database is only written while the server is stopped.
    g.s.stop();
    g.db()?.execute("UPDATE gmc_game_reads SET at = at - 660", [])?;
    g.s.restart()?;
    let later = all(&g, &gm, l, GAME)?;
    ensure!(later != first && later == all(&g, &gm, l, "")?, "the old answers are gone");
    eq!(g.count("SELECT COUNT(*) FROM gmc_game_reads WHERE league = ? AND at < strftime('%s', 'now') - 600", l)?, 0);
    // A member who asks for game after game is refused, not answered with something the opponent may not get.
    g.s.stop();
    let db = g.db()?;
    for i in 0..1000 {
        db.execute("INSERT INTO gmc_game_reads VALUES (?, ?, 'x', ?, strftime('%s', 'now'), '{}')",
                   rusqlite::params![l, format!("9{i}"), gm.x as i64])?;
    }
    drop(db);
    g.s.restart()?;
    eq!(ask(g.s.http_port, &gm, l, "5", "settings/info", None)?.0, 503);
    eq!(ask(g.s.http_port, &boss, l, "5", "settings/info", None)?.0, 200, "the other GM");
    eq!(ask(g.s.http_port, &gm, l, "5", "settings/info", None)?.0, 200, "kept by the other GM");
    eq!(ask(g.s.http_port, &gm, l, "", "settings/info", None)?.0, 200, "without a game");
    Ok(())
}
