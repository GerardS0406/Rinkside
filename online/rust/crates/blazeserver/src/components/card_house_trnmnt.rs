//! CardHouse's HUT tournaments (Play Game > Tournaments, the trophy room): the trnmnt* commands.
//! NHL Legacy's client asks for these, not the older tournamentList (901). Layouts come from the
//! game's TDF member tables (documentation/servers/zamboni-hut.md, "Tournaments").

use blaze_proto::tdf::{List, Value, T_STRUCT};
use blaze_proto::Struct;

use blaze_proto::types::SaveTournamentType;
use serde_json::{json, Value as Json};

use crate::hut::{Hut, R};
use crate::log::log_info;
use crate::net::dispatch::Answer;

fn list(items: Vec<Struct>) -> Value {
    Value::List(List { elem: T_STRUCT, items: items.into_iter().map(Value::Struct).collect() })
}

/// The trnmnt* command `command`, or None when it is not one of them.
pub async fn dispatch(hut: &Hut, user: i64, command: u16, req: &Struct) -> Option<Answer> {
    if (905..=916).contains(&command) {
        log_info!("CardHouseComponent", "trnmnt command {command} from {user}: {}", show(req));
    }
    let r = match command {
        // trnmntCategories (Blaze::CardHouse::TrnmntCategoriesRequest {UID}):
        // TrnmntCategoriesResponse {TCTS: [TrnmtCategory {ID, NAME, DESC, TID}]}.
        913 => Struct::new().with("TCTS", list(vec![
            Struct::new().with("ID", 1).with("NAME", CATEGORY_NAME).with("DESC", CATEGORY_DESC).with("TID", 0),
        ])),
        // trnmntsList (TrnmntsListRequest {NUMT page size, PAGE, TRDT, TYPE category id, UID}):
        // TrnmntsListResponse {TNLT: [TrnmtsInfo], TTAL total}.
        906 => {
            let won = match trophies(hut, user).await { Ok(w) => w, Err(e) => return Some(Err(super::card_house::fail(906, e))) };
            let page = req.int("PAGE").unwrap_or(0).max(0) as usize;
            let size = req.int("NUMT").unwrap_or(8).clamp(1, 50) as usize;
            let all = &hut.files.tournaments;
            let items = all.iter().skip(page * size).take(size).map(|t| {
                let i = &t.info;
                Struct::new()
                    .with("TID", i.tournament_id)
                    .with("TNME", name(i.tournament_id))
                    .with("TYPE", 1)
                    .with("PRZE", i.prize)
                    .with("PRPK", 0)
                    .with("ASET", i.ai_group.0)
                    .with("DFLT", i.difficulty)
                    .with("TGT", 1)
                    .with("NGMS", 4)
                    .with("PLEN", 4)
                    .with("LOCK", (won.len() as i32) < i.trophies_required_to_enter)
                    .with("TWON", won.contains(&i.trophy_card_db_id))
                    .with("DTST", crate::hut::now() as u32)
                    .with("PRGS", 0u8)
                    .with("TIMG", "")
                    .with("TPRS", list(vec![]))
                    .with("TBNS", bonuses(i.tournament_id))
            }).collect();
            Struct::new().with("TNLT", list(items)).with("TTAL", all.len() as i32)
        }
        // trnmntEnter (TrnmntEnterRequest {TID, TMID, UID}): TrnmntEnterResponse {TNGL: the run's
        // games, TPGS: games played}.
        914 => {
            let tid = req.int("TID").unwrap_or(0) as i32;
            if !hut.files.tournaments.iter().any(|t| t.info.tournament_id == tid) {
                return Some(Err(crate::net::dispatch::Fail::Code(crate::hut::ERR_UNKNOWN)));
            }
            match enter(hut, user, tid).await {
                Ok(run) => enter_response(&run),
                Err(e) => return Some(Err(super::card_house::fail(914, e))),
            }
        }
        // trnmntEligibility (TrnmntEligibilityRequest {TID, UID}): TrnmntEligibilityResponse
        // {ELBL, TID}. A tournament asks for as many cups won (distinct trophies) as its
        // TrophiesRequiredToEnter.
        908 => {
            let tid = req.int("TID").unwrap_or(0) as i32;
            let Some(t) = hut.files.tournaments.iter().find(|t| t.info.tournament_id == tid) else {
                return Some(Err(crate::net::dispatch::Fail::Code(crate::hut::ERR_UNKNOWN)));
            };
            let won = match trophies(hut, user).await { Ok(w) => w, Err(e) => return Some(Err(super::card_house::fail(908, e))) };
            let eligible = won.len() as i32 >= t.info.trophies_required_to_enter;
            // Play Next Match checks before it matchmakes: the next game started is this one's.
            if eligible {
                hut.clubs.lock().unwrap().entry(user).or_default().trn_checked = Some((tid, crate::hut::now()));
            }
            Struct::new().with("ELBL", eligible).with("TID", tid)
        }
        _ => return None,
    };
    Some(Ok(r))
}

