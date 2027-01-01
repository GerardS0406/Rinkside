//! `eashlsite --match <rinkside-match>`: My Pro and the clubs on the website, against the game's: this Blaze server on a
//! throwaway PostgreSQL and a real match server. The game's side of the builds is played by the calls its hook makes
//! (online/client/eashl/pro_sync.cpp), with records made here.
//!
//! `--hold <s>` keeps the servers up afterwards for tools/e2e/eashl_page_test.mjs, which signs in as `web_center`.
//!
//! What could fail: a build the game would not have allowed, an overall other than the game's, a change lost when both sides made one, a
//! page saving over a newer build, another player's build touched, no build or two active, bytes changed that nobody here knows, a
//! club made on the website that the game shows wrong.

use std::path::Path;
use std::time::Duration;

use blaze_proto::tdf::Struct;
use serde_json::{json, Map, Value as Json};

use crate::conformance::Report;
use crate::dbchecks::{self, e, sign};
use crate::fakematch::FakeMatch;
use crate::hutsite::{at_once, get, serve, xuid, KEY, PASSWORD};
use crate::pg::Pg;

const NAMES: [&str; 3] = ["web_center", "club_mate", "no_pro"];
const RECORD: usize = 604;

#[derive(Clone)]
struct Web {
    site: String,
    token: String,
}

impl Web {
    fn post(&self, what: &str, body: Json) -> (u16, Json) {
        for _ in 0..12 {
            let r = ureq::post(&format!("{}/api/eashl/{what}", self.site)).set("Authorization", &format!("Bearer {}", self.token)).timeout(Duration::from_secs(20)).send_json(body.clone());
            match r {
                // The site takes 20 actions in 10 s from a player.
                Err(ureq::Error::Status(429, _)) => std::thread::sleep(Duration::from_secs(1)),
                Ok(r) | Err(ureq::Error::Status(_, r)) => return (r.status(), r.into_json().unwrap_or(Json::Null)),
                Err(x) => return (0, json!(x.to_string())),
            }
        }
        (429, Json::Null)
    }
    fn pro(&self) -> Json {
        self.post("pro", json!({})).1
    }
}

/// The active build of a position as the page has it.
fn active(pro: &Json, slot: i64) -> Json {
    builds(pro, slot).into_iter().find(|b| b["active"] == true).unwrap_or_default()
}

fn builds(pro: &Json, slot: i64) -> Vec<Json> {
    pro["positions"].as_array().and_then(|p| p.iter().find(|p| p["slot"] == slot)).and_then(|p| p["builds"].as_array().cloned()).unwrap_or_default()
}

/// A PC's game: its five records and boosts, and what it last had from the server.
#[derive(Clone)]
struct Game {
    recs: Vec<(usize, Vec<u8>, Vec<i64>)>,
    /// The boost pack of each position.
    packs: [i64; 6],
    /// It says what its packs are: a game from before 0.43.0 doesn't.
    tells: bool,
    seen: i64,
    /// Not synced since it was started.
    start: bool,
    web: Web,
}

impl Game {
    /// A new profile: every rating at the start, a byte of its own where nobody here knows one.
    fn new(web: &Web) -> Game {
        let recs = [(0, 0, 6), (1, 1, 6), (2, 2, 7), (3, 3, 1), (5, 4, 0)].map(|(slot, position, kind)| {
            let mut r = vec![0u8; RECORD];
            r[..4].copy_from_slice(b"Test");
            r[25..31].copy_from_slice(b"Player");
            r[50..59].copy_from_slice(b"VANCOUVER");
            (r[91], r[109], r[115], r[107], r[120], r[418]) = (194, 212, 1, 185, 72, 15);
            (r[98], r[99], r[121], r[200], r[436]) = (234, 96, position, 77, 2);
            r[131..156].fill(29);
            r[if slot == 5 { 153 } else { 162 }] = kind;
            r[if slot == 5 { 141 } else { 146 }] = 40;
            if slot == 5 {
                r[143] = 39;
            }
            for c in 0..3 {
                r[568 + 4 * c + 2..568 + 4 * c + 4].copy_from_slice(&2500u16.to_be_bytes());
            }
            (slot, r, vec![-1; 27])
        });
        Game { recs: recs.to_vec(), packs: [-1; 6], tells: true, seen: 0, start: false, web: web.clone() }
    }

