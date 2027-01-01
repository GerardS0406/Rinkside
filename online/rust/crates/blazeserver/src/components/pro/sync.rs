//! The game's side (`POST /<id>/eashl/sync`, from online/client/eashl/pro_sync.cpp): in the menus the game asks whether its
//! builds are the newest, and brings them when the player changed something there.
//!
//! `seen` is the `rev` the game last had from here (0: this PC never had one) and `builds`, when something changed in the
//! game since, all its positions. Of a part (a position's build, or what all share) that changed:
//! - only in the game: the game's is kept;
//! - only here: the game gets it;
//! - on both sides: the one from here is played, and the game's stays as another build of the position, so nothing is lost.
//!
//! A game before 0.43.0 says nothing of a build's boost pack (`pack`), nor does a newer one the first time after the update: the one from
//! here stays, and is sent along.
//!
//! `start`: the game's first call since it was started. Builds that are all a new profile's then mean its save was lost, not that the
//! player took everything off: the ones from here are played.

use std::collections::BTreeMap;

use serde_json::{json, Value as Json};

use super::build::{equip, own_bytes, same, shared_bytes, untouched, Build, BOOSTS, NO_PACK, RECORD};
use super::store::{self, slots, MOST, R};
use crate::log::log_info;
use crate::state::Server;

const FIRST: &str = "Build 1";
const FROM_GAME: &str = "From the game";
/// Builds kept for the player may go over the limit of the ones they make themselves.
const MOST_KEPT: usize = MOST + 4;

fn unhex(s: &str) -> Option<Vec<u8>> {
    let b = s.as_bytes();
    (b.len() == 2 * RECORD).then_some(())?;
    b.chunks(2).map(|c| u8::from_str_radix(std::str::from_utf8(c).ok()?, 16).ok()).collect()
}

/// `{"0": {"rec": hex, "boosts": [27], "pack": id}, …}`, every position; None when it isn't.
fn builds(j: &Json) -> Option<BTreeMap<usize, Build>> {
    slots().map(|s| {
        let b = &j[s.to_string()];
        let items: Vec<i32> = b["boosts"].as_array()?.iter().map(|v| v.as_i64().map_or(-1, |v| v as i32)).collect();
        let boosts: [i32; BOOSTS] = items.try_into().ok()?;
        Some((s, Build { rec: unhex(b["rec"].as_str()?)?, boosts, pack: equip(s, &b["pack"]).unwrap_or(NO_PACK) }))
    }).collect()
}

fn alike(a: &Build, b: &Build, slot: usize) -> bool {
    a.boosts == b.boosts && a.pack == b.pack && same(&a.rec, &b.rec, &own_bytes(slot))
}

/// The runs of a build's bytes the game is to write, `[[at, hex], …]`: never the ones nobody here knows.
fn pieces(rec: &[u8], slot: usize) -> Vec<Json> {
    let mut at: Vec<usize> = own_bytes(slot).into_iter().chain(shared_bytes()).chain([130]).collect();
    at.sort_unstable();
    at.dedup();
    at.chunk_by(|a, b| a + 1 == *b).map(|run| json!([run[0], run.iter().map(|&i| format!("{:02x}", rec[i])).collect::<String>()])).collect()
}

/// The answer is `{"rev", "set": {"0": {"rec": pieces, "boosts": […], "pack": id}, …}}`: `set` only when the game is to change something. `{"send": true}`: there is
/// no pro here yet, the game is to bring its builds.
/// Err: they aren't builds.
pub async fn sync(srv: &Server, user: i64, who: &str, j: &Json) -> R<Json> {
    let Some(db) = &srv.db else { return Err("no database".into()) };
    let seen = j["seen"].as_i64().unwrap_or(0);
    let Some(theirs) = j.get("builds").map(builds) else {
        // Nothing changed in the game: most calls.
        let Some(pro) = store::read(&**db, user).await? else { return Ok(json!({"send": true})) };
        return Ok(answer(&pro, pro.rev != seen, None, true));
    };
    let Some(mut theirs) = theirs else { return Err(format!("{who}: not builds")) };
    let tells = slots().all(|s| j["builds"][s.to_string()].get("pack").is_some());
    let mut c = db.checkout().await.map_err(store::err)?;
    let tx = c.transaction().await.map_err(store::err)?;
    store::lock(&tx, user).await?;
    let any = &theirs[&0].rec.clone();
    let Some(pro) = store::read(&tx, user).await? else {
        store::begin(&tx, user, any).await?;
        for (slot, b) in &theirs {
            store::add(&tx, user, *slot, FIRST, true, b, 1).await?;
        }
        tx.commit().await.map_err(store::err)?;
        log_info!("EASHL", "{who}: the game brought their pro");
        return Ok(json!({"rev": 1}));
    };
    let lost = j["start"] == true && theirs.iter().all(|(slot, b)| untouched(b, *slot)) && pro.presets.iter().any(|p| p.active && !untouched(&p.build, p.slot));
    let blank: Vec<usize> = theirs.iter().filter(|(slot, b)| untouched(b, **slot)).map(|(slot, _)| *slot).collect();
    if !tells {
        theirs.iter_mut().for_each(|(slot, b)| b.pack = pro.active(*slot).map_or(NO_PACK, |p| p.build.pack));
    }
    let known = seen > 0 && seen <= pro.rev && !lost;
    let shared = !pro.shares(any) && known && pro.shared_rev <= seen;
    let changed: Vec<(&usize, &Build)> = theirs.iter().filter(|(slot, b)| pro.active(**slot).is_none_or(|p| !alike(&p.build, b, **slot))).collect();
    if shared || !changed.is_empty() {
        let rev = store::next_rev(&tx, user).await?;
        if shared {
            store::save_shared(&tx, user, any, rev).await?;
        }
        for (&slot, b) in changed {
            match pro.active(slot) {
                None => {
                    store::add(&tx, user, slot, &pro.free_name(slot, FIRST), true, b, rev).await?;
                }
                Some(p) if known && p.rev <= seen => store::save_build(&tx, p.id, b, rev).await?,
                Some(_) => {
                    let kept = pro.presets.iter().filter(|p| p.slot == slot);
                    if !blank.contains(&slot) && !kept.clone().any(|p| alike(&p.build, b, slot)) && kept.count() < MOST_KEPT {
                        store::add(&tx, user, slot, &pro.free_name(slot, FROM_GAME), false, b, rev).await?;
                        log_info!("EASHL", "{who}: position {slot} changed here and in the game; the game's build is kept beside it");
                    }
                }
            }
        }
    }
    let pro = store::read(&tx, user).await?.ok_or("no pro")?;
    tx.commit().await.map_err(store::err)?;
    Ok(answer(&pro, true, Some(&theirs), tells))
}

fn answer(pro: &store::Pro, newer: bool, theirs: Option<&BTreeMap<usize, Build>>, tells: bool) -> Json {
    let mut j = json!({"rev": pro.rev});
    if !newer {
        return j;
    }
    let mut set = serde_json::Map::new();
    for slot in slots() {
        let Some(p) = pro.active(slot) else { continue };
        let b = pro.whole(p);
        if theirs.is_some_and(|t| alike(&t[&slot], &b, slot) && pro.shares(&t[&slot].rec)) && (tells || b.pack == NO_PACK) {
            continue;
        }
        set.insert(slot.to_string(), json!({"rec": pieces(&b.rec, slot), "boosts": b.boosts, "pack": b.pack}));
    }
    if !set.is_empty() {
        j["set"] = set.into();
    }
    j
}