fn show(s: &Struct) -> String {
    s.fields.iter().map(|(t, v)| format!("{}={}", blaze_proto::tag_name(*t), match v {
        Value::Struct(x) => format!("{{{}}}", show(x)),
        Value::List(l) => format!("[{}]", l.items.iter().map(|i| match i { Value::Struct(x) => show(x), o => format!("{o:?}") }).collect::<Vec<_>>().join("; ")),
        o => format!("{o:?}"),
    })).collect::<Vec<_>>().join(" ")
}

/// The server's record of a club's tournament run, kept in hut_tournaments as tournament_type
/// RUN_ROW (the client's own save data uses 0 and 1): JSON {tid, fx: the bracket's 15 fixtures
/// [{a, b, sa, sb, done, ot}]}. A team is an NHL team id (TEAMS), USER the club; -1 is not known yet.
/// Fixtures 0-7 are the first round, 8-11 the second, 12-13 the semi-finals, 14 the final (the
/// winners of 2k and 2k+1 meet in 8 + k, and so on); the club plays in fixture 0's side A.
const RUN_ROW: SaveTournamentType = SaveTournamentType(10);
pub const USER: i64 = -2;
const FIXTURES: usize = 15;
/// A fixture side's USRA/USRB: the game marks the side whose id is its own HUT user id, which is
/// 0 (every request's UID is 0: login never gives it one); a CPU team gets one no club has.
const CLIENT_USER: i64 = 0;
const CPU_USER: i64 = -1;

/// The tournaments' names (tournaments.yml has none), by TournamentId 1-12; the one category.
const NAMES: [&str; 12] = [
    "Rookie Cup", "Prospects Cup", "Minor League Cup", "Junior Cup", "College Cup", "Regional Cup",
    "Conference Cup", "Division Cup", "Showcase Cup", "Champions Cup", "Legends Cup", "Ultimate Cup",
];
const CATEGORY_NAME: &str = "HUT Cups";
const CATEGORY_DESC: &str = "Win four online games in a row to take the cup.";

fn name(tid: i32) -> String {
    usize::try_from(tid - 1).ok().and_then(|i| NAMES.get(i)).map_or_else(|| format!("Cup {tid}"), |n| n.to_string())
}

const TEAMS: [(&str, &str); 32] = [
    ("Anaheim", "ANA"), ("Winnipeg", "WPG"), ("Boston", "BOS"), ("Buffalo", "BUF"), ("Calgary", "CGY"),
    ("Carolina", "CAR"), ("Chicago", "CHI"), ("Colorado", "COL"), ("Columbus", "CBJ"), ("Dallas", "DAL"),
    ("Detroit", "DET"), ("Edmonton", "EDM"), ("Florida", "FLA"), ("Los Angeles", "LAK"), ("Minnesota", "MIN"),
    ("Montreal", "MTL"), ("Nashville", "NSH"), ("New Jersey", "NJD"), ("NY Islanders", "NYI"), ("NY Rangers", "NYR"),
    ("Ottawa", "OTT"), ("Philadelphia", "PHI"), ("Utah", "UTA"), ("Pittsburgh", "PIT"), ("St. Louis", "STL"),
    ("San Jose", "SJS"), ("Tampa Bay", "TBL"), ("Toronto", "TOR"), ("Vancouver", "VAN"), ("Washington", "WSH"),
    ("Seattle", "SEA"), ("Vegas", "VGK"),
];

struct Rng(u64);
impl Rng {
    fn next(&mut self, n: u64) -> u64 {
        self.0 = self.0.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
        (self.0 >> 33) % n.max(1)
    }
}

