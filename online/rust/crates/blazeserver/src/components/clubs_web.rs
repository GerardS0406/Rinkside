//! EASHL clubs on the website, in the launcher and in the F1 menu (`GET /<id>/eashl/clubs/<search>` and `/eashl/club/<club>`,
//! `POST /<id>/eashl/club`; asked for by the match server's eashl_site.rs, which knows who is signed in). Every change goes through
//! the rules the game's own requests go through (clubs.rs), so a club made or left here is made or left in the game too.

use serde_json::{json, Value as Json};

use blaze_proto::types::{ClubAcceptanceFlags, ClubSettings, FindClubsRequest, MembershipStatus, MessageType, RequestorAcceptance};

use super::clubs;
use super::eashl_stats::Period;
use crate::db::clubs::{ClubMessageRow, ClubRow, Messages, MAX_GMS, MAX_MEMBERS};
use crate::log::log_warn;
use crate::net::dispatch::Fail;
use crate::state::Server;

const GM: MembershipStatus = MembershipStatus::CLUBS_GM;
const OWNER: MembershipStatus = MembershipStatus::CLUBS_OWNER;
const PETITION: MessageType = MessageType::CLUBS_PETITION;
const INVITATION: MessageType = MessageType::CLUBS_INVITATION;
const MOST_FOUND: usize = 40;
const MOST_DESCRIPTION: usize = 64;
/// Seattle and Vegas are 30 and 31.
const LAST_NHL_TEAM: u64 = 31;
/// The game's own rule for a club's name (its Create Club screen).
const NAME: std::ops::RangeInclusive<usize> = 5..=25;
/// The uniform the game sends with every new club that picked a team's (its club screens read one back).
const UNIFORM: &str = "dbhadgogaaaaaaaaaaaaeohcaeaeababadaaapapapcacacapmgfbjohohohcacacaohohohohohohcacacapmgfbjapapapcacacapmgfbjblblblojojojblblblapapapcacacaoh\
    ohohcacacacacacacacacacacacacacacacacacapmfpbkcacacacacacaohohohcacacapmgfbjohohohcacacaohohohohohohohohohohohohohohohcacacapmgfbjohohohcaca\
    caohohohohohohohohohohohohohohohcacacapmgfbjohohohcacacaohohohohohohohohohohohohohohohcacacapmgfbjohohohcacacapmgfbjohohohcacacaohohohodnomk\
    jjjnjncacacacacacaohohohohohohohohohjjjnjncacacaodnomkjjjnjncacacablblblojojojblblblodnomkohohohaaaaaacacacacacacacacacacacacacacacacacacaoh\
    ohohcacacacacacaohohohjjjnjncacacacacacaohohohohohohcacacacacacacacacaohohohjjjnjncacacaohohohcacacaohohohcacacacacacacacacaohohohjjjnjncaca\
    caohohohcacacaohohohohohohohohohohohohoioioicacacadjdpjnohohohjjjnjncacacacacacaohohohohohohaaaaaaaaaaajaaaaghaoegcdaaaaaaaaaaaaaaaaaaaaaaaa\
    aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

/// What the player is told: Ok, or why not (409).
pub type Told = Result<Json, String>;
type R<T> = Result<T, String>;

fn role(s: MembershipStatus) -> &'static str {
    if s == OWNER { "owner" } else if s == GM { "gm" } else { "member" }
}

/// How players get in: "open" (anyone), "ask" (the GMs answer), "invite" (only who they invite).
fn door(s: &ClubSettings) -> &'static str {
    if s.join_acceptance == RequestorAcceptance::CLUB_ACCEPT_ALL {
        "open"
    } else if s.petition_acceptance == RequestorAcceptance::CLUB_ACCEPT_NONE {
        "invite"
    } else {
        "ask"
    }
}

fn row(r: &ClubRow) -> Json {
    let s = &r.settings;
    json!({"id": r.id, "name": r.name, "abbr": s.non_unique_name, "team": s.team_id, "about": s.description, "region": s.region,
        "door": door(s), "password": s.has_password && s.password.as_deref().is_some_and(|p| !p.is_empty()),
        "members": r.members, "most": MAX_MEMBERS, "created": r.created, "last": r.last_game_time})
}

fn message(m: &ClubMessageRow) -> Json {
    json!({"id": m.id, "club": m.club_id, "club_name": m.club_name, "from": m.sender_name, "to": m.receiver_name, "at": m.time})
}

