//! The mailbox and what hangs on it: whose delete removes what, ids, offers, claims and who may do them (docs 1.14,
//! 1.15). How it can go wrong:
//! - one member's Decline or Delete takes a mail away from everyone who sees it;
//! - a mail or member id is used again, and an old accept or offer lands on the new one;
//! - a trade nobody holds any more is accepted; one that takes from a GM goes through without him;
//! - a GM trades, claims or signs in another's name, or accepts for a team that is not his;
//! - an offer sheet, or a CPU team's offer, never reaches the GM it is for;
//! - a player the advance removes (he retired) is still in a waiver, a trade or an offer sheet: the game asks for him
//!   and fails the whole advance, every time, so the league never gets past the season's end;
//! - the vote on a new commissioner: one GM takes the league alone, one vote counts twice, GMs who stopped playing hold
//!   it up, a commissioner who came back is voted out, or a vote that failed stays in the mailbox;
//! - an approve sent twice makes the commissioner a GM; a league without its commissioner can never advance.

use super::gmc::{arr, int, template, Gm, P};
use super::gmc_trades::{league, offer, League};
use crate::check::{Check, Ctx};
use crate::{ensure, eq};
use crate::util::R;
use serde_json::{json, Value};

pub fn checks() -> Vec<Check> {
    vec![
        Check { name: "gmc.mail_deleted_by_one", run: deleted_by_one, covers: &[] },
        Check { name: "gmc.mail_ids_once", run: ids_once, covers: &[] },
        Check { name: "gmc.trade_must_be_held", run: must_be_held, covers: &[] },
        Check { name: "gmc.trade_cpu_routes", run: cpu_routes, covers: &[] },
        Check { name: "gmc.trade_own_team_only", run: own_team_only, covers: &[] },
        Check { name: "gmc.offer_sheet", run: offer_sheet, covers: &[] },
        Check { name: "gmc.mail_of_removed_player", run: removed_player, covers: &[] },
        Check { name: "gmc.contract_offers", run: contract_offers, covers: &[] },
        Check { name: "gmc.approve_twice", run: approve_twice, covers: &[] },
        Check { name: "gmc.replace_commissioner", run: replace_commissioner, covers: &[] },
        Check { name: "gmc.replace_commissioner_vote_ends", run: vote_ends, covers: &[] },
        Check { name: "gmc.last_member_leaves", run: last_leaves, covers: &[] },
    ]
}

pub const NOT_BLACK_BOX: &[(&str, &str)] = &[];

fn swap(a: i64, pa: i64, b: i64, pb: i64) -> Value {
    json!([{"teamid": a, "playerid": pa, "itemType": 1}, {"teamid": b, "playerid": pb, "itemType": 1}])
}

