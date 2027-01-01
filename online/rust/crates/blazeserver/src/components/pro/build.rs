//! One build: the game's 604-byte record of a position and its 27 boost places and its boost pack, read and changed by the game's rules.
//!
//! What could be got wrong here, each checked by `rinkside-blaze-harness eashlsite`: a rating above its cap or bought with more
//! XP than the category has, a boost on equipment it isn't made for or used twice, bytes changed that the page
//! doesn't show, an overall other than the game's.

use serde_json::{json, Map, Value as Json};

use super::catalog::{Setting, CATALOG, OVERALL};

pub const RECORD: usize = 604;
pub const BOOSTS: usize = 27;
/// No boost pack equipped.
pub const NO_PACK: i32 = -1;
/// Items from here on are a goalie's; the last is 122.
const GOALIE_ITEMS: i32 = 72;
const RATINGS: usize = 130;
const SPENT: usize = 580;
const ANNOUNCER: usize = 100;
/// The game shows a rating 36 above the byte.
const SHOWN: i32 = 36;
const TOP: i32 = 99;
const GENERIC_HEAD: [u8; 2] = [234, 96];

#[derive(Clone, PartialEq)]
pub struct Build {
    pub rec: Vec<u8>,
    pub boosts: [i32; BOOSTS],
    /// While one is equipped the game plays with its ratings; the build's own and its boosts wait.
    pub pack: i32,
}

fn goalie(slot: usize) -> bool {
    CATALOG.position(slot).is_some_and(|p| p.types == "G")
}

fn type_at(slot: usize) -> usize {
    if goalie(slot) { 153 } else { 162 }
}

fn fits(s: &Setting, slot: usize) -> bool {
    s.who.is_empty() || (s.who == "goalie") == goalie(slot)
}

/// The bytes every build of the player has alike: name, birth, looks and the announcer's name.
pub fn shared_bytes() -> Vec<usize> {
    CATALOG.settings.iter().filter(|s| s.shared).flat_map(Setting::bytes).chain([ANNOUNCER, ANNOUNCER + 1]).collect()
}

/// The bytes that make a build of this position: the ones a change here or in the game is known by. The overall isn't
/// among them, as it follows from the others.
pub fn own_bytes(slot: usize) -> Vec<usize> {
    let ratings = if goalie(slot) { 19 } else { 25 };
    CATALOG.settings.iter().filter(|s| !s.shared && fits(s, slot)).flat_map(Setting::bytes)
        .chain(RATINGS + 1..=RATINGS + ratings).chain([type_at(slot)]).chain(SPENT..SPENT + 12).collect()
}

/// `from`'s bytes `at` over `to`'s.
pub fn lay(to: &mut [u8], from: &[u8], at: &[usize]) {
    at.iter().for_each(|&i| to[i] = from[i]);
}

pub fn same(a: &[u8], b: &[u8], at: &[usize]) -> bool {
    at.iter().all(|&i| a[i] == b[i])
}

fn text(rec: &[u8], s: &Setting) -> String {
    rec[s.at[0]..s.at[0] + s.size].iter().take_while(|b| **b != 0).map(|b| *b as char).collect()
}

fn read_number(rec: &[u8], s: &Setting) -> i64 {
    match (s.id.as_str(), s.at.as_slice()) {
        ("birth_year", [_, at]) => 1774 + rec[*at] as i64,
        ("weight", [a, b]) => (rec[*a] as i64) << 8 | rec[*b] as i64,
        (_, at) => rec[at[0]] as i64,
    }
}

fn female(rec: &[u8]) -> bool {
    CATALOG.setting("head").is_some_and(|h| h.choices().any(|c| c.v == rec[98..100] && c.when.get("gender").is_some_and(|g| g == "Female")))
}