fn db_err(e: impl std::fmt::Display) -> String {
    e.to_string()
}

/// A club, its record and its members with their careers; None: no such club.
pub async fn club(srv: &Server, id: u32) -> R<Option<Json>> {
    let Some(db) = &srv.db else { return Ok(None) };
    let Some(c) = db.club(id).await.map_err(db_err)? else { return Ok(None) };
    let members = db.members(id).await.map_err(db_err)?;
    let (w, l, otl, _) = db.club_season(id).await.map_err(db_err)?.unwrap_or_default();
    // The boards' own numbers, kept a while there: a roster is up to 50 players.
    let (skaters, goalies) = (super::stats::board_players(srv, false, Period::All).await, super::stats::board_players(srv, true, Period::All).await);
    let mut j = row(&c);
    j["record"] = json!([w, l, otl]);
    if c.last_game_time > 0 {
        j["last_game"] = json!({"result": c.last_result, "against": c.last_oppo_name, "at": c.last_game_time});
    }
    j["roster"] = members.iter().map(|m| {
        let mut p = json!({"name": m.name, "role": role(m.status), "since": m.since, "online": srv.player_by_id(m.user_id).is_some()});
        if let Some(s) = skaters.iter().find(|s| s.id == m.user_id) {
            p["skater"] = json!({"gp": s.games, "g": s.goals, "a": s.assists, "pm": s.plus_minus, "rating": s.ratings[0]});
        }
        if let Some(g) = goalies.iter().find(|g| g.id == m.user_id) {
            p["goalie"] = json!({"gp": g.games, "w": g.wins, "l": g.losses, "otl": g.otl, "shots": g.shots_against, "saves": g.saves, "so": g.shutouts, "rating": g.ratings[0]});
        }
        p
    }).collect();
    Ok(Some(j))
}

/// Clubs whose name has `q` in it, the most members first.
pub async fn find(srv: &Server, q: &str) -> R<Json> {
    let Some(db) = &srv.db else { return Ok(json!({"clubs": []})) };
    let f = FindClubsRequest { name: Some(q.to_string()), clubs_order: blaze_proto::types::ClubsOrder(3), ..Default::default() };
    let found = db.find_clubs(&f).await.map_err(db_err)?;
    Ok(json!({"total": found.len(), "clubs": found.iter().take(MOST_FOUND).map(row).collect::<Vec<_>>()}))
}

/// The player's own: their club with what its GMs see, or the invitations and requests waiting.
pub async fn mine(srv: &Server, user: i64) -> R<Json> {
    let Some(db) = &srv.db else { return Ok(json!({"club": null})) };
    let list = |v: Vec<ClubMessageRow>| v.iter().map(message).collect::<Vec<_>>();
    let me = db.member_of(user).await.map_err(db_err)?;
    let Some(me) = me else {
        return Ok(json!({"club": null,
            "invitations": list(db.club_messages(Messages::ByReceiver(INVITATION, user)).await.map_err(db_err)?),
            "asked": list(db.club_messages(Messages::BySender(PETITION, user)).await.map_err(db_err)?)}));
    };
    let mut j = json!({"club": club(srv, me.club_id).await?, "role": role(me.status), "most_gms": MAX_GMS});
    if me.status.0 >= GM.0 {
        j["requests"] = list(db.club_messages(Messages::ByClub(PETITION, me.club_id)).await.map_err(db_err)?).into();
        j["invited"] = list(db.club_messages(Messages::ByClub(INVITATION, me.club_id)).await.map_err(db_err)?).into();
        if let Some(c) = db.club(me.club_id).await.map_err(db_err)? {
            j["set_password"] = json!(c.settings.password.filter(|_| c.settings.has_password).unwrap_or_default());
        }
    }
    Ok(j)
}