fn deleted_by_one(c: &Ctx) -> R {
    let s = league(c)?;
    let (g, l) = (&s.g, s.l);
    let waiver = json!({"mailBoxItemId": -1, "mailBoxItemType": "", "locString": "TXT_UNICORN_WAIVER", "senderId": -1, "recipientId": 1,
        "status": "", "metaData": "[{\"teamid\":0,\"playerid\":1}]"});
    let id = int(&g.lg(&s.u7, l, "waiver/add?endoftick=true", Some(waiver))?["mailBoxItemId"]);
    g.lg(&s.u9, l, &format!("mailboxitem/{id}/delete"), None)?;
    eq!((s.listed(&s.u9, "waiver_request")?, s.listed(&s.u8, "waiver_request")?), (vec![], vec![id]));
    g.lg(&s.u8, l, &format!("waiver/{id}/accept"), None)?;
    // The commissioner's Decline hides it from him, not from his advance, whose game deletes it.
    g.lg(&s.u7, l, &format!("mailboxitem/{id}/delete"), None)?;
    eq!(s.listed(&s.u7, "waiver_request")?, Vec::<i64>::new());
    g.lg(&s.u7, l, "tickprocessing/start", None)?;
    eq!(s.listed(&s.u7, "waiver_request")?, vec![id]);
    g.lg(&s.u7, l, &format!("mailboxitem/{id}/delete"), None)?;
    g.lg(&s.u7, l, "tickprocessing/end", None)?;
    eq!(s.listed(&s.u8, "waiver_request")?, Vec::<i64>::new());

    // Member mail: to one member it is his (and its sender's); to the league, each deletes his own.
    let mail = |to: i64| json!({"mailBoxItem": [{"mailBoxItemId": -1, "mailBoxItemType": "member_mail", "senderId": s.m9 + 1,
        "recipientId": to, "status": "unread", "metaData": "hi"}]});
    g.lg(&s.u8, l, "mailboxitem/add", Some(mail(s.m9)))?;
    let id = s.listed(&s.u9, "member_mail")?[0];
    eq!(s.listed(&s.u7, "member_mail")?, Vec::<i64>::new(), "private");
    eq!(s.status(&s.u7, &format!("mailboxitem/{id}/delete"))?, 403, "not his mail");
    g.lg(&s.u8, l, "mailboxitem/add", Some(mail(-1)))?;
    let all = s.listed(&s.u7, "member_mail")?[0];
    for p in [&s.u7, &s.u8] {
        g.lg(p, l, &format!("mailboxitem/{all}/delete"), None)?;
    }
    eq!(s.listed(&s.u9, "member_mail")?, vec![id, all]);
    g.lg(&s.u9, l, &format!("mailboxitem/{all}/delete"), None)?;
    eq!(g.count("SELECT COUNT(*) FROM gmc_mail_hidden WHERE league = ?", l)?, 0, "gone once everyone deleted it");
    Ok(())
}

fn ids_once(c: &Ctx) -> R {
    let s = league(c)?;
    let (g, l) = (&s.g, s.l);
    let a = int(&g.lg(&s.u8, l, "trades/add", Some(offer(s.m9, swap(2, 20, 1, 10))))?["mailBoxItemId"]);
    g.lg(&s.u8, l, &format!("mailboxitem/{a}/delete"), None)?;
    g.db()?.execute("DELETE FROM gmc_counters WHERE league = ?", [l])?; // a league from before the counters
    let x = int(&g.lg(&s.u8, l, "trades/add", Some(offer(s.m9, swap(2, 21, 1, 10))))?["mailBoxItemId"]);
    g.db()?.execute("DELETE FROM gmc_counters WHERE league = ?", [l])?;
    g.lg(&s.u8, l, &format!("mailboxitem/{x}/delete"), None)?;
    let b = int(&g.lg(&s.u8, l, "trades/add", Some(offer(s.m9, swap(2, 21, 1, 11))))?["mailBoxItemId"]);
    eq!(b, x + 1);
    eq!(s.status(&s.u9, &format!("trades/{x}/accept"))?, 404);
    eq!(s.listed(&s.u9, "trade_request")?, vec![b]);
    // The GM of team 1 leaves; the next member is someone else, and gets none of his mail.
    g.lg(&s.u9, l, &format!("member/{}/delete", s.m9), None)?;
    eq!(g.docs(l, "mailBoxItem")?.values().filter(|m| m["mailBoxItemType"] == json!("trade_request")).count(), 0);
    let u6 = g.user("user_6")?;
    let m6 = int(&g.join(&s.u7, &u6, l, 1)?["id"]);
    eq!(m6, s.m9 + 2);
    eq!(int(&g.lg(&u6, l, "mailboxitem/list?count=true", None)?["number"]), 0);
    Ok(())
}

