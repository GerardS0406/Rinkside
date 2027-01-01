//! The pages' side (`POST /<id>/eashl/pro` and `/eashl/build`): the signed-in player's builds, and the changes to them.
//!
//! What could go wrong, each checked by `rinkside-blaze-harness eashlsite`: a page that shows a build the game has
//! changed since saves over it (`rev` refuses that), somebody else's build changed, no build or two active for a
//! position, a request sent twice.

use serde_json::{json, Map, Value as Json};

use super::build::{self, Build};
use super::catalog::CATALOG;
use super::store::{self, Pro, MOST, NAME, R};
use crate::log::log_info;
use crate::state::Server;

/// Ok, or what the player is told (409).
pub type Told = Result<Json, String>;
const BUSY: &str = "The builds are busy. Try again.";
const EMPTY: &str = "Sign in once in the game first: that brings your pro here.";

fn view(pro: &Pro) -> Json {
    let positions: Vec<Json> = CATALOG.positions.iter().map(|p| {
        let builds: Vec<Json> = pro.presets.iter().filter(|b| b.slot == p.slot).map(|b| {
            let mut j = build::json(&b.build, p.slot);
            j["id"] = json!(b.id);
            j["name"] = json!(b.name);
            j["active"] = json!(b.active);
            j["rev"] = json!(b.rev);
            j
        }).collect();
        json!({"slot": p.slot, "builds": builds})
    }).collect();
    json!({"ready": true, "rev": pro.rev, "shared_rev": pro.shared_rev, "shared": build::settings(&pro.shared, 0, true), "positions": positions, "most": MOST})
}

pub async fn mine(srv: &Server, user: i64) -> R<Json> {
    let Some(db) = &srv.db else { return Err("no database".into()) };
    Ok(store::read(&**db, user).await?.as_ref().map_or_else(|| json!({"ready": false}), view))
}

fn named(j: &Json) -> Result<String, String> {
    let n = j["name"].as_str().unwrap_or("").split_whitespace().collect::<Vec<_>>().join(" ");
    if n.is_empty() || n.chars().count() > NAME || n.chars().any(char::is_control) {
        return Err(format!("A build's name has 1 to {NAME} characters."));
    }
    Ok(n)
}

/// The page's build over `b`: its settings, player type and attributes, boosts and boost pack; what it leaves out stays.
fn change(b: &mut Build, slot: usize, j: &Json) -> Result<(), String> {
    if let Some(set) = j["set"].as_object() {
        build::set(&mut b.rec, slot, false, set)?;
    }
    if let Some(want) = j["ratings"].as_array() {
        let want: Vec<i32> = want.iter().map(|v| v.as_i64().and_then(|v| i32::try_from(v).ok()).unwrap_or(0)).collect();
        let kind = j["type"].as_u64().and_then(|t| u8::try_from(t).ok()).ok_or("Pick a player type.")?;
        build::train(&mut b.rec, slot, kind, &want)?;
    }
    if let Some(want) = j["boosts"].as_array() {
        let want: Vec<i64> = want.iter().map(|v| v.as_i64().unwrap_or(-1)).collect();
        b.boosts = build::fill(slot, &want)?;
    }
    if let Some(want) = j.get("pack") {
        b.pack = build::equip(slot, want)?;
    }
    Ok(())
}

/// A change `j["do"]`: save, new, rename, use, delete (of the build `id`) or shared. The answer is `mine` after it; `made` is a new build.
pub async fn act(srv: &Server, user: i64, who: &str, j: &Json) -> R<Told> {
    let Some(db) = &srv.db else { return Ok(Err(BUSY.into())) };
    let mut c = db.checkout().await.map_err(store::err)?;
    let tx = c.transaction().await.map_err(store::err)?;
    store::lock(&tx, user).await?;
    let Some(pro) = store::read(&tx, user).await? else { return Ok(Err(EMPTY.into())) };
    let what = j["do"].as_str().unwrap_or("");
    let nothing = Map::new();
    if what == "shared" {
        if j["rev"].as_i64() != Some(pro.shared_rev) {
            return Ok(Err("Your player was changed somewhere else. Here is how it looks now.".into()));
        }
        let mut rec = pro.shared.clone();
        if let Err(e) = build::set(&mut rec, 0, true, j["set"].as_object().unwrap_or(&nothing)) {
            return Ok(Err(e));
        }
        let rev = store::next_rev(&tx, user).await?;
        store::save_shared(&tx, user, &rec, rev).await?;
        tx.commit().await.map_err(store::err)?;
        return mine(srv, user).await.map(Ok);
    }
    let Some(p) = pro.presets.iter().find(|p| Some(p.id) == j["id"].as_i64()) else {
        return Ok(Err("That build is gone.".into()));
    };
    let mut made = 0;
    match what {
        "save" => {
            if j["rev"].as_i64() != Some(p.rev) {
                return Ok(Err("This build was changed somewhere else. Here is how it is now.".into()));
            }
            let mut b = p.build.clone();
            if let Err(e) = change(&mut b, p.slot, j) {
                return Ok(Err(e));
            }
            if b != p.build {
                let rev = store::next_rev(&tx, user).await?;
                store::save_build(&tx, p.id, &b, rev).await?;
            }
        }
        // From the build `id`, with the page's changes: a copy, or a start from zero.
        "new" => {
            let name = match named(j) { Ok(n) => n, Err(e) => return Ok(Err(e)) };
            if pro.presets.iter().filter(|b| b.slot == p.slot).count() >= MOST {
                return Ok(Err(format!("A position has {MOST} builds at most. Delete one first.")));
            }
            let mut b = p.build.clone();
            if let Err(e) = change(&mut b, p.slot, j) {
                return Ok(Err(e));
            }
            let rev = store::next_rev(&tx, user).await?;
            made = store::add(&tx, user, p.slot, &pro.free_name(p.slot, &name), false, &b, rev).await?;
            if j["use"].as_bool() == Some(true) {
                store::activate(&tx, user, p.slot, made, rev).await?;
            }
        }
        "rename" => {
            let name = match named(j) { Ok(n) => n, Err(e) => return Ok(Err(e)) };
            if name != p.name {
                let name = if name.eq_ignore_ascii_case(&p.name) { name } else { pro.free_name(p.slot, &name) };
                store::rename(&tx, p.id, &name).await?;
            }
        }
        "use" if p.active => {}
        "use" => {
            let rev = store::next_rev(&tx, user).await?;
            store::activate(&tx, user, p.slot, p.id, rev).await?;
        }
        "delete" if p.active => return Ok(Err("This is your active build. Set another one active first.".into())),
        "delete" => store::delete(&tx, p.id).await?,
        _ => return Ok(Err("This version doesn't know that.".into())),
    }
    tx.commit().await.map_err(store::err)?;
    log_info!("EASHL", "{who}: {what} build {} ({}) on the website", p.id, p.slot);
    let mut j = mine(srv, user).await?;
    if made != 0 {
        j["made"] = json!(made);
    }
    Ok(Ok(j))
}
