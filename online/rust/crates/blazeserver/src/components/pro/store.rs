//! The players' pros: `eashl_pros` (what all of a player's builds have alike) and `eashl_builds` (the presets, one active
//! per position). `rev` counts the player's changes; each part has the one it last changed at, so that two sides that both
//! changed something can tell (sync.rs).

use super::build::{lay, same, shared_bytes, Build, BOOSTS, RECORD};
use super::catalog::CATALOG;
use crate::args;
use crate::db::{arr, describe, now, Error, Q};

/// Presets of one position the player can make.
pub const MOST: usize = 12;
pub const NAME: usize = 24;

pub const SCHEMA: &str = "CREATE TABLE IF NOT EXISTS eashl_pros (
                    user_id BIGINT PRIMARY KEY,
                    rev BIGINT NOT NULL,
                    shared_rev BIGINT NOT NULL,
                    shared BYTEA NOT NULL
                );
            CREATE TABLE IF NOT EXISTS eashl_builds (
                    build_id BIGSERIAL PRIMARY KEY,
                    user_id BIGINT NOT NULL,
                    slot SMALLINT NOT NULL,
                    name TEXT NOT NULL,
                    active BOOLEAN NOT NULL,
                    rev BIGINT NOT NULL,
                    record BYTEA NOT NULL,
                    boosts INTEGER[] NOT NULL,
                    changed BIGINT NOT NULL
                );
            ALTER TABLE eashl_builds ADD COLUMN IF NOT EXISTS pack INTEGER NOT NULL DEFAULT -1;
            CREATE UNIQUE INDEX IF NOT EXISTS eashl_builds_active ON eashl_builds (user_id, slot) WHERE active;
            CREATE INDEX IF NOT EXISTS eashl_builds_user ON eashl_builds (user_id);";

pub struct Preset {
    pub id: i64,
    pub slot: usize,
    pub name: String,
    pub active: bool,
    pub rev: i64,
    pub build: Build,
}

pub struct Pro {
    pub rev: i64,
    pub shared_rev: i64,
    /// A record whose shared bytes count.
    pub shared: Vec<u8>,
    pub presets: Vec<Preset>,
}

pub type R<T> = Result<T, String>;

pub fn err(e: Error) -> String {
    describe(&e)
}

fn hex(b: &[u8]) -> String {
    b.iter().map(|b| format!("{b:02x}")).collect()
}

/// Nobody else changes this player's until the transaction ends.
pub async fn lock(tx: &impl Q, user: i64) -> R<()> {
    tx.exec("SELECT pg_advisory_xact_lock(hashtextextended('eashl_pro ' || $1, 0))::text", args![user]).await.map_err(err)
}

/// None: the game hasn't brought this player's pro yet.
pub async fn read(q: &impl Q, user: i64) -> R<Option<Pro>> {
    let rows = q.rows("SELECT rev, shared_rev, shared FROM eashl_pros WHERE user_id = $1::bigint", args![user]).await.map_err(err)?;
    let Some(p) = rows.first() else { return Ok(None) };
    let rows = q.rows("SELECT build_id, slot, name, active, rev, record, boosts, pack FROM eashl_builds WHERE user_id = $1::bigint ORDER BY slot, build_id",
        args![user]).await.map_err(err)?;
    let presets = rows.iter().map(|r| {
        let mut boosts = [-1; BOOSTS];
        boosts.iter_mut().zip(r.get::<_, Vec<i32>>(6)).for_each(|(b, v)| *b = v);
        Preset { id: r.get(0), slot: r.get::<_, i16>(1) as usize, name: r.get(2), active: r.get(3), rev: r.get(4), build: Build { rec: r.get(5), boosts, pack: r.get(7) } }
    }).filter(|p| p.build.rec.len() == RECORD).collect();
    Ok(Some(Pro { rev: p.get(0), shared_rev: p.get(1), shared: p.get(2), presets }))
}

impl Pro {
    pub fn active(&self, slot: usize) -> Option<&Preset> {
        self.presets.iter().find(|p| p.slot == slot && p.active)
    }

    /// The preset's build as the game is to have it: with what all of them share.
    pub fn whole(&self, p: &Preset) -> Build {
        let mut b = p.build.clone();
        lay(&mut b.rec, &self.shared, &shared_bytes());
        b
    }