fn must_be_held(c: &Ctx) -> R {
    let s = league(c)?;
    let (g, l) = (&s.g, s.l);
    let copy = |items: &Value| Some(json!({"mailBoxItem": [{"mailBoxItemId": -1, "mailBoxItemType": "trade_gm_accept", "senderId": s.m9,
        "recipientId": -1, "status": "unread", "metaData": items.to_string()}]}));
    let items = swap(2, 20, 1, 10);
    let id = int(&g.lg(&s.u8, l, "trades/add", Some(offer(s.m9, items.clone())))?["mailBoxItemId"]);
    g.lg(&s.u8, l, &format!("mailboxitem/{id}/delete"), None)?;
    eq!(s.status(&s.u9, &format!("trades/{id}/accept"))?, 404, "withdrawn");
    g.lg(&s.u9, l, "mailboxitem/add", copy(&items))?;
    eq!(s.listed(&s.u7, "trade_gm_accept")?, Vec::<i64>::new(), "nor by his game's own copy");
    // The copy alone accepts an offer he holds; not one another GM holds.
    let items = swap(2, 21, 1, 11);
    let id = int(&g.lg(&s.u8, l, "trades/add", Some(offer(s.m9, items.clone())))?["mailBoxItemId"]);
    g.lg(&s.u8, l, "mailboxitem/add", copy(&items))?;
    eq!(s.listed(&s.u7, "trade_gm_accept")?, Vec::<i64>::new());
    g.lg(&s.u9, l, "mailboxitem/add", copy(&items))?;
    eq!(s.listed(&s.u7, "trade_gm_accept")?, vec![id]);
    // Turned down, it stays down.
    g.lg(&s.u7, l, &format!("mailboxitem/{id}/delete"), None)?;
    eq!(s.status(&s.u9, &format!("trades/{id}/accept"))?, 404);
    Ok(())
}

fn cpu_routes(c: &Ctx) -> R {
    let s = league(c)?;
    let (g, l) = (&s.g, s.l);
    let to_cpu = |items: Value| Some(offer(-1, items));
    // Another GM's player in a "CPU" trade: he is asked.
    let v = g.lg(&s.u8, l, "trades/cpu/add", to_cpu(swap(2, 20, 1, 10)))?;
    eq!((v["mailBoxItemType"].clone(), int(&v["recipientId"])), (json!("trade_request"), s.m9));
    eq!(s.listed(&s.u9, "trade_request")?, vec![int(&v["mailBoxItemId"])]);
    eq!(g.lg_status(&s.u8, l, "trades/cpu/add", to_cpu(swap(0, 1, 1, 10)))?.0, 403, "two other teams");
    eq!(g.lg(&s.u8, l, "trades/cpu/add", to_cpu(swap(2, 20, 3, 30)))?["mailBoxItemType"], json!("trade_gm_accept"));
    // The advance's own: sender and recipient are teams there.
    g.lg(&s.u7, l, "tickprocessing/start", None)?;
    let cpu = |to: i64, items: Value| Some(json!({"mailBoxItemId": -1, "mailBoxItemType": "", "locString": "TXT_UNICORN_TRADE",
        "senderId": 3, "recipientId": to, "status": "", "metaData": items.to_string()}));
    let first = g.lg(&s.u7, l, "trades/cpu/user/add", cpu(1, swap(3, 30, 1, 10)))?;
    eq!((first["mailBoxItemType"].clone(), int(&first["senderId"]), int(&first["recipientId"])), (json!("trade_request"), -2, s.m9));
    eq!(g.lg_status(&s.u8, l, "trades/cpu/cpu/add", cpu(5, swap(1, 10, 5, 50)))?.0, 403, "the advance's own route");
    let second = int(&g.lg(&s.u7, l, "trades/cpu/user/add", cpu(1, swap(3, 31, 1, 11)))?["mailBoxItemId"]);
    let between = g.lg(&s.u7, l, "trades/cpu/cpu/add", cpu(5, swap(3, 30, 5, 50)))?;
    eq!((between["mailBoxItemType"].clone(), int(&between["senderId"])), (json!("trade_gm_accept"), -2));
    g.lg(&s.u7, l, "tickprocessing/end", None)?;
    eq!(s.listed(&s.u9, "trade_request")?, vec![int(&v["mailBoxItemId"]), second], "a CPU team's newer offer replaces its last");
    eq!(s.listed(&s.u8, "trade_request")?, Vec::<i64>::new());
    eq!(s.status(&s.u8, &format!("trades/{second}/accept"))?, 403);
    eq!(s.status(&s.u9, &format!("trades/{second}/accept"))?, 200);
    Ok(())
}

