//! `dodge`: leaving a searched HUT game or ranked Versus game before its puck drop (blazeserver components/dodge.rs),
//! with stand-in games on one server and a throwaway PostgreSQL. What could go wrong, and is checked here:
//! the warning missing or with the wrong price; a dodge not charged, charged twice, or the opponent charged; a balance
//! under zero; the day's count not going up, or not starting again the next day; a player charged who was not warned,
//! who left when the opponent had, whose link was reported lost, whose game dropped (once a day), or after the match;
//! a dodge while the match loads left free; a ban that does not hold, holds for unranked Versus or the opponent,
//! never ends, or does not get longer; a search that does not say what a dodge will cost, says it for a mode where it
//! costs nothing, or leaves its card up when cancelled; an opponent paid for a match dodged in the lobby, or not paid (or
//! paid twice) the online win of one left after it started, or the dodger let off the coins by that result. The last takes the first ban's two minutes: everything else runs beside it.

use std::net::SocketAddr;
use std::path::Path;
use std::time::{Duration, Instant};

use blaze_proto::tdf::{tag, Map, ObjectType, Struct, Value, T_INT, T_STRING};

use crate::client::{self, Client};
use crate::conformance::Report;
use crate::dbchecks::{self, e, sign};
use crate::fakematch::FakeMatch;
use crate::hutchecks::{club, must, play};
use crate::pg::Pg;
use crate::proto::*;

const S: Duration = Duration::from_secs(1);
const DODGE: u32 = 0x646F_6467;
const OPEN_RANKED: u32 = 2 | 32;
const POST_GAME: i128 = 4;

fn search(c: &mut Client, mode: &str, roster: &str, settings: u32) -> Result<u32, String> {
    let mut s = client::search(mode, roster);
    s.fields.retain(|(t, _)| *t != tag("GSET"));
    c.call("GameManager.startMatchmaking", &s.with("GSET", settings)).map(|r| r.error).map_err(e)
}

/// The next dodge line, as its fields; the ones a search brings are for `any_line`.
fn line(c: &mut Client, wait: Duration) -> Option<Vec<String>> {
    let until = Instant::now() + wait;
    loop {
        let l = any_line(c, until.saturating_duration_since(Instant::now()))?;
        if l[0] != "search" {
            return Some(l);
        }
    }
}

fn any_line(c: &mut Client, wait: Duration) -> Option<Vec<String>> {
    let n = c.wait_note("MessagingComponent.NotifyMessage", wait, |n| n.strukt("PYLD").and_then(|p| p.int("TYPE")) == Some(DODGE as i128))?;
    let text = client::map_strings(n.strukt("PYLD")?, "ATTR").first()?.1.clone();
    Some(text.split('\t').map(String::from).collect())
}

fn is(l: &Option<Vec<String>>, want: &str) -> bool {
    l.as_ref().is_some_and(|l| l.join(" ") == want)
}

fn seen(c: &mut Client) -> Result<(), String> {
    c.call("MessagingComponent.sendMessage", &Struct::new()
        .with("ATTR", Value::Map(Map { key: T_INT, val: T_STRING, items: vec![(Value::Int(0xFF02), Value::from("seen"))] }))
        .with("FLAG", 0u32).with("TYPE", DODGE).with("TIDS", client::ints(&[0]))
        .with("TTYP", Value::ObjectType(ObjectType { component: 4, ty: 1 }))).map(drop).map_err(e)
}

/// One searches alone and cancels: what it is told as each happens.
fn alone(c: &mut Client, mode: &str, settings: u32) -> Result<(Option<Vec<String>>, Option<Vec<String>>), String> {
    c.notes.clear();
    let error = search(c, mode, "alone", settings)?;
    if error != 0 {
        return Err(format!("{}: search refused, {}", c.name, error_name(error)));
    }
    let begun = any_line(c, 2 * S);
    c.call("GameManager.cancelMatchmaking", &Struct::new().with("MSID", 0u32)).map_err(e)?;
    Ok((begun, any_line(c, 2 * S)))
}

/// Both search and are matched: the game's id.
fn pair(a: &mut Client, b: &mut Client, mode: &str, roster: &str, settings: u32) -> Result<i128, String> {
    for c in [&mut *a, &mut *b] {
        c.notes.clear();
        // The one a split left behind has its next Versus search refused once.
        if search(c, mode, roster, settings)? != 0 && search(c, mode, roster, settings)? != 0 {
            return Err(format!("{}: search refused", c.name));
        }
    }
    let id = |c: &mut Client| c.wait_note("GameManager.NotifyGameSetup", 20 * S, |_| true).and_then(|n| n.strukt("GAME").and_then(|g| g.int("GID")));
    match (id(a), id(b)) {
        (Some(x), Some(y)) if x == y => Ok(x),
        other => Err(format!("{roster}: not matched: {other:?}")),
    }
}