/// Why a change was refused, for the player.
fn why(f: Fail) -> String {
    use clubs::*;
    let Fail::Code(c) = f else { return BUSY.into() };
    match c {
        CLUBS_ERR_MAX_CLUBS => "That player is in a club already.",
        CLUBS_ERR_CLUB_NAME_IN_USE => "Another club has this name.",
        CLUBS_ERR_NO_PRIVILEGE => "Only the club's managers can do that.",
        CLUBS_ERR_INVALID_CLUB_ID => "That club is gone.",
        CLUBS_ERR_INVALID_CLUBNAME_SIZE => "A club name has 30 characters at most.",
        CLUBS_ERR_INVALID_CLUBNAME_EMPTY => "Give the club a name.",
        CLUBS_ERR_USER_NOT_MEMBER => "That player isn't in the club any more.",
        CLUBS_ERR_CANNOT_KICK_OWNER => "The owner can't be removed.",
        CLUBS_ERR_ALREADY_GM => "That player is a manager already.",
        CLUBS_ERR_CLUB_FULL => "The club is full.",
        CLUBS_ERR_TOO_MANY_GMS => "The club has as many managers as it can have.",
        CLUBS_ERR_INVITATION_ALREADY_SENT => "That player has an invitation from your club already.",
        CLUBS_ERR_ALREADY_MEMBER => "That player is in the club already.",
        CLUBS_ERR_PETITION_DISABLED => "This club takes players by invitation only.",
        CLUBS_ERR_PETITION_ALREADY_SENT => "You've asked this club already.",
        CLUBS_ERR_JOIN_DISABLED => "This club answers requests. Ask to join it.",
        CLUBS_ERR_WRONG_PASSWORD => "That isn't the club's password.",
        CLUBS_ERR_INVALID_ARGUMENT => "That's been answered already.",
        _ => BUSY,
    }.into()
}

const BUSY: &str = "The clubs are busy. Try again.";

/// The club settings of a form over `s`: what it leaves out stays as it is. Err: what's wrong with it.
fn filled(mut s: ClubSettings, j: &Json) -> Result<ClubSettings, String> {
    if let Some(a) = j["abbr"].as_str() {
        let a = a.trim().to_ascii_uppercase();
        if !(1..=3).contains(&a.len()) || !a.chars().all(|c| c.is_ascii_alphanumeric()) {
            return Err("The abbreviation is 1 to 3 letters or numbers.".into());
        }
        s.non_unique_name = Some(a);
    }
    if let Some(t) = j["team"].as_u64() {
        // A club made in the game may wear another league's: that one can stay.
        if t > LAST_NHL_TEAM && t != s.team_id as u64 {
            return Err("Pick the club's uniform.".into());
        }
        s.team_id = t as u32;
    }
    if let Some(r) = j["region"].as_u64() {
        if r as usize > super::stats::REGION_NAMES.len() {
            return Err("Pick the club's region.".into());
        }
        s.region = r as u32;
    }
    if let Some(d) = j["about"].as_str() {
        let d = d.split_whitespace().collect::<Vec<_>>().join(" ");
        if d.chars().count() > MOST_DESCRIPTION {
            return Err(format!("The description has {MOST_DESCRIPTION} characters at most."));
        }
        s.description = Some(d);
    }
    if let Some(d) = j["door"].as_str() {
        let (join, ask) = match d {
            "open" => (RequestorAcceptance::CLUB_ACCEPT_ALL, RequestorAcceptance::CLUB_ACCEPT_ALL),
            "ask" => (RequestorAcceptance::CLUB_ACCEPT_NONE, RequestorAcceptance::CLUB_ACCEPT_ALL),
            "invite" => (RequestorAcceptance::CLUB_ACCEPT_NONE, RequestorAcceptance::CLUB_ACCEPT_NONE),
            _ => return Err("Pick who can join.".into()),
        };
        (s.join_acceptance, s.petition_acceptance) = (join, ask);
    }
    Ok(s)
}