/// `u8` runs team 2, `u9` team 1, `u7` team 0.
fn own_team_only(c: &Ctx) -> R {
    let s = league(c)?;
    let (g, l, m8) = (&s.g, s.l, s.m9 + 1);
    let add = |route: &str, from: i64, to: i64, items: Value| -> R<(u16, Value)> {
        let mut o = offer(to, items);
        o["senderId"] = json!(from);
        g.lg_status(&s.u8, l, route, Some(o))
    };
    eq!(add("trades/add", -1, s.m9, swap(0, 1, 1, 10))?.0, 403, "between two other teams");
    eq!(add("trades/add", -1, s.m9, json!([{"teamid": 2, "playerid": 20}, {"teamid": 1, "playerid": 10}, {"teamid": 0, "playerid": 1}]))?.0, 403);
    eq!(add("trades/add", -1, s.m9, json!([{"teamid": 2, "playerid": 20}, {"teamid": "1", "playerid": 10}]))?.0, 403, "unreadable");
    // Named to himself, or in another's name: it is his, and goes to the GM of the other team.
    for (from, to) in [(-1, m8), (s.m9, m8), (s.m9, 1)] {
        let v = add("trades/add", from, to, swap(2, 20, 1, 10))?.1;
        eq!((int(&v["senderId"]), int(&v["recipientId"])), (m8, s.m9));
        eq!(s.status(&s.u8, &format!("trades/{}/accept", int(&v["mailBoxItemId"])))?, 403, "not his own");
    }
    let v = add("trades/cpu/add", s.m9, -1, swap(2, 21, 3, 30))?.1;
    eq!(int(&v["senderId"]), m8);
    // One who changed teams since no longer answers for the team in it.
    let id = int(&add("trades/add", -1, s.m9, swap(2, 21, 1, 11))?.1["mailBoxItemId"]);
    g.lg(&s.u7, l, &format!("member/{}/team/3/update/role/gm", s.m9), None)?;
    eq!(s.status(&s.u9, &format!("trades/{id}/accept"))?, 403);
    g.lg(&s.u7, l, &format!("member/{}/team/1/update/role/gm", s.m9), None)?;
    eq!(s.status(&s.u9, &format!("trades/{id}/accept"))?, 200);
    // An offer sheet of another team; one that names someone else than the player's GM.
    let sheet = |team: i64, player: i64, to: i64| Some(json!({"mailBoxItemId": -1, "senderId": 1, "recipientId": to, "status": "",
        "metaData": format!("[{{\"offerteamid\":{team},\"playerid\":{player}}}]")}));
    eq!(g.lg_status(&s.u8, l, "rfaoffer/add", sheet(0, 10, s.m9))?.0, 403);
    let of = |id: i64, team: i64| json!({"bio": {"playerId": id, "teamID": team, "proTeamID": team}});
    g.lg(&s.u7, l, "player/update/skaters", Some(json!({"players": [of(20, 2), of(30, 3)]})))?;
    for (player, why) in [(9999, "nobody"), (100, "a free agent"), (20, "his own")] {
        eq!(g.lg_status(&s.u8, l, "rfaoffer/add", sheet(2, player, s.m9))?.0, 403, "{why}");
    }
    let v = g.lg(&s.u8, l, "rfaoffer/add", sheet(2, 30, s.m9))?;
    eq!((int(&v["recipientId"]), v["recipientType"].clone()), (-1, json!("commish")), "a CPU team's player: nobody's to answer");
    let v = g.lg(&s.u8, l, "rfaoffer/add", sheet(2, 10, 1))?;
    eq!((int(&v["senderId"]), int(&v["recipientId"])), (m8, s.m9));
    // Another team's player on waivers.
    let waiver = |team: i64, p: i64| Some(json!({"mailBoxItemId": -1, "senderId": -1, "recipientId": 1, "status": "",
        "metaData": json!([{"teamid": team, "playerid": p}]).to_string()}));
    eq!(g.lg_status(&s.u8, l, "waiver/add", waiver(1, 10))?.0, 403);
    eq!(g.lg_status(&s.u8, l, "waiver/add", waiver(2, 20))?.0, 200);
    // None of it by posting the mail itself.
    let before = g.docs(l, "mailBoxItem")?.len();
    for kind in ["trade_request", "trade_request_mobile", "trade_accept", "waiver_request", "waiver_accept", "rfa_offer_request", "join",
                 "trade_approve", "trade_commish_reject", "trade_league_reject", "trade_status", "fa_offer_accept", "fa_offer_reject",
                 "getcommish", "", "nonsense"] {
        let mail = json!({"mailBoxItem": [{"mailBoxItemId": -1, "mailBoxItemType": kind, "senderId": s.m9, "recipientId": m8, "status": "unread",
            "metaData": swap(2, 20, 1, 10).to_string()}]});
        g.lg(&s.u8, l, "mailboxitem/add", Some(mail.clone()))?;
        g.lg(&s.u8, l, "mailboxitem/update", Some(mail))?;
    }
    eq!(g.docs(l, "mailBoxItem")?.len(), before);
    g.lg(&s.u8, l, "mailboxitem/add", Some(json!({"mailBoxItem": [{"mailBoxItemId": -1, "mailBoxItemType": "member_mail", "senderId": s.m9,
        "recipientId": 1, "status": "unread", "metaData": "hi"}]})))?;
    let mail = arr(&g.lg(&s.u7, l, "mailboxitem/list?mailBoxItemType=member_mail", None)?["mailBoxItem"]);
    eq!(mail.iter().map(|m| int(&m["senderId"])).collect::<Vec<_>>(), vec![m8], "signed by who sent it");
    // His no to a trade, and his answers to an offer sheet.
    for kind in ["trade_gm_reject", "rfa_offer_accept", "rfa_offer_matched", "rfa_offer_not_matched"] {
        g.lg(&s.u8, l, "mailboxitem/add", Some(json!({"mailBoxItem": [{"mailBoxItemId": -1, "mailBoxItemType": kind, "senderId": m8,
            "recipientId": s.m9, "status": "unread", "metaData": swap(2, 20, 1, 10).to_string()}]})))?;
        eq!(s.listed(&s.u9, kind)?.len(), 1, "{kind}");
    }
    Ok(())
}