    pub fn shares(&self, rec: &[u8]) -> bool {
        same(&self.shared, rec, &shared_bytes())
    }

    /// `name`, or `name` 2, 3, … when the position has one of that name. A copy of "Build 1" is "Build 2".
    pub fn free_name(&self, slot: usize, name: &str) -> String {
        let taken = |n: &str| self.presets.iter().any(|p| p.slot == slot && p.name.eq_ignore_ascii_case(n));
        let bare = name.rsplit_once(' ').filter(|(b, n)| !b.is_empty() && n.len() < 4 && n.bytes().all(|c| c.is_ascii_digit())).map_or(name, |(b, _)| b);
        std::iter::once(name.to_string()).chain((2..).map(|i| format!("{} {i}", bare.chars().take(NAME - 3).collect::<String>().trim_end())))
            .find(|n| !taken(n)).expect("endless")
    }
}

pub async fn begin(tx: &impl Q, user: i64, shared: &[u8]) -> R<()> {
    tx.exec("INSERT INTO eashl_pros (user_id, rev, shared_rev, shared) VALUES ($1::bigint, 1, 1, decode($2, 'hex'))", args![user, hex(shared)]).await.map_err(err)
}

/// The number of the change being made. Call once in a transaction.
pub async fn next_rev(tx: &impl Q, user: i64) -> R<i64> {
    let r = tx.rows("UPDATE eashl_pros SET rev = rev + 1 WHERE user_id = $1::bigint RETURNING rev", args![user]).await.map_err(err)?;
    r.first().map(|r| r.get(0)).ok_or("no pro".into())
}

pub async fn save_shared(tx: &impl Q, user: i64, rec: &[u8], rev: i64) -> R<()> {
    tx.exec("UPDATE eashl_pros SET shared = decode($2, 'hex'), shared_rev = $3::bigint WHERE user_id = $1::bigint", args![user, hex(rec), rev]).await.map_err(err)
}

pub async fn save_build(tx: &impl Q, id: i64, b: &Build, rev: i64) -> R<()> {
    tx.exec("UPDATE eashl_builds SET record = decode($2, 'hex'), boosts = $3::int[], rev = $4::bigint, changed = $5::bigint, pack = $6::int WHERE build_id = $1::bigint",
        args![id, hex(&b.rec), arr(b.boosts), rev, now(), b.pack]).await.map_err(err)
}

pub async fn add(tx: &impl Q, user: i64, slot: usize, name: &str, active: bool, b: &Build, rev: i64) -> R<i64> {
    let r = tx.rows("INSERT INTO eashl_builds (user_id, slot, name, active, rev, record, boosts, changed, pack) \
        VALUES ($1::bigint, $2::smallint, $3, $4::boolean, $5::bigint, decode($6, 'hex'), $7::int[], $8::bigint, $9::int) RETURNING build_id",
        args![user, slot, name, active, rev, hex(&b.rec), arr(b.boosts), now(), b.pack]).await.map_err(err)?;
    Ok(r[0].get(0))
}

/// `id` is the one the game has from now on.
pub async fn activate(tx: &impl Q, user: i64, slot: usize, id: i64, rev: i64) -> R<()> {
    tx.exec("UPDATE eashl_builds SET active = FALSE WHERE user_id = $1::bigint AND slot = $2::smallint AND active", args![user, slot]).await.map_err(err)?;
    tx.exec("UPDATE eashl_builds SET active = TRUE, rev = $2::bigint WHERE build_id = $1::bigint", args![id, rev]).await.map_err(err)
}

pub async fn rename(tx: &impl Q, id: i64, name: &str) -> R<()> {
    tx.exec("UPDATE eashl_builds SET name = $2 WHERE build_id = $1::bigint", args![id, name]).await.map_err(err)
}

pub async fn delete(tx: &impl Q, id: i64) -> R<()> {
    tx.exec("DELETE FROM eashl_builds WHERE build_id = $1::bigint", args![id]).await.map_err(err)
}

pub fn slots() -> impl Iterator<Item = usize> {
    CATALOG.positions.iter().map(|p| p.slot)
}