/// A change `j["do"]` to the player's clubs. The answer is `mine` after it.
pub async fn act(srv: &Server, user: i64, my_name: &str, j: &Json) -> R<Told> {
    let Some(db) = &srv.db else { return Ok(Err(BUSY.into())) };
    let what = j["do"].as_str().unwrap_or("");
    let int = |k: &str| j[k].as_u64().and_then(|v| u32::try_from(v).ok()).unwrap_or(0);
    let club = int("club");
    let mine = db.member_of(user).await.map_err(db_err)?;
    let my_club = mine.as_ref().map_or(0, |m| m.club_id);
    // A member is named, not numbered: the page never sees player ids.
    let other = match j["player"].as_str() {
        Some(n) if what == "invite" => match db.known_user_by_name(n.trim()).await.map_err(db_err)? {
            Some(id) => match db.known_user(id).await.map_err(db_err)? {
                Some((_, name)) => Some((id, name)),
                None => None,
            },
            None => return Ok(Err("Nobody on RinkSide has that name.".into())),
        },
        Some(n) => db.members(my_club).await.map_err(db_err)?.into_iter().find(|m| m.name.eq_ignore_ascii_case(n)).map(|m| (m.user_id, m.name)),
        None => None,
    };
    let them = || other.as_ref().map(|o| o.0).ok_or(Fail::Code(clubs::CLUBS_ERR_USER_NOT_MEMBER));
    let done = match what {
        "create" => {
            // As the game's Create Club screen: these are asked for, the rest is what it sends by itself.
            let name = j["name"].as_str().unwrap_or("").trim();
            if !NAME.contains(&name.chars().count()) {
                return Ok(Err(format!("A club's name has {} to {} characters.", NAME.start(), NAME.end())));
            }
            if ["abbr", "team", "region", "door"].iter().any(|k| j[k].is_null()) || j["region"].as_u64() == Some(0) {
                return Ok(Err("Pick an abbreviation, a uniform, a region and who can join.".into()));
            }
            let new = ClubSettings { acceptance_flags: ClubAcceptanceFlags(1), language: Some("en".into()), meta_data: Some(UNIFORM.into()),
                skip_password_check_acceptance: RequestorAcceptance::CLUB_ACCEPT_ALL, season_level: 1, ..ClubSettings::default() };
            let s = match filled(new, j) {
                Ok(s) => s,
                Err(e) => return Ok(Err(e)),
            };
            clubs::create(srv, user, my_name, name, &s, &[]).await.map(|_| ())
        }
        "settings" => {
            if mine.as_ref().is_none_or(|m| m.status.0 < GM.0) {
                return Ok(Err(why(Fail::Code(clubs::CLUBS_ERR_NO_PRIVILEGE))));
            }
            let Some(c) = db.club(my_club).await.map_err(db_err)? else { return Ok(Err(why(Fail::Code(clubs::CLUBS_ERR_INVALID_CLUB_ID)))) };
            match filled(c.settings, j) {
                Ok(s) => db.update_club_settings(my_club, &s, None).await.map_err(db_err)?,
                Err(e) => return Ok(Err(e)),
            }
            Ok(())
        }
        "join" => clubs::join(srv, user, my_name, club, j["password"].as_str()).await,
        "ask" => clubs::petition(srv, user, my_name, club, j["password"].as_str()).await,
        "withdraw" => clubs::withdraw_petition(srv, user, int("message")).await,
        "accept" | "decline" => clubs::answer_invitation(srv, user, my_name, int("message"), what == "accept").await,
        "let_in" | "turn_away" => clubs::answer_petition(srv, user, int("message"), what == "let_in").await,
        "invite" => match &other {
            Some((id, name)) => clubs::invite(srv, user, my_name, my_club, *id, name).await,
            None => return Ok(Err("Nobody on RinkSide has that name.".into())),
        },
        "uninvite" => clubs::withdraw_invitation(srv, user, int("message")).await,
        "leave" => clubs::remove(srv, user, my_club, user).await,
        "remove" => match them() {
            // Leaving has its own button and its own question.
            Ok(id) if id == user => return Ok(Err("Leave the club instead.".into())),
            Ok(id) => clubs::remove(srv, user, my_club, id).await,
            Err(e) => Err(e),
        },
        "promote" => match them() { Ok(id) => clubs::promote(srv, user, my_club, id).await, Err(e) => Err(e) },
        "demote" => match them() { Ok(id) => clubs::demote(srv, user, my_club, id).await, Err(e) => Err(e) },
        "transfer" => match them() { Ok(id) => clubs::transfer(srv, user, my_club, id, GM).await, Err(e) => Err(e) },
        "disband" => clubs::disband(srv, user, my_club).await,
        _ => return Ok(Err("This version doesn't know that.".into())),
    };
    match done {
        Ok(()) => Ok(Ok(self::mine(srv, user).await?)),
        Err(f) => {
            if let Fail::Close(e) = &f {
                log_warn!("Clubs", "website {what}: {e}");
            }
            // For the player themself the same error reads another way.
            Ok(Err(match f {
                Fail::Code(clubs::CLUBS_ERR_MAX_CLUBS) if !["let_in", "invite"].contains(&what) => "You're in a club already. Leave it first.".into(),
                f => why(f),
            }))
        }
    }
}
