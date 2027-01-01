//! Coins earned outside HUT. The game keeps them in the player's own save, MAX_BALANCE at most, until Redeem Coins
//! hands that balance in (setSpecialReward 410, PLAY_OUTSIDE_HUT, PARM).
//!
//! What a match pays (`amount`) is about half of an online HUT game (about 2,840, the median) for an online match, and
//! about half of an offline HUT game (about 1,250) for one without a human opponent. It follows the period length and
//! the time played, so a short match is never the better way to earn.
//!
//! The balance is the game's word. What the server saw itself (an online match, components/mode_coins.rs) is kept in
//! the club's hut_tournaments row of tournament_type EARNED_ROW and is paid whole; the rest of a claim counts as
//! offline coins and shares their daily limit (offline.rs), so a forged balance earns no more than offline games do.

use super::offline::{amount_on, today, OFFLINE_ROW, READ};
use super::{Hut, R};
use crate::args;
use crate::db::Q;
use crate::log::log_info;

/// The most the game lets the balance grow to (online/client/hut/mode_coins.cpp kMaxBalance).
pub const MAX_BALANCE: i32 = 10_000;
const EARNED_ROW: i32 = 14;

/// A whole match of 5 minute periods: (win, loss). The game works out the same (mode_coins.cpp).
const ONLINE: (f64, f64) = (1_500.0, 1_350.0);
const NO_OPPONENT: (f64, f64) = (600.0, 500.0);
/// A match takes about half as long again as its clock (state/walkover.rs).
const REAL_TIME: f64 = 1.5;
/// A match cut short never pays as much as a whole one.
const MOST: f64 = 0.9;
const STEP: f64 = 50.0;

pub struct Match {
    pub win: bool,
    /// A human played for the other team.
    pub opponent: bool,
    pub minutes: f64,
    pub arcade: bool,
    /// Seconds of real time the player was in it.
    pub played: f64,
}

/// The coins a match pays.
pub fn amount(m: &Match) -> i32 {
    let (win, loss) = if m.opponent { ONLINE } else { NO_OPPONENT };
    // Arcade Threes has no stoppages to speak of: its 3 minutes take less time than 3 on 3's.
    let length = if m.arcade { 0.5 } else { m.minutes.clamp(0.0, 5.0) / 5.0 };
    let clock = 3.0 * m.minutes * 60.0;
    let part = if clock <= 0.0 { 0.0 } else if m.played >= clock { 1.0 } else { (m.played / (clock * REAL_TIME)).clamp(0.0, MOST) };
    ((if m.win { win } else { loss } * length * part / STEP + 1e-6).floor() * STEP) as i32
}

impl Hut {
    /// Coins of a match the server saw, for the next claims.
    pub async fn earned_outside(&self, user: i64, coins: i32) -> R<()> {
        self.db.exec("INSERT INTO hut_tournaments (user_id, tournament_type, tournament_data) \
            VALUES ($1::bigint, $2::int, convert_to(LEAST($3::int, $4::int)::text, 'UTF8')) ON CONFLICT (user_id, tournament_type) DO UPDATE \
            SET tournament_data = convert_to(LEAST(convert_from(hut_tournaments.tournament_data, 'UTF8')::int + $3::int, $4::int)::text, 'UTF8')",
            args![user, EARNED_ROW, coins, MAX_BALANCE]).await?;
        Ok(())
    }

    /// Pays a balance earned outside HUT: the coins paid (0 without a club).
    pub async fn outside_coins(&self, user: i64, asked: i32) -> R<i32> {
        let asked = asked.min(MAX_BALANCE);
        if asked <= 0 {
            return Ok(0);
        }
        let today = today();
        let mut c = self.db.checkout().await?;
        let tx = c.transaction().await?;
        tx.exec("INSERT INTO hut_tournaments (user_id, tournament_type, tournament_data) \
            VALUES ($1::bigint, $2::int, convert_to('0:0', 'UTF8')), ($1::bigint, $3::int, convert_to('0', 'UTF8')) \
            ON CONFLICT (user_id, tournament_type) DO NOTHING", args![user, OFFLINE_ROW, EARNED_ROW]).await?;
        let mut rows = [None, None];
        for (row, kind) in rows.iter_mut().zip([OFFLINE_ROW, EARNED_ROW]) {
            *row = tx.rows(&format!("{READ} FOR UPDATE"), args![user, kind]).await?.first().and_then(|r| r.get::<_, Option<String>>(0));
        }
        let offline = amount_on(rows[0].as_deref(), today);
        let earned: i32 = rows[1].as_deref().and_then(|s| s.parse().ok()).unwrap_or(0);
        let seen = asked.min(earned);
        let limit = self.files.offline_coins_per_day as i64;
        let unseen = (asked - seen) as i64;
        let unseen = if limit <= 0 { unseen } else { unseen.min(limit - offline).max(0) } as i32;
        if !self.deposit_on(&tx, user, seen + unseen).await? {
            return Ok(0); // rolled back
        }
        for (kind, data) in [(EARNED_ROW, (earned - seen).to_string()), (OFFLINE_ROW, format!("{today}:{}", offline + unseen as i64))] {
            tx.exec("UPDATE hut_tournaments SET tournament_data = convert_to($3, 'UTF8') WHERE user_id = $1::bigint AND tournament_type = $2::int",
                args![user, kind, data]).await?;
        }
        tx.commit().await?;
        log_info!("CardHouseComponent", "HUT: {user} earned {asked} outside HUT: {} coins paid ({seen} from online matches)", seen + unseen);
        Ok(seen + unseen)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn pays(opponent: bool, minutes: f64, arcade: bool, played: f64) -> (i32, i32) {
        let of = |win| amount(&Match { win, opponent, minutes, arcade, played });
        (of(true), of(false))
    }

    #[test]
    fn a_whole_match_pays_by_its_period_length() {
        assert_eq!(pays(true, 5.0, false, 1260.0), (1500, 1350));
        assert_eq!(pays(true, 3.0, false, 850.0), (900, 800));
        assert_eq!(pays(true, 3.0, true, 650.0), (750, 650));
        assert_eq!(pays(true, 20.0, false, 5400.0), (1500, 1350));
        assert_eq!(pays(false, 5.0, false, 1260.0), (600, 500));
        assert_eq!(pays(false, 3.0, true, 650.0), (300, 250));
    }

    #[test]
    fn a_match_cut_short_pays_for_the_time_played() {
        assert_eq!(pays(true, 5.0, false, 0.0), (0, 0));
        assert_eq!(pays(true, 5.0, false, 675.0), (750, 650));
        assert!(pays(true, 5.0, false, 899.0).0 < 1500);
        assert_eq!(pays(true, 0.0, false, 900.0), (0, 0));
    }
}