fn offer_sheet(c: &Ctx) -> R {
    let s = league(c)?;
    let (g, l) = (&s.g, s.l);
    let body = json!({"mailBoxItemId": 2, "mailBoxItemType": "", "locString": "TXT_BOGUS", "senderType": "", "senderId": s.m9 + 1,
        "recipientType": "", "recipientId": s.m9, "status": "", "metaData": "[{\"offerteamid\":2,\"playerid\":10}]"});
    let id = int(&g.lg(&s.u8, l, "rfaoffer/add", Some(body.clone()))?["mailBoxItemId"]);
    eq!(int(&g.lg(&s.u8, l, "rfaoffer/add", Some(body))?["mailBoxItemId"]), id, "a retry is the same offer");
    let kind = "rfa_offer_request";
    eq!((s.listed(&s.u9, kind)?, s.listed(&s.u8, kind)?, s.listed(&s.u7, kind)?), (vec![id], vec![], vec![]));
    eq!(s.unread(&s.u9)?, 1);
    // The advance gets its own half, and what it settles is no longer the GM's.
    g.lg(&s.u7, l, "tickprocessing/start", None)?;
    let half = g.lg(&s.u7, l, &format!("mailboxitem/list?mailBoxItemType={kind}"), None)?["mailBoxItem"].clone();
    eq!((arr(&half).len(), half[0]["recipientType"].clone()), (1, json!("commish")));
    g.lg(&s.u7, l, &format!("mailboxitem/{}/delete", int(&half[0]["mailBoxItemId"])), None)?;
    g.lg(&s.u7, l, "tickprocessing/end", None)?;
    eq!(s.listed(&s.u9, kind)?, Vec::<i64>::new());
    Ok(())
}

