//! Coins for online matches outside HUT (hut/outside.rs has the amounts). Each player's own report of a match pays them
//! once: the server works the coins out, keeps them for the player's next claim and tells their game, which holds the
//! balance (online/client/hut/mode_coins.cpp). Over chat (MessagingComponent), type 'mcoi', the line in attribute 0xFF02:
//!   game -> server: "played" (the player has used the controller enough in this match; without it nothing is paid, so
//!                   nobody earns by being away, and a game from before this is paid nothing it could not hold)
//!   server -> game: "paid\t<coins>" (the whole match's, 0 for none)
//! Nothing: HUT (it has its own awards), shootouts, practices, a match left or quit before its end.

use std::collections::HashSet;
use std::sync::Arc;

use blaze_proto::Value;

use crate::components::forfeit_vote::send_line;
use crate::hut::outside::{amount, Match};
use crate::log::{log_info, log_warn};
use crate::state::games::{arcade_drop_in, Game};
use crate::state::{results, Player, Server};

pub const COINS_TYPE: u32 = 0x6D63_6F69; // 'mcoi'
const LOGGER: &str = "ModeCoins";

/// A game's players who used the controller, and those paid for it.
#[derive(Default)]
pub struct Coins {
    played: HashSet<i64>,
    paid: HashSet<i64>,
}

/// A 'mcoi' line from a player.
pub fn received(srv: &Server, sender: &Player, text: Option<&str>) {
    if text.map(str::trim) != Some("played") {
        return;
    }
    let mut gm = srv.gm.lock().unwrap();
    if let Some(g) = gm.playing_in(sender).and_then(|id| gm.games.get_mut(&id)) {
        g.coins.played.insert(sender.id());
    }
}

/// What the reporter earned, and whether against a human; None: nothing to say (a mode that pays nothing, or paid already).
fn earned(srv: &Server, g: &mut Game, reporter: i64, lines: &[(Value, Value)]) -> Option<(i32, bool)> {
    if !matches!(g.attr("OSDK_gameMode"), Some("1" | "3" | "5")) || g.is_practice() || srv.link.failed(g.uuid()) {
        return None;
    }
    let roster = results::players(g.id())?;
    let on = |of: i64, tag: &str| lines.iter().find(|(k, _)| k.as_int() == Some(of as i128))
        .and_then(|(_, v)| v.as_struct()).and_then(|s| s.int(tag)).unwrap_or(0) != 0;
    if !g.coins.played.contains(&reporter) || !g.coins.paid.insert(reporter) {
        return None;
    }
    let minutes = g.attr("PeriodLength").and_then(|m| m.parse::<f64>().ok()).filter(|m| *m > 0.0).unwrap_or(5.0);
    let in_match = g.played_seconds(srv).or(g.last_played).unwrap_or(0.0);
    let played = g.mid.joined_for(reporter).map_or(in_match, |t| t.min(in_match));
    let (win, loss) = (on(reporter, "WINS"), on(reporter, "LOSS"));
    // A player who leaves a team game has no result on their own line; a club game has none for anybody, but it ends.
    let left = on(reporter, "QUIT") || on(reporter, "DISC") || (!win && !loss && in_match < 3.0 * minutes * 60.0);
    if left {
        return Some((0, false));
    }
    let opponent = if g.mid.lineup_was_known() {
        (0..2).all(|team| !g.mid.players_of(team).is_empty())
    } else {
        let sides: HashSet<bool> = lines.iter().filter_map(|(k, _)| k.as_int().map(|i| i as i64)).filter(|i| roster.contains(i))
            .map(|i| on(i, "HOME")).collect();
        sides.len() == 2
    };
    let m = Match { win, opponent, minutes, arcade: arcade_drop_in(&g.data.game_attribs), played };
    let coins = amount(&m);
    log_info!(LOGGER, "game {}: {reporter} earned {coins} coins ({}, {}, {minutes} min periods, {played:.0} s)", g.id(),
        if win { "win" } else { "loss" }, if opponent { "against players" } else { "no opponent" });
    Some((coins, opponent))
}

/// A participant's report of a game.
pub fn reported(srv: &Arc<Server>, game: u64, reporter: i64, lines: Option<&[(Value, Value)]>) {
    let (Some(lines), Some(_)) = (lines, srv.hut.get()) else { return };
    let coins = {
        let mut gm = srv.gm.lock().unwrap();
        let Some(g) = gm.games.get_mut(&game) else { return };
        earned(srv, g, reporter, lines)
    };
    let (Some((coins, opponent)), Some(p)) = (coins, srv.player_by_id(reporter)) else { return };
    let srv = srv.clone();
    tokio::spawn(async move {
        // Without an opponent it is an offline game's pay: the claim counts it against the day's offline limit.
        if let (true, Some(hut)) = (opponent && coins > 0, srv.hut.get()) {
            if let Err(e) = hut.earned_outside(reporter, coins).await {
                log_warn!(LOGGER, "game {game}: {coins} coins of {reporter} not kept: {e:?}");
            }
        }
        send_line(&p, COINS_TYPE, &format!("paid\t{}", coins));
    });
}