pub async fn load_run(hut: &Hut, user: i64) -> R<Option<Json>> {
    let b = hut.load_tournament(user, RUN_ROW).await?;
    Ok(serde_json::from_slice::<Json>(&b).ok().filter(|j| j["tid"].as_i64().is_some() && j["fx"].as_array().map(|a| a.len()) == Some(FIXTURES)))
}

pub async fn save_run(hut: &Hut, user: i64, run: &Json) -> R<()> {
    hut.save_tournament(user, RUN_ROW, run.to_string().as_bytes()).await
}

fn fixture(a: i64, b: i64) -> Json {
    json!({"a": a, "b": b, "sa": 0, "sb": 0, "done": false, "ot": false})
}

/// The club's run in tournament `tid`: the one under way, or a new one (15 NHL teams drawn from
/// the time, so a new run meets other teams).
async fn enter(hut: &Hut, user: i64, tid: i32) -> R<Json> {
    if let Some(run) = load_run(hut, user).await? {
        if run["tid"].as_i64() == Some(tid as i64) && !finished(&run) {
            return Ok(run);
        }
    }
    let mut rng = Rng((crate::hut::now() as u64) ^ (user as u64).rotate_left(17) ^ tid as u64);
    let mut teams: Vec<i64> = (0..TEAMS.len() as i64).collect();
    for i in (1..teams.len()).rev() {
        teams.swap(i, rng.next(i as u64 + 1) as usize);
    }
    let mut entrants = vec![USER];
    entrants.extend(teams.into_iter().take(FIXTURES));
    let fx: Vec<Json> = (0..FIXTURES).map(|i| if i < 8 { fixture(entrants[2 * i], entrants[2 * i + 1]) } else { fixture(-1, -1) }).collect();
    let run = json!({"tid": tid, "fx": fx});
    save_run(hut, user, &run).await?;
    Ok(run)
}

/// The club's fixture still to play, or None once it is out or has won the final.
pub fn user_fixture(run: &Json) -> Option<usize> {
    let fx = run["fx"].as_array()?;
    fx.iter().position(|f| (f["a"] == USER || f["b"] == USER) && f["done"] == false)
}

pub fn finished(run: &Json) -> bool {
    user_fixture(run).is_none()
}

/// The stage (0-3) of fixture `i`.
pub fn stage(i: usize) -> usize {
    match i { 0..=7 => 0, 8..=11 => 1, 12 | 13 => 2, _ => 3 }
}

/// Fixture `i`'s winners' next fixture and side.
fn next_of(i: usize) -> Option<(usize, &'static str)> {
    let (base, first) = match stage(i) { 0 => (8, 0), 1 => (12, 8), 2 => (14, 12), _ => return None };
    let k = i - first;
    Some((base + k / 2, if k % 2 == 0 { "a" } else { "b" }))
}

fn games(run: &Json) -> Vec<Struct> {
    let tid = run["tid"].as_i64().unwrap_or(0);
    let fx = run["fx"].as_array().cloned().unwrap_or_default();
    fx.iter().enumerate().map(|(i, f)| {
        let side = |k: &str| {
            let t = f[k].as_i64().unwrap_or(-1);
            let (name, abbr) = if t >= 0 { TEAMS[t as usize % TEAMS.len()] } else { ("", "") };
            (if t >= 0 { t } else if t == USER { 0 } else { -1 }, name, abbr, if t == USER { CLIENT_USER } else { CPU_USER })
        };
        let (ta, na, aa, ua) = side("a");
        let (tb, nb, ab, ub) = side("b");
        Struct::new()
            .with("ID", i as i32)
            .with("TID", tid)
            .with("TEMA", ta as u32)
            .with("TMNA", na)
            .with("TMAA", aa)
            .with("USRA", ua)
            .with("SCRA", f["sa"].as_u64().unwrap_or(0) as u16)
            .with("TEMB", tb as u32)
            .with("TMNB", nb)
            .with("TMAB", ab)
            .with("USRB", ub)
            .with("SCRB", f["sb"].as_u64().unwrap_or(0) as u16)
            .with("TMPL", f["done"] == true)
            .with("OT", f["ot"] == true)
            .with("DISC", false)
            .with("QUIT", false)
            .with("TGTM", 0)
    }).collect()
}