fn read(rec: &[u8], s: &Setting) -> Json {
    match (s.kind.as_str(), s.id.as_str()) {
        ("text", _) => json!(text(rec, s)),
        ("number", _) => json!(read_number(rec, s)),
        ("colors", _) => json!(rec[s.at[0]..s.at[0] + 3 * s.zones.len()].chunks(3).map(|c| format!("#{:02x}{:02x}{:02x}", c[0], c[1], c[2])).collect::<Vec<_>>()),
        (_, "gender") => json!(female(rec) as u8),
        (_, "head_kind") => json!((rec[98..100] == GENERIC_HEAD) as u8),
        _ => json!(s.choices().position(|c| c.v.iter().zip(&s.at).all(|(v, at)| rec[*at] == *v))),
    }
}

/// `v` as the page sends it: the option's number, the number itself, the words, or a list of colors.
fn write(rec: &mut [u8], s: &Setting, v: &Json) -> Result<(), String> {
    let bad = || format!("{} can't be that.", s.name);
    match s.kind.as_str() {
        "text" => {
            let t = v.as_str().ok_or_else(bad)?.split_whitespace().collect::<Vec<_>>().join(" ");
            let ok = |c: char| c.is_ascii_alphanumeric() || " -'.".contains(c);
            if t == text(rec, s) {
                return Ok(());
            }
            if t.is_empty() || t.len() > s.most || !t.chars().all(ok) {
                return Err(format!("{} is 1 to {} plain letters.", s.name, s.most));
            }
            let words = |o: &super::catalog::Opt| matches!(o, super::catalog::Opt::Word(w) if w.eq_ignore_ascii_case(&t));
            if !s.options.is_empty() && !s.options.iter().any(words) {
                return Err(format!("Pick the {} from the list.", s.name.to_lowercase()));
            }
            // The game has its cities in capitals.
            let t = if s.options.is_empty() { t } else { t.to_ascii_uppercase() };
            let to = &mut rec[s.at[0]..s.at[0] + s.size];
            to.fill(0);
            to[..t.len()].copy_from_slice(t.as_bytes());
        }
        "number" => {
            let n = v.as_i64().filter(|n| (s.min..=s.max).contains(n)).ok_or_else(|| format!("{} is {} to {}.", s.name, s.min, s.max))?;
            match (s.id.as_str(), s.at.as_slice()) {
                ("birth_year", [a, b]) => (rec[*a], rec[*b]) = ((n - 1792) as u8, (n - 1774) as u8),
                ("weight", [a, b]) => (rec[*a], rec[*b]) = ((n >> 8) as u8, n as u8),
                (_, at) => rec[at[0]] = n as u8,
            }
        }
        "colors" => {
            let zones = v.as_array().filter(|z| z.len() == s.zones.len()).ok_or_else(bad)?;
            for (i, z) in zones.iter().enumerate() {
                let n = z.as_str().and_then(|z| z.strip_prefix('#')).filter(|z| z.len() == 6).and_then(|z| u32::from_str_radix(z, 16).ok()).ok_or_else(bad)?;
                rec[s.at[0] + 3 * i..][..3].copy_from_slice(&n.to_be_bytes()[1..]);
            }
        }
        _ => {
            let c = v.as_u64().and_then(|i| s.choices().nth(i as usize)).ok_or_else(bad)?;
            // The same again must not undo what hangs on it (a gender or a head type brings a head).
            if read(rec, s) == *v {
                return Ok(());
            }
            if c.when.get("gender").is_some_and(|g| (g == "Female") != female(rec)) || s.id == "head_kind" && c.v == GENERIC_HEAD && female(rec) {
                return Err(format!("That {} isn't for this player.", s.name.to_lowercase()));
            }
            s.at.iter().zip(&c.v).for_each(|(at, b)| rec[*at] = *b);
        }
    }
    Ok(())
}

