//! What leaving an online HUT game before its puck drop costs (components/dodge.rs): more coins for each dodge of a
//! UTC day, never below an empty balance. An online game pays about 2,840 coins (the median, production, December
//! 2026). The day's count is the club's hut_tournaments row of tournament_type DODGE_ROW, "<day>:<dodges>", locked
//! and written in the transaction that takes the coins, as offline.rs does.

use super::offline::{amount_on, today, READ};
use super::store::Version;
use super::{Hut, R};
use crate::args;
use crate::db::Q;

const DODGE_ROW: i32 = 13;
/// A day's 1st, 2nd, ... dodge, the last for any more.
const FINES: [i32; 4] = [1_000, 2_000, 4_000, 8_000];

fn fine(dodges: i64) -> i32 {
    FINES[(dodges as usize).min(FINES.len() - 1)]
}

impl Hut {
    /// What the club's next dodge costs today.
    pub async fn next_dodge_fine(&self, user: i64) -> R<i32> {
        let row = self.db.rows(READ, args![user, DODGE_ROW]).await?.first().and_then(|r| r.get::<_, Option<String>>(0));
        Ok(fine(amount_on(row.as_deref(), today())))
    }

    /// Takes a dodge's coins, at most what the club has: (the coins taken, what the next one costs).
    pub async fn fine_dodge(&self, user: i64) -> R<(i32, i32)> {
        let today = today();
        let mut c = self.db.checkout().await?;
        let tx = c.transaction().await?;
        tx.exec("INSERT INTO hut_tournaments (user_id, tournament_type, tournament_data) \
            VALUES ($1::bigint, $2::int, convert_to('0:0', 'UTF8')) ON CONFLICT (user_id, tournament_type) DO NOTHING", args![user, DODGE_ROW]).await?;
        let row = tx.rows(&format!("{READ} FOR UPDATE"), args![user, DODGE_ROW]).await?.first().and_then(|r| r.get::<_, Option<String>>(0));
        let dodges = amount_on(row.as_deref(), today);
        let paid = if self.eco.sandbox() { 0 } else {
            tx.rows("WITH had AS (SELECT GREATEST(pucks, $2::int) AS pucks FROM hut_general_info WHERE user_id = $1::bigint FOR UPDATE) \
                UPDATE hut_general_info g SET pucks = GREATEST(had.pucks - $3::int, $2::int) FROM had WHERE g.user_id = $1::bigint \
                RETURNING had.pucks - g.pucks", args![user, self.eco.minimum, fine(dodges)]).await?.first().map_or(0, |r| r.get::<_, i32>(0))
        };
        self.increment_version_on(&tx, user, Version::General).await?;
        tx.exec("UPDATE hut_tournaments SET tournament_data = convert_to($3, 'UTF8') WHERE user_id = $1::bigint AND tournament_type = $2::int",
            args![user, DODGE_ROW, format!("{today}:{}", dodges + 1)]).await?;
        tx.commit().await?;
        Ok((paid, fine(dodges + 1)))
    }
}