    fn at(&mut self, slot: usize) -> &mut (usize, Vec<u8>, Vec<i64>) {
        self.recs.iter_mut().find(|r| r.0 == slot).unwrap()
    }

    fn call(&self, bring: bool) -> (u16, Json) {
        let mut j = json!({"seen": self.seen});
        if bring {
            let mut b: Map<String, Json> = self.recs.iter().map(|(s, r, b)| (s.to_string(), json!({"rec": r.iter().map(|b| format!("{b:02x}")).collect::<String>(), "boosts": b}))).collect();
            if self.tells {
                b.iter_mut().for_each(|(s, b)| b["pack"] = json!(self.packs[s.parse::<usize>().unwrap()]));
            }
            j["builds"] = b.into();
            j["start"] = self.start.into();
        }
        self.web.post("sync", j)
    }

    /// What the game's hook does with an answer.
    fn take(&mut self, answer: &Json) {
        self.seen = answer["rev"].as_i64().unwrap_or(self.seen);
        for (slot, b) in answer["set"].as_object().cloned().unwrap_or_default() {
            if let Some(pack) = b["pack"].as_i64() {
                self.packs[slot.parse::<usize>().unwrap()] = pack;
            }
            let r = self.at(slot.parse().unwrap());
            for piece in b["rec"].as_array().unwrap() {
                let (at, hex) = (piece[0].as_u64().unwrap() as usize, piece[1].as_str().unwrap());
                for i in 0..hex.len() / 2 {
                    r.1[at + i] = u8::from_str_radix(&hex[2 * i..2 * i + 2], 16).unwrap();
                }
            }
            r.2 = b["boosts"].as_array().unwrap().iter().map(|v| v.as_i64().unwrap()).collect();
        }
    }

    fn sync(&mut self, bring: bool) -> Json {
        let r = self.call(bring);
        self.take(&r.1);
        r.1
    }
}

pub fn run(exe: &Path, match_exe: &Path, out: &Path, hold: u64) -> Json {
    let report = Report::default();
    let started = std::time::Instant::now();
    report.section("EASHL on the website", || {
        let fake = FakeMatch::start().map_err(e)?;
        let pg = Pg::start("eashlsite")?;
        pg.reset()?;
        let blaze = dbchecks::start(exe, &out.join("blaze"), &pg, &fake, &["GameReportTrust: Off", &format!("ObserverKey: {KEY}")])?;
        let (_server, site) = serve(match_exe, out, &format!("a={}", blaze.api))?;
        let mut webs = Vec::new();
        for name in NAMES {
            let r: Json = ureq::post(&format!("{site}/api/register")).send_json(json!({"username": name, "password": PASSWORD})).map_err(e)?.into_json().map_err(e)?;
            webs.push(Web { site: site.clone(), token: r["token"].as_str().ok_or("no token")?.into() });
        }
        let [me, mate, nobody] = <[Web; 3]>::try_from(webs).map_err(|_| "webs")?;
        let (mut mine, _) = sign(blaze.core, (NAMES[0], xuid(NAMES[0])))?;
        let (_theirs, _) = sign(blaze.core, (NAMES[1], xuid(NAMES[1])))?;
        pros(&report, &pg, &me, &mate, &nobody)?;
        clubs(&report, &me, &mate, &mut mine)?;
        if hold > 0 {
            println!("site: {site}  (sign in: {} / {PASSWORD}), up for {hold} s", NAMES[0]);
            std::thread::sleep(Duration::from_secs(hold));
        }
        Ok(())
    });
    crate::conformance::finish(report, started, json!({}))
}