fn enter_response(run: &Json) -> Struct {
    let at = user_fixture(run).map(stage).unwrap_or(4);
    Struct::new().with("TNGL", list(games(run))).with("TPGS", at as i32)
}

/// The trophy card db ids (tournaments.yml TrophyCardDbId) the club has won.
async fn trophies(hut: &Hut, user: i64) -> R<Vec<i32>> {
    let ids: Vec<i32> = hut.files.tournaments.iter().map(|t| t.info.trophy_card_db_id).collect();
    let (Some(&lo), Some(&hi)) = (ids.iter().min(), ids.iter().max()) else { return Ok(vec![]) };
    Ok(hut.owned_db_ids(user, lo, hi).await?.into_iter().filter(|d| ids.contains(d)).collect())
}

/// Each round's multiplier, %, of a game's awards (TBNS, sent per mille, the bracket's "Round Multiplier": the
/// client adds it to its Game Awards as "Tournament Bonus"; playGame's cap allows it).
pub const ROUND_BONUS: [i32; 4] = [100, 110, 125, 150];

fn bonuses(tid: i32) -> Value {
    list(ROUND_BONUS.iter().enumerate().map(|(i, b)| {
        Struct::new().with("ID", i as i32 + 1).with("TID", tid).with("BNUS", (*b * 10) as u16).with("NMGM", i as u16 + 1)
    }).collect())
}

/// A tournament game's end as the bracket takes it.
pub struct Recorded {
    /// The stage the game was in (0 the first round, 3 the final).
    pub stage: usize,
    /// The final won: the cup.
    pub cup: bool,
}

/// The club's game in tournament `tid` ended (won or not): its fixture is played, the stage's
/// other fixtures are played out (random scores) and the winners move on. None when the club has
/// no run of `tid` under way.
pub async fn record(hut: &Hut, user: i64, tid: i32, won: bool) -> R<Option<Recorded>> {
    let Some(mut run) = load_run(hut, user).await? else { return Ok(None) };
    if run["tid"].as_i64() != Some(tid as i64) {
        return Ok(None);
    }
    let Some(at) = user_fixture(&run) else { return Ok(None) };
    let stage = stage(at);
    let mut rng = Rng((crate::hut::now() as u64) ^ (user as u64).rotate_left(29) ^ at as u64);
    let fx = run["fx"].as_array_mut().expect("load_run checks fx");
    {
        let f = &mut fx[at];
        let user_a = f["a"] == USER;
        // The game report's goals when they agree with the result, else a made-up score.
        let (gf, ga) = crate::hut::seasons::take_goals(user)
            .filter(|&(gf, ga)| (gf > ga) == won && gf != ga)
            .map(|(gf, ga)| (gf as i64, ga as i64))
            .unwrap_or_else(|| { let w = 1 + rng.next(4) as i64; if won { (w, 0) } else { (0, w) } });
        let (sa, sb) = if user_a { (gf, ga) } else { (ga, gf) };
        f["sa"] = json!(sa);
        f["sb"] = json!(sb);
        f["done"] = json!(true);
    }
    let first = [0, 8, 12, 14][stage];
    let count = [8, 4, 2, 1][stage];
    for i in first..first + count {
        if i != at && fx[i]["done"] == false && fx[i]["a"].as_i64().unwrap_or(-1) >= 0 && fx[i]["b"].as_i64().unwrap_or(-1) >= 0 {
            let w = 1 + rng.next(5) as i64;
            let l = rng.next(w as u64) as i64;
            let a_wins = rng.next(2) == 0;
            fx[i]["sa"] = json!(if a_wins { w } else { l });
            fx[i]["sb"] = json!(if a_wins { l } else { w });
            fx[i]["ot"] = json!(w - l == 1 && rng.next(4) == 0);
            fx[i]["done"] = json!(true);
        }
    }
    for i in first..first + count {
        if let Some((next, side)) = next_of(i) {
            let f = &fx[i];
            let winner = if f["sa"].as_i64() > f["sb"].as_i64() { f["a"].clone() } else { f["b"].clone() };
            fx[next][side] = winner;
        }
    }
    save_run(hut, user, &run).await?;
    Ok(Some(Recorded { stage, cup: won && stage == 3 }))
}
