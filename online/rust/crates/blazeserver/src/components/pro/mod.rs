//! My Pro on the website, in the launcher and in the F1 menu: the EASHL builds of a player, kept here and in step with
//! the game (documentation/servers/eashl-pro.md).
//!
//! The game keeps one 604-byte record per position in the player's profile, with the attribute boosts beside it. The same
//! bytes are the truth here: `catalog` says which byte is what, `build` reads and changes them by the game's rules, `store`
//! keeps the presets, `web` answers the pages and `sync` the game.

pub mod build;
pub mod catalog;
pub mod store;
pub mod sync;
pub mod web;