fn pros(report: &Report, pg: &Pg, me: &Web, mate: &Web, nobody: &Web) -> Result<(), String> {
    let n = |q: &str| pg.sql(q).ok().and_then(|s| s.trim().parse::<i64>().ok()).unwrap_or(-1);
    let one_each = || n("SELECT COUNT(*) FROM (SELECT 1 FROM eashl_builds GROUP BY user_id, slot HAVING COUNT(*) FILTER (WHERE active) <> 1) x") == 0;
    let anyone = Web { site: me.site.clone(), token: "wrong".into() };
    for what in ["mine", "act", "tracker", "pro", "build", "sync"] {
        report.check(&format!("not signed in: {what} is refused"), anyone.post(what, json!({"user": 1, "do": "leave"})).0 == 401, "");
    }
    let cat = get(&format!("{}/api/eashl/catalog", me.site))?;
    report.check("the catalog has the settings, types, boosts and overalls", cat["settings"].as_array().map_or(0, Vec::len) > 40 && cat["overall"]["F"].as_array().map(Vec::len) == Some(6), "");

    // ---- the game brings its pro ----
    report.check("no pro yet: the page is told so", nobody.pro() == json!({"ready": false}) && nobody.post("build", json!({"do": "save"})).0 == 409, "");
    let mut pc = Game::new(me);
    report.check("a game with nothing changed is asked for its builds the first time", pc.call(false).1 == json!({"send": true}), "");
    let r = pc.sync(true);
    let p = me.pro();
    report.check("the game's pro is on the website", r == json!({"rev": 1}) && p["ready"] == true && p["shared"]["first"] == "Test" && p["shared"]["city"] == "VANCOUVER"
        && p["shared"]["birth_year"] == 1986 && one_each(), format!("{r} {}", p["shared"]));
    let c = active(&p, 0);
    report.check("its Center: 65 everywhere, 48 overall as in the game", c["ratings"][7] == 65 && c["overall"] == 48 && c["type"] == 6 && c["settings"]["weight"] == 185 && c["settings"]["height"] == 72, c.to_string());
    report.check("asked again nothing changes", pc.sync(false) == json!({"rev": 1}) && pc.sync(true) == json!({"rev": 1}), "");

    // ---- the page changes it ----
    let save = |web: &Web, b: &Json, more: Json| {
        let mut j = json!({"do": "save", "id": b["id"], "rev": b["rev"]});
        more.as_object().unwrap().iter().for_each(|(k, v)| j[k] = v.clone());
        web.post("build", j)
    };
    let mut up = c["ratings"].clone();
    up[7] = json!(87);
    let r = save(me, &c, json!({"type": 6, "ratings": up, "set": {"stick": 3, "number": 97, "visor": 2, "tint": 4}, "boosts": boosts(&[(3, 14)])}));
    let c = active(&r.1, 0);
    report.check("a save: 87 Deking, a stick, a +7 boost, 49 overall as in the game", r.0 == 200 && c["ratings"][7] == 87 && c["overall"] == 49 && c["settings"]["stick"] == 3 && c["boosts"][3] == 14
        && c["settings"]["number"] == 97, format!("{} {c}", r.0));
    pc.sync(false);
    let rec = pc.at(0).clone();
    report.check("the game has it: the rating, its 520 XP, the number, the stick, the tint and the boost", rec.1[137] == 51 && rec.1[582..584] == 520u16.to_be_bytes() && rec.1[418] == 97 && rec.1[440] == 94
        && rec.1[436..438] == [1, 4] && rec.1[130] == 13 && rec.2[3] == 14, format!("{:?}", &rec.1[130..163]));
    report.check("and a byte nobody here knows is as it was", rec.1[200] == 77 && rec.1[568..580] == Game::new(me).at(0).1[568..580], "");

    // ---- what the game would not allow ----
    let mut dear = c["ratings"].clone();
    for a in [7, 13, 14, 15, 17] { dear[a] = json!(93); }
    let mut high = c["ratings"].clone();
    high[2] = json!(99);
    let mut low = c["ratings"].clone();
    low[7] = json!(40);
    for (why, more) in [
        ("more XP than a category has", json!({"type": 6, "ratings": dear})), ("over the type's cap", json!({"type": 6, "ratings": high})), ("under the start", json!({"type": 6, "ratings": low})),
        ("a defenseman's type", json!({"type": 1, "ratings": c["ratings"]})), ("too few ratings", json!({"type": 6, "ratings": [48]})),
        ("a skate boost on a stick", json!({"boosts": boosts(&[(3, 0)])})), ("a boost used twice", json!({"boosts": boosts(&[(0, 0), (9, 0)])})), ("a goalie's boost", json!({"boosts": boosts(&[(9, 105)])})),
        ("a boost pack in a boost's place", json!({"boosts": boosts(&[(9, 150)])})), ("a boost on a goalie's mask", json!({"boosts": boosts(&[(12, 105)])})), ("too few slots", json!({"boosts": [1]})),
        ("a defenseman's pack", json!({"pack": 150})), ("a goalie's pack", json!({"pack": 160})), ("a pack that isn't there", json!({"pack": 163})), ("no pack at all", json!({"pack": null})),
        ("a stick that isn't there", json!({"set": {"stick": 27}})), ("a number over 99", json!({"set": {"number": 100}})), ("a goalie's pads", json!({"set": {"pads": 0}})),
        ("a setting that isn't there", json!({"set": {"rating": 1}})), ("a shared setting", json!({"set": {"first": "Other"}})),
    ] {
        let r = save(me, &c, more);
        report.check(&format!("refused: {why}"), r.0 == 409 && r.1["error"].is_string(), format!("{r:?}"));
    }
    report.check("the refused ones changed nothing", active(&me.pro(), 0) == c, "");
    let r = save(me, &c, json!({"set": {"helmet": 9}}));
    report.check("a helmet without a visor takes the visor off, as in the game", r.0 == 200 && active(&r.1, 0)["settings"]["visor"] == 0 && active(&r.1, 0)["settings"]["tint"] == 0, "");
    let r = save(me, &c, json!({"set": {"number": 5}}));
    report.check("a page that shows an older build can't save over it", r.0 == 409, format!("{r:?}"));
    let c = active(&me.pro(), 0);
    let r = save(mate, &c, json!({"set": {"number": 5}}));
    report.check("another player's build is out of reach", r.0 == 409 && active(&me.pro(), 0) == c, format!("{r:?}"));

    // ---- boost packs ----
    let c = active(&me.pro(), 0);
    let r = save(me, &c, json!({"pack": 156}));
    let on = active(&r.1, 0);
    pc.sync(false);
    report.check("the Sniper pack: its overall, with the build's own ratings and boosts kept", r.0 == 200 && on["pack"] == 156 && on["overall"] != c["overall"] && on["ratings"] == c["ratings"] && on["boosts"] == c["boosts"], format!("{c} {on}"));
    report.check("the game has the pack, and its record is as it was", pc.packs == [156, -1, -1, -1, -1, -1] && pc.at(0).1[137] == 51 && pc.at(0).2[3] == 14, format!("{:?}", pc.packs));
    let mut old = pc.clone();
    (old.tells, old.packs) = (false, [-1; 6]);
    old.at(1).1[418] = 21;
    old.sync(true);
    report.check("a game that says nothing of packs leaves them on, and its changes count", active(&me.pro(), 0)["pack"] == 156 && active(&me.pro(), 1)["settings"]["number"] == 21 && builds(&me.pro(), 0).len() == 1, "");
    report.check("the same game after its update is given the pack", old.packs[0] == 156, format!("{:?}", old.packs));
    pc.sync(false);
    (pc.packs[0], pc.packs[5]) = (-1, 161);
    pc.sync(true);
    let p = me.pro();
    report.check("a pack taken off and one put on in the game are so on the page", active(&p, 0) == json!({"pack": -1, "rev": active(&p, 0)["rev"], "overall": c["overall"]}).as_object().unwrap().iter().fold(on.clone(), |mut b, (k, v)| { b[k] = v.clone(); b })
        && active(&p, 5)["pack"] == 161 && builds(&p, 0).len() == 1, format!("{} {}", active(&p, 0), active(&p, 5)));
    let b = active(&p, 5);
    save(me, &b, json!({"pack": 160}));
    pc.packs[5] = 162;
    pc.sync(true);
    let p = me.pro();
    report.check("both changed the pack: the website's is played, the game's is kept beside it", pc.packs[5] == 160 && active(&p, 5)["pack"] == 160 && builds(&p, 5).iter().any(|b| b["pack"] == 162 && b["active"] == false), format!("{:?}", builds(&p, 5)));
    let g = builds(&p, 5).into_iter().find(|b| b["pack"] == 162).unwrap_or_default();
    me.post("build", json!({"do": "use", "id": g["id"]}));
    pc.sync(false);
    report.check("another build set active brings its own pack", pc.packs[5] == 162 && one_each(), format!("{:?}", pc.packs));
    let r = me.post("build", json!({"do": "new", "id": g["id"], "name": "Copy"}));
    let copy = builds(&r.1, 5).into_iter().find(|b| b["id"] == r.1["made"]).unwrap_or_default();
    report.check("a copy of a build has its pack", copy["pack"] == 162, copy.to_string());

    // ---- what all builds share ----
    let shared = |set: Json| me.post("build", json!({"do": "shared", "rev": me.pro()["shared_rev"], "set": set}));
    for (why, set) in [("an empty name", json!({"first": " "})), ("a name with other signs", json!({"last": "<b>"})), ("a city that isn't there", json!({"city": "Nowhere"})),
        ("a year before 1965", json!({"birth_year": 1900})), ("a man's head for a woman", json!({"gender": 1, "head": 0})),
        ("the generic head for a woman", json!({"gender": 1, "head_kind": 1}))] {
        let r = shared(set);
        report.check(&format!("refused: {why}"), r.0 == 409, format!("{r:?}"));
    }
    let first = me.pro()["shared"]["head_kind"].clone();
    let r = shared(json!({"head": 0}));
    pc.sync(false);
    report.check("a new player has the generic head; a picked one makes it custom", first == 1 && r.1["shared"]["head_kind"] == 0 && pc.at(0).1[98..100] == [82, 208], format!("{first} {r:?}"));
    let r = shared(json!({"first": "Sample", "city": "Montreal", "birth_year": 2000, "gender": 1, "head": 25, "hair": 7}));
    pc.sync(false);
    let all = |f: &dyn Fn(&[u8]) -> bool| pc.recs.iter().all(|r| f(&r.1));
    report.check("the name, city, year and head are in all five of the game's records", r.0 == 200 && r.1["shared"]["gender"] == 1 && all(&|r| r.starts_with(b"Sample\0") && r[50..59] == *b"MONTREAL\0"
        && (r[91], r[109]) == (208, 226) && r[98..100] == [117, 150] && r[422] == 8), format!("{r:?}"));

    // ---- presets ----
    let c = active(&me.pro(), 0);
    let new = |name: &str, more: Json| {
        let mut j = json!({"do": "new", "id": c["id"], "name": name});
        more.as_object().unwrap().iter().for_each(|(k, v)| j[k] = v.clone());
        me.post("build", j)
    };
    let mut plain = c["ratings"].clone();
    (1..26).filter(|a| *a != 16).for_each(|a| plain[a] = json!(65));
    let r = new("Sniper", json!({"type": 7, "ratings": plain, "boosts": boosts(&[])}));
    let sniper = r.1["made"].clone();
    report.check("a new build beside the active one, from zero", r.0 == 200 && builds(&r.1, 0).len() == 2 && active(&r.1, 0) == c && pc.sync(false)["set"].is_null() | (pc.at(0).1[162] == 6), format!("{r:?}"));
    let r = me.post("build", json!({"do": "use", "id": sniper}));
    pc.sync(false);
    report.check("set active, the game has it", r.0 == 200 && one_each() && pc.at(0).1[162] == 7 && pc.at(0).1[137] == 29 && pc.at(0).1[580..584] == [0; 4] && pc.at(0).2 == vec![-1; 27], "");
    report.check("the active build can't be deleted", me.post("build", json!({"do": "delete", "id": sniper})).0 == 409, "");
    let r = me.post("build", json!({"do": "rename", "id": sniper, "name": c["name"]}));
    report.check("two builds of a position never have one name", r.0 == 200 && builds(&r.1, 0).iter().any(|b| b["name"] == "Build 2"), format!("{:?}", builds(&r.1, 0)));

    // ---- both sides ----
    pc.at(0).1[418] = 11;
    pc.sync(true);
    report.check("a change in the game is on the page, on the active build", active(&me.pro(), 0)["settings"]["number"] == 11 && builds(&me.pro(), 0).len() == 2, "");
    pc.at(0).1[418] = 12;
    pc.at(1).1[418] = 13;
    pc.at(3).1[137] = 31;
    let b = active(&me.pro(), 0);
    save(me, &b, json!({"set": {"number": 88}}));
    let r = pc.sync(true);
    let p = me.pro();
    report.check("both changed one build: the website's is played", r["set"]["0"].is_object() && pc.at(0).1[418] == 88 && active(&p, 0)["settings"]["number"] == 88, r.to_string());
    report.check("the other positions keep the game's change", active(&p, 1)["settings"]["number"] == 13 && active(&p, 3)["ratings"][7] == 67 && r["set"].as_object().map(Map::len) == Some(1), r.to_string());
    // Only a number apart and nothing bought: not worth keeping. With XP in it, it is.
    let had = builds(&p, 0).len();
    pc.at(0).1[137] = 39;
    let b = active(&me.pro(), 0);
    save(me, &b, json!({"set": {"number": 89}}));
    pc.sync(true);
    let p = me.pro();
    let kept = builds(&p, 0).into_iter().find(|b| b["name"] == "From the game").unwrap_or_default();
    report.check("both changed one build: the game's stays beside it", builds(&p, 0).len() == had + 1 && kept["ratings"][7] == 75 && kept["active"] == false && pc.at(0).1[418] == 89, kept.to_string());
    let mut other = Game::new(me);
    other.at(1).1[140] = 45;
    other.sync(true);
    let p = me.pro();
    report.check("a second PC with a pro of its own gets the website's, and its build is kept", other.at(0).1[418] == 89 && other.at(0).1.starts_with(b"Sample") && builds(&p, 1).len() == 2 && builds(&p, 2).len() == 1 && one_each(),
        format!("{} {}", builds(&p, 1).len(), builds(&p, 2).len()));
    let before = builds(&p, 1).len();
    let mut again = Game::new(me);
    again.at(1).1[140] = 45;
    again.sync(true);
    report.check("the same once more keeps it once", builds(&me.pro(), 1).len() == before, "");

    // ---- a save lost ----
    let lost = |start: bool| { let mut g = Game::new(me); (g.seen, g.start) = (me.pro()["rev"].as_i64().unwrap_or(0), start); g };
    let b = active(&me.pro(), 1);
    save(me, &b, json!({"type": b["type"], "ratings": b["ratings"], "boosts": boosts(&[(0, 0)])}));
    let was = me.pro();
    let mut pc = lost(true);
    pc.sync(true);
    report.check("a PC whose save was lost gets every build back", me.pro()["positions"] == was["positions"] && me.pro()["shared"] == was["shared"] && pc.at(1).2[0] == 0 && pc.at(0).1.starts_with(b"Sample"), format!("{was} / {}", me.pro()));
    let mut pc = lost(false);
    pc.sync(true);
    report.check("a player who starts all over in the game's editor does so", active(&was, 1)["boosts"][0] == 0 && active(&me.pro(), 1)["boosts"][0] == -1, active(&me.pro(), 1).to_string());
    let mut pc = lost(true);
    pc.at(3).1[140] = 45;
    pc.sync(true);
    report.check("builds changed while the server was away count at the next start", active(&me.pro(), 3)["ratings"][10] == 81, active(&me.pro(), 3).to_string());

    // ---- at once ----
    let mut two = Game::new(mate);
    let first = two.clone();
    let r = at_once((0..5).map(|_| { let g = first.clone(); Box::new(move || g.call(true)) as Box<dyn FnOnce() -> (u16, Json) + Send> }).collect());
    two.sync(true);
    report.check("five first calls at once make one pro", r.iter().all(|r| r.0 == 200) && builds(&mate.pro(), 0).len() == 1 && one_each(), format!("{r:?}"));
    let b = active(&mate.pro(), 0);
    let r = at_once((0..5).map(|i| { let (w, b) = (mate.clone(), b.clone()); Box::new(move || w.post("build", json!({"do": "save", "id": b["id"], "rev": b["rev"], "set": {"number": 20 + i}}))) as Box<dyn FnOnce() -> (u16, Json) + Send> }).collect());
    report.check("five saves of one page at once: one is taken", r.iter().filter(|r| r.0 == 200).count() == 1, format!("{r:?}"));
    for i in 0..13 {
        mate.post("build", json!({"do": "new", "id": b["id"], "name": format!("More {i}")}));
    }
    report.check("a position has twelve builds at most", builds(&mate.pro(), 0).len() == 12, format!("{}", builds(&mate.pro(), 0).len()));

    // ---- the overall, with the boosts as the game's screens have it ----
    let b = active(&mate.pro(), 0);
    let all = boosts(&[(0, 2), (1, 5), (2, 8), (3, 14), (4, 17), (5, 65), (6, 29), (7, 26), (8, 50), (9, 20), (10, 68), (11, 56)]);
    let r = save(mate, &b, json!({"boosts": all}));
    let b = active(&r.1, 0);
    report.check("twelve +7 boosts take a new Center from 48 to 57", r.0 == 200 && b["overall"] == 57, format!("{r:?}"));
    let mut up = b["ratings"].clone();
    for (a, v) in [(6, 86), (14, 94), (21, 90), (24, 95)] { up[a] = json!(v); }
    let r = save(mate, &b, json!({"type": 7, "ratings": up}));
    report.check("a boost doesn't take a rating over its type's cap: 71, not 76", r.0 == 200 && active(&r.1, 0)["overall"] == 71, format!("{r:?}"));
    two.sync(false);
    report.check("the game's own record has the overall without them: it adds them itself", two.at(0).1[130] == 67 - 36, format!("{}", two.at(0).1[130]));
    let b = active(&r.1, 0);
    let r = save(mate, &b, json!({"boosts": boosts(&[])}));
    report.check("and 67 with the boosts off", active(&r.1, 0)["overall"] == 67, format!("{r:?}"));
    let b = active(&mate.pro(), 5);
    let r = save(mate, &b, json!({"boosts": boosts(&[(18, 74), (19, 77), (20, 80), (24, 83), (25, 86), (15, 113)])}));
    report.check("a goalie's count too", r.0 == 200 && active(&r.1, 5)["overall"].as_i64() > b["overall"].as_i64(), format!("{b} {r:?}"));
    Ok(())
}

