//! Joining the match in progress (documentation/online/mid-match-join.md): a spectator's game
//! becomes the player in a free slot at a faceoff. Blaze asks with `Handle::request_join` (its
//! seat claim); the tick thread waits until the observer's game plays live ('J' on its stream)
//! and promotes it at the first faceoff checkpoint after that, which the players' games send as
//! they load it, before the puck drops.
//! NHL_DEDICATED_TEST_PROMOTE=<s> (rigs): the first spectator is promoted to the first free slot
//! once its game has been in the match that long.

use super::Dedicated;
use crate::json::Obj;
use crate::log::Level;
use crate::observer::stream::Observer;
use crate::player::Player;
use std::sync::atomic::Ordering;
use std::sync::{Arc, OnceLock};

#[derive(Default)]
pub struct Promotions {
    /// Blaze's claim: this spectator takes the first free slot once its game is live.
    wanted: Option<String>,
    /// (name, slot, faceoff checkpoints seen when it was set; None until the next tick counts them).
    promotion: Option<(String, u8, Option<u32>)>,
}

fn test_promote_ms() -> i64 {
    static V: OnceLock<i64> = OnceLock::new();
    *V.get_or_init(|| std::env::var("NHL_DEDICATED_TEST_PROMOTE").ok().and_then(|s| s.trim().parse::<i64>().ok()).filter(|s| *s > 0).unwrap_or(0) * 1000)
}

impl super::Handle {
    /// False when another spectator's claim is pending or there is no observer stream.
    pub fn request_join(&self, name: &str) -> bool {
        if self.stream.is_none() {
            return false;
        }
        let mut p = self.promotions.lock().unwrap();
        if p.wanted.as_deref().is_some_and(|w| w != name) || p.promotion.as_ref().is_some_and(|x| x.0 != name) {
            return false;
        }
        p.wanted = Some(name.to_string());
        drop(p);
        crate::log!(Level::Info, "Observer {name} takes a position at the first faceoff once its game plays live");
        true
    }

    /// Seat requests from the spectators' streams and the players' lineups go to these.
    pub fn on_mid_match(&self, seat: crate::observer::stream::SeatFn, lineup: crate::observer::stream::LineupFn, loaded: crate::observer::stream::LineupFn) {
        if let Some(s) = &self.stream {
            let _ = s.on_seat.set(seat);
            let _ = s.on_lineup.set(lineup);
            let _ = s.on_loaded.set(loaded);
        }
    }

    pub fn cancel_join(&self, name: &str) {
        let mut p = self.promotions.lock().unwrap();
        if p.wanted.as_deref() == Some(name) {
            p.wanted = None;
        }
        if p.promotion.as_ref().is_some_and(|x| x.0 == name) {
            p.promotion = None;
        }
    }
}

impl Dedicated {
    fn free_slot(&self) -> Option<u8> {
        (0..self.players.len()).find(|&i| self.players[i].is_none() && !self.left_in_match[i]).map(|i| i as u8)
    }

    pub(super) fn check_promotion(&mut self) {
        let Some(stream) = self.stream.clone() else { return };
        if self.match_started_ms < 0 || self.head_to_head_over {
            return;
        }
        let now = self.clock.ms();
        if test_promote_ms() > 0 && !self.test_promoted {
            for o in stream.live().iter() {
                let g = o.game.lock().unwrap();
                if g.ready_sent && now - g.ready_sent_ms >= test_promote_ms() {
                    drop(g);
                    self.test_promoted = true;
                    if let Some(free) = self.free_slot() {
                        let mut p = self.h.promotions.lock().unwrap();
                        if p.promotion.is_none() {
                            p.promotion = Some((o.name.clone(), free, None));
                            crate::log!(Level::Info, "Test: {o} takes slot {free} at the next faceoff");
                        }
                    }
                    break;
                }
            }
        }
        let (name, slot) = {
            let mut p = self.h.promotions.lock().unwrap();
            if p.promotion.is_none() {
                if let Some(name) = p.wanted.clone() {
                    let live = stream.live();
                    let ready = live.iter().find(|o| o.name == name && o.join_ready.load(Ordering::SeqCst) && !o.promoted.load(Ordering::SeqCst) && o.game.lock().unwrap().ready_sent);
                    if let (Some(o), Some(free)) = (ready, self.free_slot()) {
                        p.promotion = Some((name, free, None));
                        p.wanted = None;
                        crate::log!(Level::Info, "Observer {o} takes slot {free} at the next faceoff");
                    }
                }
            }
            let Some((name, slot, seen)) = p.promotion.clone() else { return };
            // From the request on: the next checkpoint is a faceoff under way now.
            let Some(seen) = seen else {
                p.promotion = Some((name, slot, Some(stream.snaps())));
                return;
            };
            if stream.snaps() <= seen {
                return;
            }
            p.promotion = None;
            (name, slot)
        };
        let observer = stream.live().iter().find(|o| o.name == name).cloned();
        let done = observer.is_some_and(|o| self.promote(&o, slot));
        if !done {
            crate::log!(Level::Warn, "Observer {name} could not take slot {slot}: the join is given up");
        }
        if let Some(e) = &self.events {
            (e.joined)(&name, done.then_some(slot));
        }
    }

    /// The observer's game connection becomes the player's in `slot`: every game hears the new
    /// roster, and from the next round its inputs are in every round (the players' CombinedInputs
    /// and the observers' stream, the joiner's own included).
    fn promote(&mut self, o: &Arc<Observer>, slot: u8) -> bool {
        if self.players.get(slot as usize).is_none_or(|p| p.is_some()) {
            return false;
        }
        let now = self.clock.ms();
        let player = {
            let mut g = o.game.lock().unwrap();
            if !g.ready_sent || g.endpoint.is_none() || g.connection.is_none() {
                return false;
            }
            let conn = g.connection.take().unwrap();
            let endpoint = g.endpoint.unwrap();
            let mut p = Player::new(0, endpoint, conn, slot, now, self.catch_up_burst);
            p.ready = true;
            p.promoted = true;
            p.match_start_seq = p.conn.next_outgoing();
            p
        };
        o.promoted.store(true, Ordering::SeqCst);
        self.players[slot as usize] = Some(player);
        self.sync_dir();
        self.event("join", Some(slot), None, Some(Obj::new().str("promoted", &o.name).done()));
        self.log_line(Obj::new().str("k", "join").int("slot", slot).str("promoted", &o.name));
        self.broadcast_roster();
        crate::log!(Level::Info, "Observer {o} plays in slot {slot} from tick {}", self.ticks_run);
        true
    }
}
