//! Training and the head coach (C# HutHelper.Train, HutCoach, HutManager's training queries). A
//! player card's training (TRNG, `list_training_cards`) is its five category boosts (skater:
//! skating, shooting, hands, checking, defence; goalie: high, low, quickness, positioning, rebound
//! control), which the game adds to the card's categories. Training lasts one game: playGame's end
//! clears it from the cards that played.
//!
//! A club's head coach (its active squad's manager card) boosts every one of its players:
//! `fcc_headcoachcards.attribute` is a mask of ten categories, the skater's then the goalie's, and
//! `amount` packs ten 3-bit values: a category in the mask gets its value less 2 (-2 to +5), any
//! other none, as the game reads its coach cards (sub_82F72A38).
//! They are added to each player card as it is read (Hut::card), never stored with it: an update
//! of a card leaves `list_training_cards` alone (store.rs save_card).
//!
//! A coach card itself is sent with what the game draws it from (sub_82F991C8): its picture's number
//! as TMID (heads_staff_<n>), its name as STRD, the mask and the amount as STAT 0 and 1, and RARE.
//! They are the card set's, filled in as a card is read (`Hut::fill_coach`), so cards made without
//! them need no change.

use blaze_proto::types::{CardData, CardSubType};

use super::{Hut, R};
use crate::args;
use crate::db::arr;

pub const VALUES: usize = 10;
pub const TRAINING_SLOTS: usize = 5;
pub const MAX_TRAINING: i32 = 40;

pub fn decode(mask: i32, amount: i32) -> [i32; VALUES] {
    std::array::from_fn(|i| if mask >> i & 1 == 1 { ((amount >> (3 * i)) & 7) - 2 } else { 0 })
}

/// A row of fcc_headcoachcards.
pub struct Coach {
    pub mask: i32,
    pub amount: i32,
    pub picture: u32,
    pub first_name: String,
    pub last_name: String,
    pub rare: u8,
}

/// A training card's amount on its slot (-1: every slot), each slot at most MAX_TRAINING.
pub fn train(training: &[i32], slot: i32, amount: i32) -> Vec<i32> {
    (0..TRAINING_SLOTS).map(|i| {
        let b = training.get(i).copied().unwrap_or(0);
        if slot < 0 || slot == i as i32 { MAX_TRAINING.min(b + amount) } else { b }
    }).collect()
}

/// A player card as sent: its own training plus its club's coach (none: unchanged).
pub fn add_to(card: &mut CardData, coach: &[i32; VALUES]) {
    if card.card_sub_type_id.0 > CardSubType::CARDHOUSE_CARD_TYPE_PLAYER_GK.0 || coach.iter().all(|v| *v == 0) {
        return;
    }
    let offset = if card.card_sub_type_id == CardSubType::CARDHOUSE_CARD_TYPE_PLAYER_GK { TRAINING_SLOTS } else { 0 };
    let own = card.list_training_cards.take().unwrap_or_default();
    card.list_training_cards = Some((0..TRAINING_SLOTS).map(|i| own.get(i).copied().unwrap_or(0) + coach[offset + i]).collect());
}

impl Hut {
    /// A head coach's card as the game draws it; any other card is left alone.
    pub fn fill_coach(&self, card: &mut CardData) {
        if card.card_sub_type_id != CardSubType::CARDHOUSE_CARD_TYPE_STAFF_HEADCOACH {
            return;
        }
        let Some(c) = self.coach_cards.get(&card.card_db_id) else { return };
        card.team_id = c.picture;
        card.list_strings = Some(vec![c.first_name.clone(), c.last_name.clone()]);
        card.list_stats = Some(vec![c.mask, c.amount, 0, 0, 0, 0]);
        card.rare_flag = c.rare;
        card.grade = super::grade(card.rating, c.rare);
    }

    /// Reads the club's coach again: after a sign-in load or a squad change, and as its squad is loaded
    /// (another player's club may not have signed in since this server started). `squad`: the one of its
    /// squads about to be made active, 0 for the active one.
    pub async fn refresh_coach(&self, user: i64, squad: i32) -> R<()> {
        let rows = self.db.rows("SELECT c.attribute::int, c.amount::int FROM hut_squad_info s \
            LEFT JOIN hut_cards h ON h.card_id = s.manager AND h.user_id = s.user_id \
            LEFT JOIN fcc_headcoachcards c ON c.carddbid = h.db_id \
            WHERE s.user_id = $1::bigint AND (s.active OR s.squad_id = $2::int) \
            ORDER BY s.squad_id = $2::int DESC, s.active DESC LIMIT 1", args![user, squad]).await?;
        let v = |i: usize| rows.first().and_then(|r| r.get::<_, Option<i32>>(i)).unwrap_or(0);
        self.coaches.lock().unwrap().insert(user, decode(v(0), v(1)));
        Ok(())
    }

    /// A card's own training, as stored (without its coach's).
    pub async fn training(&self, card_id: i64, user: i64) -> R<Vec<i32>> {
        let rows = self.db.rows("SELECT list_training_cards FROM hut_cards WHERE card_id = $1::bigint AND user_id = $2::bigint",
            args![card_id, user]).await?;
        Ok(rows.first().and_then(|r| r.get::<_, Option<Vec<i32>>>(0)).unwrap_or_default())
    }

    /// Its training with one more training card on it. Only the owner's card, and not one up for trade.
    pub async fn set_training(&self, card_id: i64, user: i64, training: &[i32]) -> R<()> {
        self.db.exec("UPDATE hut_cards SET list_training_cards = $3::int[], \
            training_used = CASE WHEN cardinality(list_training_cards) = 0 THEN 1 ELSE GREATEST(training_used, 1) + 1 END \
            WHERE card_id = $1::bigint AND user_id = $2::bigint \
            AND state_id <> 4", args![card_id, user, arr(training)]).await?;
        Ok(())
    }

    /// The club's cards that played a game lose their training.
    pub async fn clear_training(&self, user: i64, cards: &[i64]) -> R<()> {
        if cards.is_empty() {
            return Ok(());
        }
        self.db.exec("UPDATE hut_cards SET list_training_cards = '{}' WHERE user_id = $1::bigint AND card_id = ANY($2::bigint[]) \
            AND cardinality(list_training_cards) > 0", args![user, arr(cards)]).await?;
        Ok(())
    }
}

