//! LobbyAssembler (ObserverStream.cs): whole lobby messages for LOBBY frames, from "gamedata" on.
//! Everything before "gamedata" in a message's first fragment is its header (12 bytes, see
//! protocol/lobby_group.rs), which each later fragment repeats; the header's size says when the
//! message is complete. A fragment that neither starts nor continues a message goes out whole.

use crate::protocol::lobby_group::fragment;
use std::collections::HashMap;

#[derive(Default)]
pub struct Assembler {
    /// Per sender: header length, the message so far, bytes still to come.
    open: HashMap<u8, (usize, Vec<u8>, usize)>,
}

impl Assembler {
    pub fn new() -> Assembler {
        Assembler::default()
    }

    /// The whole messages this fragment completes; one that neither starts nor continues a
    /// message goes out as it came.
    pub fn add(&mut self, sender: u8, f: &[u8]) -> Vec<Vec<u8>> {
        let start = f.windows(8).position(|w| w == b"gamedata");
        let carried = fragment(f);
        let (body, left) = if let Some(start) = start {
            let left = carried.map_or(0, |(size, n)| size.saturating_sub(n));
            self.open.insert(sender, (start, f[start..].to_vec(), left));
            let o = self.open.get_mut(&sender).unwrap();
            (&mut o.1, o.2)
        } else if let Some((header, body, left)) = self.open.get_mut(&sender) {
            body.extend_from_slice(&f[(*header).min(f.len())..]);
            *left = left.saturating_sub(carried.map_or(*left, |(_, n)| n));
            (body, *left)
        } else {
            return vec![f.to_vec()];
        };
        // A LOBBY frame's length is 16 bits: a message that outgrows it is no real one.
        if body.len() > u16::MAX as usize {
            self.open.remove(&sender);
            return vec![];
        }
        if left > 0 {
            return vec![];
        }
        vec![self.open.remove(&sender).unwrap().1]
    }
}