fn leave(c: &mut Client, game: i128) -> Result<(), String> {
    let id = c.id;
    c.call("GameManager.removePlayer", &Struct::new().with("GID", game).with("PID", id).with("REAS", REMOVED_PLAYER_LEFT)).map(drop).map_err(e)
}

fn pucks(pg: &Pg, c: &Client) -> i64 {
    pg.sql(&format!("SELECT pucks FROM hut_general_info WHERE user_id = {}", c.id)).ok().and_then(|s| s.trim().parse().ok()).unwrap_or(-1)
}

struct Hut<'a> {
    report: &'a Report,
    pg: &'a Pg,
    core: SocketAddr,
}

impl Hut<'_> {
    /// Two clubs with these coins.
    fn clubs(&self, tag: &str, xuid: u64, coins: i64) -> Result<(Client, Client), String> {
        let make = |s: &str, i: u64| -> Result<Client, String> {
            let (mut c, _) = sign(self.core, (&format!("{tag}{s}"), xuid + i))?;
            club(&mut c, &format!("Club {tag}{s}"))?;
            self.pg.sql(&format!("UPDATE hut_general_info SET pucks = {coins} WHERE user_id = {}", c.id))?;
            Ok(c)
        };
        Ok((make("a", 0)?, make("b", 1)?))
    }

    fn fines(&self) -> Result<(), String> {
        let r = self.report;
        let (mut a, mut b) = self.clubs("dga", 8100, 3500)?;
        let (begun, ended) = alone(&mut a, "6", 2)?;
        r.check("a HUT search says what a dodge will cost, and that it ended when cancelled", is(&begun, "search hut 1000") && is(&ended, "over"), format!("{begun:?} {ended:?}"));
        for (i, (warn, fined, left)) in [("warn hut 1000 180", "fined 1000 2000", 2500), ("warn hut 2000 180", "fined 2000 4000", 500), ("warn hut 4000 180", "fined 500 8000", 0),
            ("warn hut 8000 180", "fined 0 8000", 0)].into_iter().enumerate() {
            let g = pair(&mut a, &mut b, "6", "dga", 2)?;
            let (wa, wb) = (line(&mut a, 3 * S), line(&mut b, 3 * S));
            r.check(&format!("dodge {}: the dodger is warned of its price, the opponent of the first", i + 1), is(&wa, warn) && is(&wb, "warn hut 1000 180"), format!("{wa:?} {wb:?}"));
            seen(&mut a)?;
            seen(&mut b)?;
            leave(&mut a, g)?;
            let (la, lb) = (line(&mut a, 3 * S), line(&mut b, 3 * S));
            leave(&mut b, g)?;
            let more = line(&mut b, S);
            r.check(&format!("dodge {}: the dodger pays, once and never under 0; the opponent, told it is over, pays nothing", i + 1),
                is(&la, fined) && is(&lb, "over") && more.is_none() && pucks(self.pg, &a) == left && pucks(self.pg, &b) == 3500,
                format!("{la:?} {lb:?} {more:?}, coins {} and {}", pucks(self.pg, &a), pucks(self.pg, &b)));
        }
        let (begun, _) = alone(&mut a, "6", 2)?;
        r.check("a dodger's next search says the higher price", is(&begun, "search hut 8000"), format!("{begun:?}"));
        self.pg.sql(&format!("UPDATE hut_tournaments SET tournament_data = convert_to((extract(epoch FROM now())::bigint / 86400 - 1)::text || ':4', 'UTF8') \
            WHERE user_id = {} AND tournament_type = 13", a.id))?;
        pair(&mut a, &mut b, "6", "dga", 2)?;
        let w = line(&mut a, 3 * S);
        r.check("the next day the price is the first again", is(&w, "warn hut 1000 180"), format!("{w:?}"));
        Ok(())
    }

    fn free(&self) -> Result<(), String> {
        let r = self.report;
        let (mut a, mut b) = self.clubs("dgf", 8110, 3000)?;
        let both = |a: &Client, b: &Client| (pucks(self.pg, a), pucks(self.pg, b));
        let g = pair(&mut a, &mut b, "6", "dgf", 2)?;
        line(&mut a, 3 * S);
        leave(&mut a, g)?;
        let l = line(&mut a, S);
        r.check("a game that did not say seen pays nothing", l.is_none() && both(&a, &b) == (3000, 3000), format!("{l:?} {:?}", both(&a, &b)));
        leave(&mut b, g)?;

        let g = pair(&mut a, &mut b, "6", "dgf", 2)?;
        for c in [&mut a, &mut b] {
            line(c, 3 * S);
            seen(c)?;
        }
        let targ = |id: i64| Struct::new().with("GID", g).with("TARG", client::structs(vec![Struct::new().with("PID", id).with("STAT", CONN_DISCONNECTED)]));
        let own = targ(a.id);
        a.call("GameManager.updateMeshConnection", &own).map_err(e)?;
        leave(&mut a, g)?;
        leave(&mut b, g)?;
        std::thread::sleep(S);
        r.check("a lost link is no dodge", both(&a, &b) == (3000, 3000), format!("{:?}", both(&a, &b)));
        Ok(())
    }

    fn in_match(&self) -> Result<(), String> {
        let r = self.report;
        let (mut a, mut b) = self.clubs("dgm", 8120, 3000)?;
        for (name, states, left) in [("leaving while the match loads is a dodge", vec![GAME_STATE_IN_GAME], 2000), ("leaving after the match is none", vec![GAME_STATE_IN_GAME, POST_GAME], 2000)] {
            let g = pair(&mut a, &mut b, "6", "dgm", 2)?;
            for c in [&mut a, &mut b] {
                line(c, 3 * S);
                seen(c)?;
            }
            for s in states {
                for c in [&mut a, &mut b] {
                    c.call("GameManager.advanceGameState", &Struct::new().with("GID", g).with("GSTA", s)).map_err(e)?;
                }
            }
            leave(&mut a, g)?;
            leave(&mut b, g)?;
            std::thread::sleep(S);
            r.check(name, pucks(self.pg, &a) == left && pucks(self.pg, &b) == 3000, format!("coins {} and {}", pucks(self.pg, &a), pucks(self.pg, &b)));
        }
        Ok(())
    }

    /// An online win pays however early the opponent left (card_house.rs play_game), and its start is sent before the
    /// puck drops: the fine and that pay must both come out right.
    fn paid_win(&self) -> Result<(), String> {
        let (mut a, mut b) = self.clubs("dgw", 8160, 3000)?;
        for (name, started, left) in [("dodged in the lobby: the dodger pays, the opponent's game pays nothing", false, (2000, 3000)),
            ("dodged while the match loads: the dodger pays the day's second price, the opponent is paid the win, once", true, (0, 4165))] {
            let g = pair(&mut a, &mut b, "6", "dgw", 2)?;
            for c in [&mut a, &mut b] {
                line(c, 3 * S);
                seen(c)?;
                must(c, "matchRegisterStart", Struct::new().with("GMID", g).with("ONL", 1))?;
                if started {
                    must(c, "playGame", play(1, 0, 0, &[]))?;
                    c.call("GameManager.advanceGameState", &Struct::new().with("GID", g).with("GSTA", GAME_STATE_IN_GAME)).map_err(e)?;
                }
            }
            leave(&mut a, g)?;
            must(&mut a, "playGame", play(2, 2, 0, &[]))?;
            for _ in 0..2 {
                must(&mut b, "playGame", play(2, 1, 1165, &[]))?;
            }
            leave(&mut b, g)?;
            std::thread::sleep(S);
            let coins = (pucks(self.pg, &a), pucks(self.pg, &b));
            self.report.check(name, coins == left, format!("coins {coins:?}, want {left:?}"));
        }
        Ok(())
    }

    fn drops(&self) -> Result<(), String> {
        let (mut a, mut b) = self.clubs("dgd", 8130, 3000)?;
        for (name, left) in [("a game that drops is let off once a day", 3000), ("the second time that day it is a dodge", 2000)] {
            let g = pair(&mut a, &mut b, "6", "dgd", 2)?;
            for c in [&mut a, &mut b] {
                line(c, 3 * S);
                seen(c)?;
            }
            drop(a);
            std::thread::sleep(2 * S);
            leave(&mut b, g)?;
            a = sign(self.core, ("dgda", 8130))?.0;
            self.report.check(name, pucks(self.pg, &a) == left && pucks(self.pg, &b) == 3000, format!("coins {} and {}", pucks(self.pg, &a), pucks(self.pg, &b)));
        }
        Ok(())
    }
}

