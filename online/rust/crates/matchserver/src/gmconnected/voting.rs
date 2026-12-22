//! Replace as Commissioner (League Members, popup 122): "The league's GMs will need to vote with a majority for league
//! approval." The asker's game sends `voting/becomecommissioner`; every other GM gets a `getcommish` mail (the game's
//! "I would like to propose a commissioner change for our league"), whose Accept sends `voting/<mail id>/approvecommissioner`
//! and whose Decline deletes it. The Python server's gmc_voting.py. How it can go wrong:
//! - a commissioner who still plays is replaced, or one who came back loses the league to an old vote;
//! - GMs who stopped playing count, so a league they left can never get a new commissioner: only GMs seen within
//!   AWAY_DAYS count, and one GM alone needs nobody's vote;
//! - a vote counts twice, or for a GM who has left, has no team or is the asker himself;
//! - someone outside the league, or a member without a team, asks or votes;
//! - asking again piles up mail, or cannot finish a vote whose voters have stopped playing meanwhile;
//! - a vote everyone answered without a majority stays in the mailbox for good, or goes from it after one Decline.

use super::json::{eq_i, eq_s, lt, Out, J, R};
use super::mailbox::{self, MailDelete, VOTE_MAIL};
use super::routes::{empty, err, members, new_mail, note_seen, ok, save_member, A};
use super::store::Inner;
use crate::{info, jobj, warn};

/// How long a commissioner stays away before the GMs may replace him, and a GM before he no longer counts in the vote.
const AWAY_DAYS: f64 = 7.0;

fn days_away(db: &Inner, league: i64, who: i64) -> R<Option<f64>> {
    let mut st = db.conn.prepare_cached("SELECT at FROM gmc_seen WHERE league = ? AND persona = ?")?;
    let at: Option<f64> = st.query([league, who])?.next()?.map(|r| r.get(0)).transpose()?;
    Ok(at.map(|at| (crate::py::now() - at) / 86400.0))
}

fn persona(x: &J) -> i64 {
    x.g("personaid").as_id().unwrap_or(-1)
}

fn is_gm(all: &[J], me: i64) -> bool {
    all.iter().any(|x| persona(x) == me && eq_s(x.g("role"), "gm")) && mailbox::team_of(all, me) >= 0
}

/// Whether every commissioner is away, or there is none.
fn all_away(db: &Inner, league: i64, all: &[J], me: i64) -> R<bool> {
    for x in all.iter().filter(|x| eq_s(x.g("role"), "commish")) {
        let who = persona(x);
        match days_away(db, league, who)? {
            None => {
                note_seen(db, league, who)?; // never written down: his absence counts from now
                info!("gmc: league {league} new commissioner {me} refused: {who} away since now");
                return Ok(false);
            }
            Some(days) if days < AWAY_DAYS => {
                info!("gmc: league {league} new commissioner {me} refused: {who} played {days:.1} days ago");
                return Ok(false);
            }
            _ => {}
        }
    }
    Ok(true)
}

/// The open votes (`only`: that one) go, with who answered them.
fn close(db: &mut Inner, league: i64, only: Option<i64>) -> R<usize> {
    let open: Vec<(String, i64)> = db.doc_map(league, "mailBoxItem")?.iter()
        .filter(|(_, d)| eq_s(d.g("mailBoxItemType"), VOTE_MAIL))
        .map(|(k, d)| (k.to_string(), d.g("mailBoxItemId").as_id().unwrap_or(-1)))
        .filter(|(_, id)| only.is_none_or(|o| o == *id)).collect();
    if open.is_empty() {
        return Ok(0);
    }
    db.delete_keys(league, "mailBoxItem", &open.iter().map(|(k, _)| k.clone()).collect::<Vec<_>>())?;
    for (_, id) in &open {
        db.exec("DELETE FROM gmc_mail_hidden WHERE league = ? AND mail = ?", [league, *id])?;
        db.exec("DELETE FROM gmc_votes WHERE league = ? AND mail = ?", [league, *id])?;
    }
    Ok(open.len())
}

/// A commissioner is back (his first request in an hour): no vote on him goes on.
pub(crate) fn commissioner_back(db: &mut Inner, league: i64) -> R<()> {
    let n = close(db, league, None)?;
    if n > 0 {
        info!("gmc: league {league}: its commissioner is back, {n} votes closed");
    }
    Ok(())
}

