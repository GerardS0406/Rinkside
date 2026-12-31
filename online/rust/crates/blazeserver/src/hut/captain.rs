//! The captain's C and the assistants' A (C# HutCaptain): a captain card (sub type 79) or an assistant
//! card (80) gives a player card its letter for good (`hut_cards.captaincy`, sent as CTCY: 0 none, 1
//! captain, 2 assistant). A club has one captain and at most two assistants, as the game counts them; a
//! new captain takes the C from the old one.
//!
//! The game draws the letter but adds nothing for it (a category is ATTR + TRNG, sub_82FB2150), so the
//! boost is added to TRNG as the card is sent, like the coach's (coach.rs): never stored with the
//! training, which a game clears. A card with another club, or shown to one (a listing), has no letter.

use blaze_proto::types::{CardData, CardSubType};

use super::coach::TRAINING_SLOTS;
use super::{Hut, R};
use crate::args;
use crate::db::Q;

pub const CAPTAIN: u8 = 1;
pub const ASSISTANT: u8 = 2;
const MAX_ASSISTANTS: i32 = 2;

/// What the letter adds to each category (`fcc_trainingcards.amount` of the two cards).
pub fn boost(letter: u8) -> i32 {
    match letter { CAPTAIN => 2, ASSISTANT => 1, _ => 0 }
}

pub fn add_to(card: &mut CardData) {
    let boost = boost(card.captaincy);
    if boost == 0 || card.card_sub_type_id.0 > CardSubType::CARDHOUSE_CARD_TYPE_PLAYER_GK.0 {
        return;
    }
    let own = card.list_training_cards.take().unwrap_or_default();
    card.list_training_cards = Some((0..TRAINING_SLOTS).map(|i| own.get(i).copied().unwrap_or(0) + boost).collect());
}

impl Hut {
    /// The consumable used on a player card, both the user's and neither up for trade: the ids of the cards
    /// whose letter changed, the player's first, then the old captain's; none and nothing happens when he has
    /// that letter already, there are two assistants, or it is no player card.
    pub async fn give_letter(&self, user: i64, card_id: i64, consumable: i64, letter: u8) -> R<Vec<i64>> {
        let mut c = self.db.checkout().await?;
        let tx = c.transaction().await?;
        // One at a time for a club: two at once could make a third assistant.
        tx.query("SELECT 1 FROM hut_general_info WHERE user_id = $1 FOR UPDATE", &[&user]).await?;
        let r = tx.rows("WITH target AS (SELECT card_id FROM hut_cards WHERE card_id = $2::bigint AND user_id = $1::bigint \
                AND state_id <> 4 AND sub_type <= 5 AND captaincy <> $4::int AND ($4::int <> 2 OR \
                (SELECT count(*) FROM hut_cards a WHERE a.user_id = $1::bigint AND a.captaincy = 2) < $5::int) FOR UPDATE), \
            used AS (DELETE FROM hut_cards WHERE card_id = $3::bigint AND user_id = $1::bigint AND state_id <> 4 \
                AND EXISTS (SELECT 1 FROM target) RETURNING 1) \
            UPDATE hut_cards h SET captaincy = CASE WHEN h.card_id = $2::bigint THEN $4::int ELSE 0 END \
            WHERE h.user_id = $1::bigint AND (h.card_id = $2::bigint OR ($4::int = 1 AND h.captaincy = 1)) \
            AND EXISTS (SELECT 1 FROM used) RETURNING h.card_id",
            args![user, card_id, consumable, letter, MAX_ASSISTANTS]).await?;
        tx.commit().await?;
        let mut changed: Vec<i64> = r.iter().map(|r| r.get(0)).collect();
        changed.sort_by_key(|id| *id != card_id);
        Ok(changed)
    }

    /// removeCard: the user's card without that letter (one that no longer has it is left as it is).
    pub async fn take_letter(&self, user: i64, card_id: i64, letter: u8) -> R<()> {
        self.db.exec("UPDATE hut_cards SET captaincy = 0 WHERE card_id = $1::bigint AND user_id = $2::bigint AND captaincy = $3::int",
            args![card_id, user, letter]).await?;
        Ok(())
    }
}