fn ranked(r: &Report, core: SocketAddr) -> Result<(), String> {
    let (mut a, _) = sign(core, ("dgra", 8140))?;
    let (mut b, _) = sign(core, ("dgrb", 8141))?;
    let (begun, ended) = alone(&mut a, "1", OPEN_RANKED)?;
    r.check("ranked: a search says what a dodge will cost, and that it ended when cancelled", is(&begun, "search versus 120") && is(&ended, "over"), format!("{begun:?} {ended:?}"));
    let g = pair(&mut a, &mut b, "1", "dgr", OPEN_RANKED)?;
    let (wa, wb) = (line(&mut a, 3 * S), line(&mut b, 3 * S));
    r.check("ranked: both are warned of a ban of 2 minutes", is(&wa, "warn versus 120 180") && is(&wb, "warn versus 120 180"), format!("{wa:?} {wb:?}"));
    seen(&mut a)?;
    seen(&mut b)?;
    leave(&mut a, g)?;
    let since = Instant::now();
    let l = line(&mut a, 3 * S);
    leave(&mut b, g)?;
    a.notes.clear();
    let error = search(&mut a, "1", "dgr", OPEN_RANKED)?;
    let told = line(&mut a, 3 * S);
    let seconds: i32 = told.as_ref().and_then(|t| t.get(1)?.parse().ok()).unwrap_or(-1);
    r.check("ranked: the dodger's search is refused, and it is told the time left", is(&l, "banned 120") && error == GM_ERR_NO_JOINABLE_GAMES && (110..=120).contains(&seconds),
        format!("{l:?}, search {}, {told:?}", error_name(error)));
    let unranked = search(&mut a, "1", "dgr-unranked", 2)?;
    r.check("ranked: the dodger may search unranked Versus", unranked == 0, error_name(unranked));
    search(&mut b, "1", "dgr", OPEN_RANKED)?; // refused once after the split
    b.notes.clear();
    let other = search(&mut b, "1", "dgr", OPEN_RANKED)?;
    r.check("ranked: the opponent is not banned", other == 0 && line(&mut b, S).is_none(), error_name(other));
    while since.elapsed() < 121 * S {
        std::thread::sleep((121 * S).saturating_sub(since.elapsed()).min(20 * S));
        for c in [&mut a, &mut b] {
            c.call("UtilComponent.ping", &Struct::new()).map_err(e)?;
        }
    }
    let g = pair(&mut a, &mut b, "1", "dgr", OPEN_RANKED)?;
    let w = line(&mut a, 3 * S);
    r.check("ranked: the ban ends, and the next one of the day is 5 minutes", is(&w, "warn versus 300 180"), format!("{w:?}"));
    seen(&mut a)?;
    leave(&mut a, g)?;
    let l = line(&mut a, 3 * S);
    r.check("ranked: the second dodge bans for 5 minutes", is(&l, "banned 300"), format!("{l:?}"));
    Ok(())
}