/// What the game does by itself: no visor on a helmet that takes none, no tint without a visor.
fn settle(rec: &mut [u8]) {
    let is = |id: &str, f: &dyn Fn(&super::catalog::Choice) -> bool| {
        CATALOG.setting(id).is_some_and(|s| s.choices().any(|c| rec[s.at[0]] == c.v[0] && f(c)))
    };
    if is("helmet", &|c| c.no_visor) {
        rec[436] = 2;
    }
    if rec[436] == 2 {
        rec[437] = 0;
    }
}

/// The page's changes to the settings; the ones of `shared` or the ones of the position only.
pub fn set(rec: &mut [u8], slot: usize, shared: bool, changes: &Map<String, Json>) -> Result<(), String> {
    for id in changes.keys() {
        if !CATALOG.setting(id).is_some_and(|s| s.shared == shared && (shared || fits(s, slot))) {
            return Err("This version doesn't know one of those settings.".into());
        }
    }
    // In the catalog's order: a gender is picked before its head.
    for s in &CATALOG.settings {
        if let Some(v) = changes.get(&s.id) {
            write(rec, s, v)?;
        }
    }
    if !shared && !goalie(slot) {
        settle(rec);
    }
    Ok(())
}

pub fn settings(rec: &[u8], slot: usize, shared: bool) -> Json {
    Json::Object(CATALOG.settings.iter().filter(|s| s.shared == shared && (shared || fits(s, slot))).map(|s| (s.id.clone(), read(rec, s))).collect())
}

fn shown(rec: &[u8], attribute: usize) -> i32 {
    rec[RATINGS + attribute] as i8 as i32 + SHOWN
}

fn ratings(rec: &[u8], slot: usize) -> Vec<i32> {
    (0..=if goalie(slot) { 19 } else { 25 }).map(|a| shown(rec, a)).collect()
}

/// The ratings the build is played with, as the game's (`sub_8295D2E0`, goalies `sub_8295D390`): its boost pack's, or its own and
/// its boosts, up to the player type's caps.
fn played(b: &Build, slot: usize) -> Vec<i32> {
    let mut r = ratings(&b.rec, slot);
    if let Some(p) = CATALOG.packs.iter().find(|p| p.id == b.pack) {
        r.iter_mut().zip(&p.ratings).filter(|(_, v)| **v > 0).for_each(|(r, v)| *r = *v);
        return r;
    }
    for item in b.boosts {
        if let Some(x) = CATALOG.boosts.iter().find(|x| (x.id..x.id + 3).contains(&item)) {
            // The game's own block is taken as it is: a skater's boost may be at a goalie's.
            if let Some(r) = r.get_mut(x.attr) {
                *r += CATALOG.boost_amounts[(item - x.id) as usize];
            }
        }
    }
    let group = CATALOG.position(slot).map_or("", |p| p.types.as_str());
    if let Some(t) = CATALOG.types.iter().find(|t| t.group == group && t.v == b.rec[type_at(slot)]) {
        r.iter_mut().zip(&t.cap).for_each(|(r, cap)| *r = (*r).min(*cap));
    }
    r
}

fn overall(ratings: &[i32], slot: usize) -> i32 {
    let types = CATALOG.position(slot).map_or("F", |p| p.types.as_str());
    let total: i32 = OVERALL[types].iter().enumerate().map(|(i, row)| {
        let (low, high, share) = (row[0], row[1], row[2]);
        let sum: i32 = row[3..].chunks_exact(2).map(|p| ratings[p[0] as usize] * p[1]).sum();
        let score = ((sum - low * 100) * 10 / (high - low)).max(0);
        share * if types != "G" && matches!(i, 1 | 3) && sum > high * 100 { score } else { score.min(999) }
    }).sum();
    (total / 1000).clamp(SHOWN, TOP)
}