fn removed_player(c: &Ctx) -> R {
    let s = league(c)?;
    let (g, l) = (&s.g, s.l);
    let waiver = |team: i64, p: i64| Some(json!({"mailBoxItemId": -1, "mailBoxItemType": "", "locString": "TXT_UNICORN_WAIVER", "senderId": -1,
        "recipientId": 1, "status": "", "metaData": format!("[{{\"teamid\":{team},\"playerid\":{p}}}]")}));
    let sheet = |p: i64| Some(json!({"mailBoxItemId": -1, "mailBoxItemType": "", "locString": "TXT_BOGUS", "senderType": "", "senderId": s.m9 + 1,
        "recipientType": "", "recipientId": s.m9, "status": "", "metaData": format!("[{{\"offerteamid\":2,\"playerid\":{p}}}]")}));
    let gone = int(&g.lg(&s.u7, l, "waiver/add?endoftick=true", waiver(1, 10))?["mailBoxItemId"]);
    let kept = int(&g.lg(&s.u7, l, "waiver/add?endoftick=true", waiver(1, 11))?["mailBoxItemId"]);
    g.lg(&s.u8, l, &format!("waiver/{gone}/accept"), None)?;
    g.lg(&s.u8, l, "trades/add", Some(offer(s.m9, swap(2, 20, 1, 10))))?;
    let other = int(&g.lg(&s.u8, l, "trades/add", Some(offer(s.m9, swap(2, 20, 1, 11))))?["mailBoxItemId"]);
    g.lg(&s.u8, l, "rfaoffer/add", sheet(10))?;
    let held = |kind: &str| s.listed(&s.u9, kind);
    eq!((held("trade_request")?.len(), held("rfa_offer_request")?.len()), (2, 1), "before");

    g.lg(&s.u7, l, "tickprocessing/start", None)?;
    g.lg(&s.u7, l, "player/delete?endoftick=true", Some(json!({"listPlayerId": [10]})))?;
    eq!((s.listed(&s.u7, "waiver_request")?, s.listed(&s.u7, "waiver_accept")?), (vec![kept], vec![]), "the advance's waivers");
    eq!(s.listed(&s.u7, "rfa_offer_request")?, Vec::<i64>::new(), "and its offer sheets");
    g.lg(&s.u7, l, "tickprocessing/end", None)?;
    eq!((held("trade_request")?, held("rfa_offer_request")?), (vec![other], vec![]), "the GM's mailbox");

    // An advance that is undone has its players and their mail again.
    g.lg(&s.u7, l, "tickprocessing/start", None)?;
    g.lg(&s.u7, l, "player/delete?endoftick=true", Some(json!({"listPlayerId": [11]})))?;
    g.lg(&s.u7, l, "tickprocessing/restore", None)?;
    eq!((held("waiver_request")?, held("trade_request")?), (vec![kept], vec![other]), "after an undo");
    Ok(())
}