fn boosts(at: &[(usize, i64)]) -> Json {
    let mut b = vec![-1; 27];
    at.iter().for_each(|(i, v)| b[*i] = *v);
    json!(b)
}

fn clubs(report: &Report, me: &Web, mate: &Web, game: &mut crate::client::Client) -> Result<(), String> {
    let act = |w: &Web, j: Json| w.post("act", j);
    let form = |name: &str| json!({"do": "create", "name": name, "abbr": "tst", "team": 5, "region": 9, "door": "ask", "about": "Testing"});
    report.check("clubs: nobody is in one yet", me.post("mine", json!({})).1["club"].is_null(), "");
    for (why, j) in [("a name of four letters", form("Four")), ("a name of 26", form(&"A".repeat(26))), ("no region", { let mut j = form("Harness HC"); j["region"] = json!(0); j }),
        ("a uniform of no team", { let mut j = form("Harness HC"); j["team"] = json!(99999); j })] {
        let r = act(me, j);
        report.check(&format!("clubs: {why} is refused"), r.0 == 409, format!("{r:?}"));
    }
    let r = act(me, form("Harness HC"));
    let id = r.1["club"]["id"].as_i64().unwrap_or(0);
    report.check("clubs: made on the website, its maker owns it", r.0 == 200 && id > 0 && r.1["role"] == "owner", format!("{r:?}"));
    let got = game.call("ClubsComponent.getClubs", &Struct::new().with("CLID", crate::client::ints(&[id as i128]))).map_err(e)?;
    let club = got.body.list("CLST").and_then(|l| l.first()).and_then(|c| c.as_struct().cloned());
    let set = club.as_ref().and_then(|c| c.strukt("CLST").cloned());
    report.check("clubs: the game reads it as one of its own", set.as_ref().is_some_and(|s| s.str("NUQN") == Some("TST") && s.int("TMID") == Some(5) && s.str("CLMD").is_some_and(|m| m.len() == 880)),
        format!("{} {:?}", got.error, got.body));
    let r = act(mate, json!({"do": "ask", "club": id}));
    report.check("clubs: another player asks to join", r.0 == 200, format!("{r:?}"));
    let m = me.post("mine", json!({})).1;
    let message = m["requests"][0]["id"].clone();
    let r = act(me, json!({"do": "let_in", "message": message}));
    report.check("clubs: let in, both are its members", r.0 == 200 && r.1["club"]["roster"].as_array().map(Vec::len) == Some(2), format!("{m} {r:?}"));
    report.check("clubs: a member can't change it", act(mate, json!({"do": "settings", "about": "Mine now"})).0 == 409 && act(mate, json!({"do": "disband"})).0 == 409 && act(mate, json!({"do": "remove", "player": NAMES[0]})).0 == 409, "");
    let r = act(me, json!({"do": "promote", "player": NAMES[1]}));
    report.check("clubs: a member is made a manager", r.0 == 200, format!("{r:?}"));
    let r = act(me, json!({"do": "transfer", "player": NAMES[1]}));
    report.check("clubs: handed over", r.0 == 200 && mate.post("mine", json!({})).1["role"] == "owner", format!("{r:?}"));
    let r = act(me, json!({"do": "leave"}));
    report.check("clubs: left", r.0 == 200 && r.1["club"].is_null(), format!("{r:?}"));
    let found = get(&format!("{}/api/eashl/clubs/harness", me.site))?;
    report.check("clubs: found by its name", found["clubs"][0]["name"] == "Harness HC", found.to_string());
    Ok(())
}