/// The player type and every rating, as the page has them (`want[attribute]`, shown values).
pub fn train(rec: &mut [u8], slot: usize, kind: u8, want: &[i32]) -> Result<(), String> {
    let group = CATALOG.position(slot).map_or("", |p| p.types.as_str());
    let t = CATALOG.types.iter().find(|t| t.group == group && t.v == kind).ok_or("Pick a player type.")?;
    if rec[type_at(slot)] == kind && want == ratings(rec, slot) {
        return Ok(());
    }
    let cats = if goalie(slot) { &CATALOG.attributes.goalie } else { &CATALOG.attributes.skater };
    for (c, cat) in cats.iter().enumerate() {
        let mut spent = 0;
        for (a, name) in &cat.attributes {
            let to = *want.get(*a).ok_or("Some attributes are missing.")?;
            if !(CATALOG.start..=t.cap[*a]).contains(&to) {
                return Err(format!("{name} is {} to {} for this player type.", CATALOG.start, t.cap[*a]));
            }
            spent += t.cost[a][..(to - CATALOG.start) as usize].iter().sum::<i32>();
        }
        if spent > CATALOG.xp {
            return Err(format!("That takes {spent} XP in one category. Each has {}.", CATALOG.xp));
        }
        for (a, _) in &cat.attributes {
            rec[RATINGS + a] = (want[*a] - SHOWN) as u8;
        }
        rec[SPENT + 4 * c..][..4].copy_from_slice(&spent.to_be_bytes());
    }
    rec[type_at(slot)] = kind;
    // Without the boosts: the game adds them itself.
    rec[RATINGS] = (overall(&ratings(rec, slot), slot) - SHOWN) as u8;
    Ok(())
}

/// The boost places as the page has them: 27 items, -1 for none.
pub fn fill(slot: usize, want: &[i64]) -> Result<[i32; BOOSTS], String> {
    let mut out = [-1; BOOSTS];
    if want.len() != BOOSTS {
        return Err("Some boost slots are missing.".into());
    }
    for (i, &item) in want.iter().enumerate().filter(|(_, v)| **v >= 0) {
        let item = i32::try_from(item).unwrap_or(i32::MAX);
        let place = CATALOG.boost_slots.iter().find(|s| s.kind == i / 3 && (s.who == "goalie") == goalie(slot));
        let boost = CATALOG.boosts.iter().find(|b| (b.id..b.id + 3).contains(&item));
        match (place, boost) {
            (Some(p), Some(b)) if (item >= GOALIE_ITEMS) == goalie(slot) && (p.any == 1 || p.kind == b.fits) => {}
            _ => return Err("That boost doesn't fit that equipment.".into()),
        }
        if out.contains(&item) {
            return Err("The same boost can only be used once.".into());
        }
        out[i] = item;
    }
    Ok(out)
}

/// The boost pack as the page has it: one of the position's, or -1.
pub fn equip(slot: usize, want: &Json) -> Result<i32, String> {
    let group = CATALOG.position(slot).map_or("", |p| p.types.as_str());
    let id = want.as_i64().unwrap_or(0);
    if id == NO_PACK as i64 {
        return Ok(NO_PACK);
    }
    CATALOG.packs.iter().find(|p| p.id as i64 == id && p.group == group).map(|p| p.id).ok_or_else(|| "That boost pack isn't for this position.".into())
}

/// What an attribute of a new profile's build is.
fn fresh(slot: usize, attribute: usize) -> i32 {
    match (goalie(slot), attribute) {
        (false, 16) | (true, 11) => 76,
        (true, 13) => 75,
        _ => CATALOG.start,
    }
}

/// Nothing bought and nothing equipped: a new profile's.
pub fn untouched(b: &Build, slot: usize) -> bool {
    b.pack == NO_PACK && b.boosts.iter().all(|i| *i < 0) && ratings(&b.rec, slot).iter().enumerate().skip(1).all(|(a, r)| *r <= fresh(slot, a) || *r > TOP)
}

pub fn json(b: &Build, slot: usize) -> Json {
    json!({"type": b.rec[type_at(slot)], "ratings": ratings(&b.rec, slot), "overall": overall(&played(b, slot), slot), "boosts": b.boosts, "pack": b.pack, "settings": settings(&b.rec, slot, false)})
}
