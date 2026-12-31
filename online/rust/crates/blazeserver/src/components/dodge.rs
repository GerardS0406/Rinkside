//! Dodging: leaving a searched HUT game or ranked Versus game between its pairing and its puck drop. The opponent's
//! name shows in the lobby, so players left when it was a good one.
//! - HUT (OSDK_gameMode 6): the dodger loses coins, more for each dodge of the day (hut/dodge.rs).
//! - Ranked Versus: the dodger may not search ranked Versus for a while, longer for each dodge of the day (`BANS`).
//!   Kept in memory: a restarted server has forgotten them.
//! Both games are told what leaving costs as they meet, over chat (MessagingComponent), type 'dodg', the line in
//! attribute 0xFF02 (online/client/match/dodge.cpp on the game side):
//!   server -> game: "warn\t<hut|versus>\t<coins|seconds>\t<seconds it holds>", "over" (leaving is free again),
//!                   "fined\t<coins taken>\t<the next one>", "banned\t<seconds left>"
//!   game -> server: "seen" (the warning is on the screen)
//! Only a game that said "seen" pays: an older one shows no warning.
//! A dodge is the player's own leaving. One the relay or the opponent's link report took out lost the connection; a
//! game that went away altogether is let off once a day, or closing it would be the way to dodge.

use std::collections::{HashMap, HashSet};
use std::sync::atomic::Ordering;
use std::sync::Arc;
use std::time::{Duration, Instant};

use blaze_proto::types::*;

use crate::components::forfeit_vote::send_line;
use crate::log::{log_info, log_warn};
use crate::state::games::{lobby, Game, Gm};
use crate::state::{Player, Server};

pub const DODGE_TYPE: u32 = 0x646F_6467; // 'dodg'
/// Leaving is free this long after the pairing: the opponent is away, or the match does not load. 99 of 100 HUT
/// matches dropped the puck within 114 s of it (production, December 2026).
const HOLDS: Duration = Duration::from_secs(180);
/// The search ban of a day's 1st, 2nd, ... ranked dodge, the last for any more.
const BANS: [Duration; 4] = [Duration::from_secs(2 * 60), Duration::from_secs(5 * 60), Duration::from_secs(10 * 60), Duration::from_secs(20 * 60)];
const LOGGER: &str = "Dodge";

/// A game's pairing: since when leaving costs, and who was warned.
#[derive(Default)]
pub struct Pairing {
    since: Option<Instant>,
    seen: HashSet<i64>,
}

struct Ban {
    day: i64,
    dodges: usize,
    until: Instant,
}

/// Under the games lock (Gm), by account id.
#[derive(Default)]
pub struct Dodges {
    bans: HashMap<i64, Ban>,
    /// The day the player's game last went away before a match.
    dropped: HashMap<i64, i64>,
}

impl Dodges {
    fn next_ban(&self, player: i64) -> Duration {
        let dodges = self.bans.get(&player).filter(|b| b.day == today()).map_or(0, |b| b.dodges);
        BANS[dodges.min(BANS.len() - 1)]
    }
}

fn today() -> i64 {
    crate::db::now() / 86_400
}

fn send(to: &Player, line: &str) {
    send_line(to, DODGE_TYPE, line);
}

/// The second player is in: both are told what leaving costs.
pub fn paired(srv: &Arc<Server>, gm: &mut Gm, game: u64) {
    let Some(g) = gm.games.get_mut(&game) else { return };
    let hut = g.is_ultimate_team();
    if !g.matchmade || g.data.max_player_capacity > 2 || g.members.len() != 2 || !(hut || g.is_ranked()) {
        return;
    }
    let since = Instant::now();
    g.dodge = Pairing { since: Some(since), seen: HashSet::new() };
    for p in g.members.iter().map(|m| m.player.clone()) {
        if !hut {
            send(&p, &format!("warn\tversus\t{}\t{}", gm.dodges.next_ban(p.id()).as_secs(), HOLDS.as_secs()));
            continue;
        }
        let srv = srv.clone();
        tokio::spawn(async move {
            let Some(hut) = srv.hut.get() else { return };
            match hut.next_dodge_fine(p.id()).await {
                Ok(fine) => {
                    let gm = srv.gm.lock().unwrap();
                    if gm.games.get(&game).is_some_and(|g| g.dodge.since == Some(since) && g.has(&p)) {
                        send(&p, &format!("warn\thut\t{fine}\t{}", HOLDS.as_secs()));
                    }
                }
                Err(e) => log_warn!(LOGGER, "game {game}: {} not warned: {e:?}", p.name),
            }
        });
    }
}

