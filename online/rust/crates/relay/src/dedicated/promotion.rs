//! Joining the match in progress (documentation/online/mid-match-join.md): a spectator's game
//! becomes the player in a free slot at a faceoff. Blaze asks with `Handle::request_join` (its
//! seat claim); the tick thread waits until the observer's game plays live ('J' on its stream)
//! and every player's copy knows who comes and holds the player they bring ("RSJR"), and promotes it in the first ticks of a
//! faceoff (from its checkpoint, which the players' games send as they load it). The next claim
//! comes once every copy has seated this one, so several joiners get in at one faceoff.
//! NHL_DEDICATED_TEST_PROMOTE=<s> (rigs): the first spectator is promoted to the first free slot
//! once its game has been in the match that long.

use super::Dedicated;
use crate::json::Obj;
use crate::log::Level;
use crate::observer::stream::Observer;
use crate::player::Player;
use std::sync::atomic::Ordering;
use std::sync::{Arc, OnceLock};
use std::time::{Duration, Instant};

/// Ticks after a faceoff's checkpoint a joiner may still come in. The shortest faceoff in the rigs'
/// logs lasts 117 ticks, and the copies make the hand-over about 20 after the promotion.
const FACEOFF_TICKS: i64 = 60;
/// A join a copy has not said it is ready for is logged as held up after this long.
const READY_LATE: Duration = Duration::from_secs(20);

/// A leaver's slot is given again this long after: every copy has made their leaving by then, and the
/// observers' feed takes the slot for another's (online/client/spectating/observer.h SlotRules).
const REUSE_AFTER_MS: i64 = 3000;

/// NHL_DEDICATED_TEST_SLOTS=<n> (rigs, with the games' NHL_TEST_SLOTS): a match has n slots.
fn test_slots() -> usize {
    static V: OnceLock<usize> = OnceLock::new();
    *V.get_or_init(|| std::env::var("NHL_DEDICATED_TEST_SLOTS").ok().and_then(|s| s.trim().parse().ok()).filter(|n| *n > 0).unwrap_or(usize::MAX))
}

#[derive(Default)]
pub struct Promotions {
    /// Blaze's claim, and since when: this spectator takes the first free slot.
    wanted: Option<(String, Instant)>,
    /// The faceoff checkpoints so far, and the tick the last one came in.
    faceoffs: u32,
    faceoff_tick: i64,
    late_logged: bool,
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
        if p.wanted.as_ref().is_some_and(|w| w.0 != name) {
            return false;
        }
        p.wanted = Some((name.to_string(), Instant::now()));
        p.late_logged = false;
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
        if p.wanted.as_ref().is_some_and(|w| w.0 == name) {
            p.wanted = None;
            if let Some(s) = &self.stream {
                s.clear_acks();
            }
        }
    }
}

impl Dedicated {
    /// The lowest slot nobody had in this match (the copies expect that one), else a leaver's: without
    /// those a lobby that began with 12 could never take anyone again.
    fn free_slot(&self) -> Option<u8> {
        let free = || (0..self.players.len().min(test_slots())).filter(|&i| self.players[i].is_none());
        let now = self.clock.ms();
        free().find(|&i| self.left_in_match[i].is_none())
            .or_else(|| free().find(|&i| self.left_in_match[i].is_some_and(|at| now - at >= REUSE_AFTER_MS))).map(|i| i as u8)
    }

    pub(super) fn check_promotion(&mut self) {
        let Some(stream) = self.stream.clone() else { return };
        if self.match_started_ms < 0 || self.head_to_head_over {
            return;
        }
        let now = self.clock.ms();
        let mut test = None;
        if test_promote_ms() > 0 && !self.test_promoted {
            test = stream.live().iter().find(|o| {
                let g = o.game.lock().unwrap();
                g.ready_sent && now - g.ready_sent_ms >= test_promote_ms()
            }).map(|o| o.name.clone());
        }
        let (name, slot, join) = {
            let mut p = self.h.promotions.lock().unwrap();
            if stream.snaps() != p.faceoffs {
                p.faceoffs = stream.snaps();
                p.faceoff_tick = self.ticks_run;
            }
            if p.faceoffs == 0 || self.ticks_run - p.faceoff_tick > FACEOFF_TICKS {
                return;
            }
            let Some(slot) = self.free_slot() else { return };
            if let Some(name) = test {
                self.test_promoted = true;
                (name, slot, None)
            } else {
                let Some((name, since)) = p.wanted.clone() else { return };
                let ready = stream.live().iter().any(|o| o.name == name && o.join_ready.load(Ordering::SeqCst) && !o.promoted.load(Ordering::SeqCst) && o.game.lock().unwrap().ready_sent);
                if !ready {
                    return;
                }
                // Never without every copy: one that does not hold the joiner's own player would
                // play on with the CPU's and part from the others. A copy that is gone is dropped
                // by its own rules, and then no longer counts.
                let Some(join) = stream.all_ready_for(&name) else {
                    if since.elapsed() > READY_LATE && !p.late_logged {
                        p.late_logged = true;
                        crate::log!(Level::Warn, "Not every copy is ready for {name} yet: the join waits");
                    }
                    return;
                };
                p.wanted = None;
                (name, slot, Some(join))
            }
        };
        let observer = stream.live().iter().find(|o| o.name == name).cloned();
        let done = observer.is_some_and(|o| self.promote(&o, slot));
        if !done {
            crate::log!(Level::Warn, "Observer {name} could not take slot {slot}: the join is given up");
        }
        if done {
            stream.seat(&name, slot, join.as_deref());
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