fn contract_offers(c: &Ctx) -> R {
    let g = Gm::start(c, &template())?;
    let u = g.user("user_7")?;
    let l = g.create(&u, "L", 0)?;
    let offers: Vec<Value> = [(100, 0, false, 0), (100, 1, true, 2), (101, 0, true, 4), (101, 1, false, 5)].iter()
        .map(|(p, t, q, s)| json!({"playerId": p, "teamId": t, "isQualifying": q, "rejectAcceptStatus": s})).collect();
    g.lg(&u, l, "contractoffers/addupdate", Some(json!({"contractoffers": offers})))?;
    let n = |q: &str| -> R<usize> {
        Ok(arr(&g.lg(&u, l, &format!("contractoffers/list?firstResult=0&maxRecords=150{q}"), None)?["contractoffers"]).len())
    };
    eq!((n("")?, n("&isQualifying=1")?, n("&playerId=100&isQualifying=0")?), (4, 2, 1));
    eq!((n("&rejectAcceptStatusStart=0&rejectAcceptStatusEnd=4")?, n("&rejectAcceptStatusStart=2&rejectAcceptStatusEnd=4")?), (3, 2));
    g.lg(&u, l, "contractoffers/delete?teamId=0&isQualifying=0", Some(json!({"contractoffers": [100]})))?;
    eq!((n("")?, n("&playerId=100")?), (3, 1), "only that team's");
    g.lg(&u, l, "contractoffers/delete", Some(json!({"contractoffers": [101]})))?;
    eq!(n("")?, 1);
    Ok(())
}

fn approve_twice(c: &Ctx) -> R {
    let g = Gm::start(c, &template())?;
    let (u7, u9) = (g.user("user_7")?, g.user("user_9")?);
    let l = g.create(&u7, "L", 0)?;
    g.lg(&u9, l, "member/1/join", None)?;
    let id = int(&g.lg(&u7, l, "mailboxitem/list?mailBoxItemType=join", None)?["mailBoxItem"][0]["mailBoxItemId"]);
    eq!(id, 1, "the commissioner's member id too");
    for _ in 0..2 {
        g.lg(&u7, l, &format!("member/{id}/approve"), None)?;
    }
    eq!(g.lg_status(&u7, l, "tickprocessing/start", None)?.0, 200, "still the commissioner");
    Ok(())
}

/// The server as if `who` had last played 8 days ago.
fn away(g: &mut Gm, l: i64, who: &[&P]) -> R {
    g.s.stop();
    for p in who {
        g.db()?.execute("UPDATE gmc_seen SET at = at - 8 * 86400 WHERE league = ? AND persona = ?", rusqlite::params![l, p.x as i64])?;
    }
    g.s.restart()
}

fn replace_commissioner(c: &Ctx) -> R {
    let mut s = league(c)?;
    let l = s.l;
    let u5 = s.g.user("user_5")?;
    let outsider = s.g.user("user_6")?;
    s.g.join(&s.u7, &u5, l, 3)?;
    let commish = |s: &League, p: &P| -> R<bool> { Ok(s.status(p, "tickprocessing/restore")? != 403) };
    s.g.lg(&s.u9, l, "voting/becomecommissioner", None)?;
    eq!(s.listed(&s.u8, "getcommish")?, Vec::<i64>::new(), "the commissioner played today: no vote");
    away(&mut s.g, l, &[&s.u7])?;
    eq!(s.status(&outsider, "voting/becomecommissioner")?, 403);
    for _ in 0..2 {
        s.g.lg(&s.u9, l, "voting/becomecommissioner", None)?;
    }
    eq!(commish(&s, &s.u9)?, false, "one of three GMs is no majority");
    let mail = s.listed(&s.u8, "getcommish")?;
    eq!(mail.len(), 1, "asked twice, one vote");
    eq!((s.listed(&u5, "getcommish")?, s.listed(&s.u9, "getcommish")?), (mail.clone(), vec![]), "the other GMs'");
    let sent = arr(&s.g.lg(&s.u8, l, "mailboxitem/list?mailBoxItemType=getcommish", None)?["mailBoxItem"]);
    eq!(int(&sent[0]["senderId"]), s.u9.x as i64, "the game looks the sender up by account, and leaves the league without one");
    let yes = format!("voting/{}/approvecommissioner", mail[0]);
    eq!((s.status(&s.u9, &yes)?, s.status(&outsider, &yes)?), (403, 403), "his own, and an outsider's");
    let last = s.g.lg(&s.u8, l, &yes, None)?;
    eq!(int(&last["teamid"]), 1, "the voter's game posts the news with the new commissioner's team");
    eq!((commish(&s, &s.u9)?, commish(&s, &s.u8)?), (true, false), "two of three");
    eq!(s.listed(&u5, "getcommish")?, Vec::<i64>::new(), "decided");
    eq!(s.status(&u5, &yes)?, 404);
    eq!(commish(&s, &s.u7)?, false, "replaced");
    eq!(s.g.count("SELECT COUNT(*) FROM gmc_votes WHERE league = ?", l)?, 0);
    Ok(())
}