/// A 'dodg' line from a player.
pub fn received(srv: &Server, sender: &Player, text: Option<&str>) {
    if text.map(str::trim) != Some("seen") {
        return;
    }
    let mut gm = srv.gm.lock().unwrap();
    let Some(id) = gm.game_of(sender) else { return };
    if let Some(g) = gm.games.get_mut(&id).filter(|g| g.dodge.since.is_some()) {
        g.dodge.seen.insert(sender.id());
    }
}

/// Before the puck drops, while leaving costs.
fn holds(srv: &Server, g: &Game) -> bool {
    let before = lobby(g.data.game_state) || (g.data.game_state == GameState::IN_GAME && g.played_seconds(srv) == Some(0.0));
    before && g.dodge.since.is_some_and(|t| t.elapsed() < HOLDS)
}

/// The player leaves this game by their own doing (`dropped`: their game's connection closed). Call it before
/// games::remove, which ends the pairing.
pub fn leaving(srv: &Arc<Server>, gm: &mut Gm, game: u64, p: &Arc<Player>, dropped: bool) {
    let Some(g) = gm.games.get(&game) else { return };
    if g.members.len() != 2 || !g.has(p) || !g.dodge.seen.contains(&p.id()) || !holds(srv, g)
        || srv.draining.load(Ordering::SeqCst) || srv.link.failed(g.uuid()) {
        return;
    }
    let after = g.dodge.since.map_or(0.0, |t| t.elapsed().as_secs_f64());
    let hut = g.is_ultimate_team();
    if dropped && gm.dodges.dropped.insert(p.id(), today()) != Some(today()) {
        return log_info!(LOGGER, "game {game}: {} went away {after:.1} s after the pairing, let off once a day", p.name);
    }
    if !hut {
        let ban = gm.dodges.next_ban(p.id());
        let b = gm.dodges.bans.entry(p.id()).or_insert(Ban { day: today(), dodges: 0, until: Instant::now() });
        if b.day != today() {
            (b.day, b.dodges) = (today(), 0);
        }
        b.dodges += 1;
        b.until = Instant::now() + ban;
        log_info!(LOGGER, "game {game}: {} dodged {after:.1} s after the pairing (number {} today): no ranked search for {} s",
            p.name, b.dodges, ban.as_secs());
        return send(p, &format!("banned\t{}", ban.as_secs()));
    }
    let (srv, p) = (srv.clone(), p.clone());
    srv.clone().link.spawn(async move {
        let Some(hut) = srv.hut.get() else { return };
        match hut.fine_dodge(p.id()).await {
            Ok((paid, next)) => {
                log_info!(LOGGER, "game {game}: {} dodged {after:.1} s after the pairing: {paid} coins, the next {next}", p.name);
                send(&p, &format!("fined\t{paid}\t{next}"));
            }
            Err(e) => log_warn!(LOGGER, "game {game}: {} dodged, not fined: {e:?}", p.name),
        }
    });
}

/// Somebody left (games::remove): leaving is free for the one still there.
pub fn split(g: &mut Game, leaver: &Player) {
    if std::mem::take(&mut g.dodge).since.is_some() {
        for m in g.members.iter().filter(|m| m.player.id() != leaver.id()) {
            send(&m.player, "over");
        }
    }
}

/// A banned player's ranked search or join is refused, and their game told how long the ban still is.
pub fn banned(gm: &Gm, p: &Player) -> bool {
    let Some(left) = gm.dodges.bans.get(&p.id()).map(|b| b.until.saturating_duration_since(Instant::now())).filter(|l| !l.is_zero()) else { return false };
    let seconds = left.as_secs_f64().ceil() as u64;
    log_info!(LOGGER, "{}: ranked search refused, {seconds} s of the ban left", p.name);
    send(p, &format!("banned\t{seconds}"));
    true
}
