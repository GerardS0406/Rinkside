//! LobbyFragmentGrouper.cs: keeps multi-fragment lobby messages whole. The game reassembles them
//! in arrival order with no sender field, so while one sender's message is open other senders'
//! fragments wait, each sender's in order. Interleaved, they cost a copy whole messages: prod
//! 2026-12-19, two humans' CreatedPlayer records (653 bytes, 4 fragments) went out mixed and most
//! copies built a CPU player in place of one of them, so the match split at the puck drop.
//!
//! Each fragment is a 12-byte header ("osdk", the stream's kind, the whole message's size as a
//! big-endian u32) and up to 200 bytes of the message (2026-12-19 rig tick log: 150 fragments, 125
//! messages, every one closed exactly by its size). A sender's message is open until its fragments
//! carried that many bytes; a fragment with no such header is a message of its own. A sender that
//! stalls mid-message holds the others for HOLD_LIMIT_MS at most.

pub const HOLD_LIMIT_MS: i64 = 500;
pub const HEADER: usize = 12;

/// (the whole message's size, bytes of it this fragment carries); None without a header.
pub fn fragment(f: &[u8]) -> Option<(usize, usize)> {
    (f.len() >= HEADER && f.starts_with(b"osdk"))
        .then(|| (u32::from_be_bytes([f[8], f[9], f[10], f[11]]) as usize, f.len() - HEADER))
}

pub struct Grouper {
    held: Vec<(u8, Vec<u8>, i64)>,
    /// The sender whose message is open, and how many of its bytes are still to come.
    open: Option<(u8, usize)>,
    open_since: i64,
}

impl Default for Grouper {
    fn default() -> Self {
        Self::new()
    }
}

impl Grouper {
    pub fn new() -> Grouper {
        Grouper { held: vec![], open: None, open_since: 0 }
    }

    pub fn held_count(&self) -> usize {
        self.held.len()
    }

    /// What to forward now, in order: nothing (held) or this fragment and any it released.
    pub fn add(&mut self, sender: u8, item: Vec<u8>, now: i64) -> Vec<(u8, Vec<u8>)> {
        let mut ready = vec![];
        if self.open.is_some_and(|(o, _)| o != sender) {
            self.held.push((sender, item, now));
            return ready;
        }
        self.pass(sender, item, now, &mut ready);
        self.drain(now, &mut ready);
        ready
    }

    /// Every tick: an open message that stalled stops holding the rest (timed from the oldest
    /// held fragment too, so a sender whose fragments keep coming cannot hold the rest for good).
    pub fn expire(&mut self, now: i64) -> Vec<(u8, Vec<u8>)> {
        let mut ready = vec![];
        let Some(_) = self.open else { return ready };
        if now - self.open_since < HOLD_LIMIT_MS && self.held.first().is_none_or(|h| now - h.2 < HOLD_LIMIT_MS) {
            return ready;
        }
        self.open = None;
        self.drain(now, &mut ready);
        ready
    }

    fn pass(&mut self, sender: u8, item: Vec<u8>, now: i64, ready: &mut Vec<(u8, Vec<u8>)>) {
        let left = match (self.open, fragment(&item)) {
            (Some((o, left)), Some((_, n))) if o == sender => left.saturating_sub(n),
            (_, Some((size, n))) => size.saturating_sub(n),
            _ => 0,
        };
        self.open = (left > 0).then_some((sender, left));
        self.open_since = now;
        ready.push((sender, item));
    }

    fn drain(&mut self, now: i64, ready: &mut Vec<(u8, Vec<u8>)>) {
        loop {
            let i = match self.open {
                Some((o, _)) => self.held.iter().position(|h| h.0 == o),
                None => (!self.held.is_empty()).then_some(0),
            };
            let Some(i) = i else { return };
            let (sender, item, _) = self.held.remove(i);
            self.pass(sender, item, now, ready);
        }
    }
}
