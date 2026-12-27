//! The colour a player picked for their name (users.name_color), of the ones they unlocked: a rank's
//! once they have reached it, a leaderboard place's while they hold it, their role's. "auto" is the
//! colour nobody picked: the leaderboard place's, else the role's, else the rank's. A pick that is
//! locked now (a place lost, a role taken) shows as "auto" and comes back when it's unlocked again.

use crate::leaders::{Place, COLORS};
use crate::records::{name_tag, RANK_THRESHOLDS, UNRANKED};
use serde_json::{json, Value};

pub const AUTO: &str = "auto";
pub const ROLE: &str = "role";
/// By place, first to third (leaders::COLORS).
const PLACES: [(&str, &str, &str); 3] = [("gold", "Gold", "1st"), ("silver", "Silver", "2nd"), ("bronze", "Bronze", "3rd")];
/// Ids are stable: stored in users.name_color.
const RANKS: [(&str, &str); 5] = [
    ("rookie", "Rookie"), ("prospect", "Prospect"), ("starter", "Starter"), ("all_star", "All-Star"), ("hall_of_fame", "Hall of Fame"),
];

/// A role's colour and glow.
pub type Style = (i64, Option<i64>);

/// What decides an account's colours, but for the leaderboards.
pub struct Standing {
    pub picked: String,
    /// The best rank ever held (UNRANKED before the placement games are done).
    pub best_rank: &'static str,
    pub role: String,
    pub role_style: Option<Style>,
}

/// The place (1 to 3) a leaderboard colour is for.
pub fn place_of(id: &str) -> Option<usize> {
    PLACES.iter().position(|p| p.0 == id).map(|i| i + 1)
}

fn rank_index(rank: &str) -> usize {
    RANKS.iter().position(|r| r.1 == rank).unwrap_or(0) // unranked: Rookie's, as name_tag has it
}

pub fn rank_unlocked(id: &str, best_rank: &str) -> bool {
    RANKS.iter().position(|r| r.0 == id).is_some_and(|i| i <= rank_index(best_rank))
}

/// The rank a rank colour is for.
pub fn rank_of(id: &str) -> Option<&'static str> {
    RANKS.iter().find(|r| r.0 == id).map(|r| r.1)
}

/// Whether `id` can be picked now; None: no such colour.
pub fn unlocked(id: &str, st: &Standing, places: &[Place]) -> Option<bool> {
    if id == AUTO {
        return Some(true);
    }
    if id == ROLE {
        return Some(st.role_style.is_some());
    }
    if let Some(n) = place_of(id) {
        return Some(places.iter().any(|p| p.place == n));
    }
    rank_of(id).map(|_| rank_unlocked(id, st.best_rank))
}

/// Every colour with whether it's unlocked and how to unlock it. `auto_tag`: what "auto" is now.
pub fn listing(st: &Standing, places: &[Place], auto_tag: &Value) -> crate::error::Result<Value> {
    let row = |id: &str, name: &str, tag: &Value, how: String| {
        json!({"id": id, "name": name, "color": tag["color"], "glow": tag["glow"], "how": how,
               "unlocked": unlocked(id, st, places) == Some(true)})
    };
    let mut out = vec![row(AUTO, "Automatic", auto_tag, "Your best: leaderboard place, role, then rank".into())];
    if let Some(style) = st.role_style {
        let mut name = st.role.clone();
        if let Some(first) = name.get_mut(..1) {
            first.make_ascii_uppercase();
        }
        out.push(row(ROLE, &name, &name_tag(UNRANKED, Some(style))?, "Your role".into()));
    }
    for ((id, name, nth), (color, glow)) in PLACES.iter().zip(COLORS) {
        out.push(row(id, name, &json!({"color": color, "glow": glow}), format!("While you're {nth} on a leaderboard")));
    }
    for (id, name) in RANKS.iter().rev() {
        let how = match RANK_THRESHOLDS.iter().find(|(_, r)| r == name) {
            Some((need, _)) if *id != "rookie" => format!("Reach {name} in ranked ({need:.0} rating)"),
            _ => "Everyone has it".into(),
        };
        out.push(row(id, name, &name_tag(name, None)?, how));
    }
    let picked = if unlocked(&st.picked, st, places) == Some(true) { st.picked.as_str() } else { AUTO };
    Ok(json!({"equipped": picked, "colors": out}))
}