fn vote_ends(c: &Ctx) -> R {
    let mut s = league(c)?;
    let l = s.l;
    let u5 = s.g.user("user_5")?;
    let u6 = s.g.user("user_6")?;
    s.g.join(&s.u7, &u5, l, 3)?;
    s.g.join(&s.u7, &u6, l, 4)?;
    away(&mut s.g, l, &[&s.u7])?;
    let ask = |s: &League| -> R<i64> {
        s.g.lg(&s.u9, s.l, "voting/becomecommissioner", None)?;
        s.listed(&s.u8, "getcommish")?.first().copied().ok_or_else(|| "no vote".into())
    };
    // Four GMs: two yes (his own and one) are no majority, even when the one votes twice.
    let id = ask(&s)?;
    for _ in 0..2 {
        s.g.lg(&s.u8, l, &format!("voting/{id}/approvecommissioner"), None)?;
    }
    eq!((s.listed(&s.u8, "getcommish")?, s.listed(&u5, "getcommish")?), (vec![], vec![id]), "answered");
    s.g.lg(&u5, l, &format!("mailboxitem/{id}/delete"), None)?;
    eq!((s.listed(&u5, "getcommish")?, s.listed(&u6, "getcommish")?), (vec![], vec![id]), "one Decline is his alone");
    s.g.lg(&u6, l, &format!("mailboxitem/{id}/delete"), None)?;
    eq!(s.status(&u6, &format!("voting/{id}/approvecommissioner"))?, 404, "all answered, no majority: over");
    eq!(s.status(&s.u9, "tickprocessing/restore")?, 403);
    // The commissioner comes back: the vote is off.
    let id = ask(&s)?;
    s.g.lg(&s.u7, l, "info", None)?;
    eq!(s.status(&s.u8, &format!("voting/{id}/approvecommissioner"))?, 404, "the commissioner is back");
    eq!(s.listed(&s.u8, "getcommish")?, Vec::<i64>::new());
    // GMs who stopped playing do not hold it up: asked again, two of the two who play are enough.
    away(&mut s.g, l, &[&s.u7])?;
    let id = ask(&s)?;
    s.g.lg(&s.u8, l, &format!("voting/{id}/approvecommissioner"), None)?;
    eq!(s.status(&s.u9, "tickprocessing/restore")?, 403, "two of four");
    away(&mut s.g, l, &[&u5, &u6])?;
    s.g.lg(&s.u9, l, "voting/becomecommissioner", None)?;
    eq!(s.status(&s.u8, "tickprocessing/restore")?, 403);
    ensure!(s.status(&s.u9, "tickprocessing/restore")? != 403, "two of two");
    Ok(())
}

fn last_leaves(c: &Ctx) -> R {
    let s = league(c)?;
    let (g, l) = (&s.g, s.l);
    eq!(s.status(&s.u8, "delete")?, 403);
    eq!(s.status(&s.u7, "delete")?, 403, "others still play in it");
    for (p, m) in [(&s.u8, s.m9 + 1), (&s.u9, s.m9)] {
        g.lg(p, l, &format!("member/{m}/delete"), None)?;
    }
    eq!(s.status(&s.u7, "delete")?, 200);
    eq!(s.status(&s.u7, "info")?, 404);
    Ok(())
}