fn unranked(r: &Report, core: SocketAddr) -> Result<(), String> {
    let (mut a, _) = sign(core, ("dgua", 8150))?;
    let (mut b, _) = sign(core, ("dgub", 8151))?;
    let (begun, ended) = alone(&mut a, "1", 2)?;
    r.check("an unranked Versus search says nothing of dodging", begun.is_none() && ended.is_none(), format!("{begun:?} {ended:?}"));
    pair(&mut a, &mut b, "1", "dgu", 2)?;
    let w = line(&mut a, 2 * S);
    r.check("an unranked Versus game warns nobody", w.is_none(), format!("{w:?}"));
    Ok(())
}

pub fn run(exe: &Path, out: &Path) -> serde_json::Value {
    let report = Report::default();
    let started = Instant::now();
    let fake = FakeMatch::start().expect("fake match server");
    report.section("dodge", || {
        let pg = Pg::start("dodge")?;
        pg.reset().and_then(|_| dbchecks::seed_hut(&pg))?;
        let srv = dbchecks::start(exe, &out.join("main"), &pg, &fake, &["HutStartingCredits: 1000"])?;
        let (r, core) = (&report, srv.core);
        let hut = Hut { report: r, pg: &pg, core };
        std::thread::scope(|s| {
            s.spawn(|| r.section("HUT fines", || hut.fines()));
            s.spawn(|| r.section("HUT, leaving that is free", || hut.free()));
            s.spawn(|| r.section("HUT, a started match", || hut.in_match()));
            s.spawn(|| r.section("HUT, a dodge and the win's pay", || hut.paid_win()));
            s.spawn(|| r.section("HUT, a dropped game", || hut.drops()));
            s.spawn(|| r.section("ranked Versus", || ranked(r, core)));
            s.spawn(|| r.section("unranked Versus", || unranked(r, core)));
        });
        Ok(())
    });
    crate::conformance::finish(report, started, serde_json::json!({}))
}
