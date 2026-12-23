//! What a player's part in an EASHL match someone joined in progress counts as (MidMatch::outcomes),
//! kept per game and player in eashl_outcomes; eashl_stats reads it beside the reports. Players
//! there from start to end get no row. A pro who left has no result already (the reports' quit or
//! disc); a pro who came in during the match keeps a win, never a loss (SUBSTITUTE).

use std::collections::HashMap;
use std::sync::Arc;

use super::midmatch::Outcome;
use super::Server;
use crate::log::{log_info, log_warn};

pub const LEFT: i32 = 1;
pub const SUBSTITUTE: i32 = 2;

/// The SQL condition on a reports_otp row: the pro came in during the match.
pub fn substitute_row() -> String {
    format!("EXISTS (SELECT 1 FROM eashl_outcomes o WHERE o.game_id = reports_otp.game_id AND o.user_id = reports_otp.user_id AND o.outcome = {SUBSTITUTE})")
}

/// The rows a settlement writes, by player: none for Normal.
pub fn rows(outcomes: &HashMap<i64, (Outcome, i32)>) -> Vec<(i64, i32)> {
    let mut v: Vec<(i64, i32)> = outcomes.iter().filter_map(|(p, (o, _))| match o {
        Outcome::Normal => None,
        Outcome::Left => Some((*p, LEFT)),
        Outcome::Substitute => Some((*p, SUBSTITUTE)),
    }).collect();
    v.sort();
    v
}

pub fn save(srv: &Arc<Server>, game: u64, outcomes: HashMap<i64, (Outcome, i32)>) {
    let rows = rows(&outcomes);
    if rows.is_empty() {
        return;
    }
    log_info!("MidMatch", "game {game}: {}", rows.iter().map(|(p, o)| format!("{p} {}", if *o == LEFT { "left" } else { "came in" })).collect::<Vec<_>>().join(", "));
    let Some(db) = srv.db.clone() else { return };
    srv.link.spawn(async move {
        for (player, outcome) in rows {
            let r = db.exec("INSERT INTO eashl_outcomes (game_id, user_id, outcome) VALUES ($1::numeric, $2::numeric, $3::smallint) ON CONFLICT DO NOTHING",
                &[&game.to_string(), &player.to_string(), &outcome.to_string()]).await;
            if let Err(e) = r {
                log_warn!("MidMatch", "game {game}: outcome of {player} not stored: {}", crate::db::describe(&e));
            }
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_changed_parts_get_rows() {
        let o = HashMap::from([(1, (Outcome::Normal, 4)), (3, (Outcome::Substitute, 3)), (2, (Outcome::Left, 0))]);
        assert_eq!(rows(&o), vec![(2, LEFT), (3, SUBSTITUTE)]);
    }
}