/// Counts the vote on `asker` (his own is a yes) and makes him the commissioner on a majority of the GMs who still play.
fn count(db: &mut Inner, league: i64, all: &[J], asker: i64, mail: i64) -> R<bool> {
    let (mut gms, mut yes) = (0, 0);
    for x in all.iter().filter(|x| is_gm(all, persona(x)) && eq_s(x.g("role"), "gm")) {
        let who = persona(x);
        if who != asker && days_away(db, league, who)?.is_none_or(|d| d >= AWAY_DAYS) {
            continue;
        }
        gms += 1;
        if who == asker || db.exists("SELECT 1 FROM gmc_votes WHERE league = ? AND mail = ? AND persona = ?", [league, mail, who])? {
            yes += 1;
        }
    }
    info!("gmc: league {league} vote on {asker} as commissioner: {yes} of {gms} GMs");
    if yes * 2 <= gms {
        return Ok(false);
    }
    let mut old = Vec::new();
    for x in all.iter().filter(|x| eq_s(x.g("role"), "commish")) {
        let role = if lt(x.gd("teamid", &J::Int(-1)), &J::Int(0))? { "member" } else { "gm" };
        save_member(db, league, &x.with("role", J::s(role)))?;
        old.push(persona(x).to_string());
    }
    if let Some(mine) = all.iter().find(|x| persona(x) == asker) {
        save_member(db, league, &mine.with("role", J::s("commish")))?;
    }
    warn!("gmc: league {league}: {asker} is its commissioner now, for {}", old.join(", "));
    close(db, league, None)?;
    Ok(true)
}

/// `voting/becomecommissioner`. Asked again it counts again: GMs may have stopped playing since.
pub(crate) fn ask(db: &mut Inner, league: i64, me: i64) -> A {
    let all = members(db, league)?;
    if !is_gm(&all, me) {
        info!("gmc: league {league} new commissioner {me} refused: not a GM with a team");
        return err(403, "not a GM");
    }
    if !all_away(db, league, &all, me)? {
        return empty();
    }
    if !all.iter().any(|x| eq_s(x.g("role"), "commish")) {
        // nobody to replace, and nobody can advance: no vote
        if let Some(mine) = all.iter().find(|x| persona(x) == me) {
            save_member(db, league, &mine.with("role", J::s("commish")))?;
        }
        warn!("gmc: league {league}: {me} is its commissioner now, it had none");
        close(db, league, None)?;
        return empty();
    }
    let open = db.docs(league, "mailBoxItem")?.into_iter()
        .find(|d| eq_s(d.g("mailBoxItemType"), VOTE_MAIL) && mailbox::sender(&all, d) == Some(me));
    let mail = open.as_ref().map(|d| d.g("mailBoxItemId").as_id().unwrap_or(-1));
    if count(db, league, &all, me, mail.unwrap_or(-1))? || mail.is_some() {
        return empty();
    }
    // The sender is a persona, as in a join request: the game looks him up by account, and a member id (which nobody
    // has as an account) made it leave the league with "server is currently not available" (rig 2026-12-21).
    let item = jobj! {"mailBoxItemId" => -1, "locString" => "TXT_MAILBOX_COMISSIONER_CHANGE", "senderType" => "member",
        "senderId" => me, "recipientType" => "gm", "recipientId" => -1, "status" => "unread", "metaData" => ""};
    new_mail(db, league, &item, me, VOTE_MAIL)?;
    empty()
}

/// `voting/<mail id>/approvecommissioner`: a yes. On the one that decides it the answer names the new commissioner's
/// `teamid`: the voter's game then posts "The League has a new Commissioner." (sub_831C2BD0).
pub(crate) fn approve(db: &mut Inner, league: i64, id: i64, me: i64) -> A {
    let all = members(db, league)?;
    let Some(item) = db.docs(league, "mailBoxItem")?.into_iter()
        .find(|d| eq_i(d.g("mailBoxItemId"), id) && eq_s(d.g("mailBoxItemType"), VOTE_MAIL)) else {
        return err(404, "no such vote");
    };
    let asker = mailbox::sender(&all, &item).unwrap_or(-1);
    if !is_gm(&all, me) || me == asker {
        info!("gmc: league {league} vote {id} from {me} refused: not his to give");
        return err(403, "not your vote");
    }
    if !is_gm(&all, asker) || !all_away(db, league, &all, asker)? {
        close(db, league, None)?;
        return err(404, "no such vote");
    }
    db.exec("INSERT OR IGNORE INTO gmc_votes VALUES (?, ?, ?)", [league, id, me])?;
    if count(db, league, &all, asker, id)? {
        return ok(Out::one("teamid", J::Int(mailbox::team_of(&all, asker))));
    }
    // Answered: it leaves his mailbox, and goes for good with the last answer.
    if matches!(mailbox::mail_delete(db, league, &item, me, false)?, MailDelete::Delete) {
        info!("gmc: league {league} vote on {asker} as commissioner: no majority");
        close(db, league, Some(id))?;
    } else {
        db.exec("INSERT OR IGNORE INTO gmc_mail_hidden VALUES (?, ?, ?)", [league, id, me])?;
    }
    empty()
}
