//! gmconnected.py's `game_request`: what a head-to-head game's set-up reads.
//!
//! Each console reads both teams for itself as the game is made (online/client/gm-connected/gmc_fixes.cpp,
//! sub_82A35DF0), and the match is a lockstep simulation: a trade, a line change or a day of an advance between the
//! two reads was a desync. Those requests carry the Blaze game's id (X-RinkSide-Game), the same on both consoles. The
//! first answer to each is kept for GAME_READS_SECONDS, and the other console gets that one.
//!
//! Ways this can go wrong, and what is done:
//! - Both consoles ask at once: the look-up, the answer and its keeping are one transaction under the store's lock.
//! - The server restarts between the two reads: the answers are in the database, not in memory.
//! - A reply is lost and the console asks again: it gets the kept answer, as any later request does.
//! - An answer that depends on who asks (member/...) or a save: not in the list below, so never kept.
//! - An error: not kept, the next request is answered anew.
//! - No id, or a client from before it: the league as it is, as always.
//! - Someone who is not in the league sends an id (a spectator of the game does): the GMs' answer when there is one,
//!   else the league as it is and nothing kept, so no stranger can fix what two GMs will read.
//! - A member sends many ids: at most MAX_KEPT_EACH answers; past that the read is refused (the game does not
//!   start) rather than answered anew, which could differ.
//! - The roster-update guard (advance.rs `Moves`): a kept answer may be older than now, so it does not count as this
//!   member's reading of the roster, and moves made since his last real one are still kept from his next save.

use super::json::{self, eq_s, Out, J, R};
use super::routes::{A, Q};
use super::store::Inner;
use super::{rules, GmConnected};
use crate::{info, jobj, warn};
use regex::Regex;
use rusqlite::OptionalExtension;
use std::sync::LazyLock;

/// Both consoles make the game within a minute of each other; a Blaze game holds one match.
const GAME_READS_SECONDS: f64 = 600.0;
/// One game's set-up asks for well under a hundred.
const MAX_KEPT_EACH: i64 = 1000;

/// X-RinkSide-Game: a Blaze game id (u64) in decimal, None when there is none.
pub(super) fn game_id(header: &str) -> Option<u64> {
    header.parse().ok().filter(|id| *id != 0 && header.len() <= 20 && rules::all_digits(header))
}

static READS: LazyLock<Regex> = LazyLock::new(|| {
    Regex::new(r"^(player/[0-9]+/info|(pro)?team/[0-9]+/(players|roster|roster/org|roster/org/player|teambyaisettings/info))$").expect("pattern")
});

/// A read of a game's set-up whose answer is the same for every member.
fn kept(rest: &str, b: &J) -> bool {
    !rules::writes(rest, b)
        && (matches!(rest, "teamstrategy/list" | "states/list" | "settings/info" | "team/info" | "team/roster")
            || READS.is_match(rest))
}

fn is_member(db: &Inner, league: i64, me: i64) -> R<bool> {
    let row = db.one_text("SELECT doc FROM gmc_members WHERE league = ? AND persona = ?", [league, me])?;
    Ok(match row {
        Some(d) => !eq_s(Inner::parse(&d)?.g("role"), "pending"),
        None => false,
    })
}

impl GmConnected {
    /// A league request, answered as the other console of `game` was when it is one of the set-up's reads.
    #[allow(clippy::too_many_arguments)]
    pub(super) fn game_request(&self, db: &mut Inner, game: Option<u64>, league: i64, rest: &str, q: &Q, b: &mut J, me: i64,
                               session: &str) -> A {
        let Some(game) = game.filter(|_| kept(rest, b)) else {
            return self.league_request(db, league, rest, q, b, me, session);
        };
        let game = game.to_string();
        let mut query: Vec<_> = q.iter().collect();
        query.sort();
        let request = format!("{rest}\n{query:?}\n{}", json::dumps(b, json::STORED));
        let now = crate::py::now();
        db.exec("DELETE FROM gmc_game_reads WHERE at < ?", [now - GAME_READS_SECONDS])?;
        let found: Option<(i64, Vec<u8>)> = db.conn
            .prepare_cached("SELECT persona, answer FROM gmc_game_reads WHERE league = ? AND game = ? AND request = ?")?
            .query_row(rusqlite::params![league, game, request], |r| Ok((r.get(0)?, r.get(1)?)))
            .optional()?;
        if let Some((first, text)) = found {
            if rest == "team/roster" && first != me {
                info!("gmc: league {league} game {game}: {me} gets the rosters {first} got");
            }
            return Ok((200, Out::Text(text)));
        }
        if !is_member(db, league, me)? {
            return self.league_request(db, league, rest, q, b, me, session);
        }
        let held: i64 = db.conn.query_row("SELECT COUNT(*) FROM gmc_game_reads WHERE persona = ?", [me], |r| r.get(0))?;
        if held >= MAX_KEPT_EACH {
            warn!("gmc: league {league} game {game} {rest} from {me} refused: {held} answers kept for his games");
            return Ok((503, Out::J(jobj! {"error" => "busy"})));
        }
        let (status, out) = self.league_request(db, league, rest, q, b, me, session)?;
        if status != 200 {
            return Ok((status, out));
        }
        let mut text = Vec::new();
        out.write(&mut text, json::ANSWER);
        db.exec("INSERT INTO gmc_game_reads VALUES (?, ?, ?, ?, ?, ?)", rusqlite::params![league, game, request, me, now, text])?;
        if rest == "team/roster" {
            info!("gmc: league {league} game {game}: the rosters {me} got are kept for the other GM");
        }
        Ok((200, Out::Text(text)))
    }
}
