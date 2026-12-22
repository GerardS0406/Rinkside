"""Replace as Commissioner by a vote of the GMs (the Rust server's gmconnected/voting.rs, whose header lists how it can go
wrong). League Members, popup 122: "The league's GMs will need to vote with a majority for league approval." The asker's
game sends voting/becomecommissioner; every other GM gets a getcommish mail, whose Accept sends
voting/<mail id>/approvecommissioner and whose Decline deletes it."""
import logging
import time

import gmc_mailbox
from gmc_mailbox import VOTE_MAIL

log = logging.getLogger("matchserver")
AWAY_DAYS = 7  # a commissioner away this long may be replaced; a GM away this long no longer counts in the vote


def days_away(db, league, who):
    row = db.execute("SELECT at FROM gmc_seen WHERE league = ? AND persona = ?", (league, who)).fetchone()
    return None if row is None else (time.time() - row[0]) / 86400


def is_gm(members, me):
    return any(x["personaid"] == me and x.get("role") == "gm" for x in members) and gmc_mailbox.team_of(members, me) >= 0


def all_away(server, db, league, members, me):
    """Whether every commissioner is away, or there is none."""
    for x in members:
        if x.get("role") != "commish":
            continue
        who = x["personaid"]
        days = days_away(db, league, who)
        if days is None:
            server.note_seen(db, league, who)  # never written down: his absence counts from now
            log.info("gmc: league %d new commissioner %d refused: %d away since now", league, me, who)
            return False
        if days < AWAY_DAYS:
            log.info("gmc: league %d new commissioner %d refused: %d played %.1f days ago", league, me, who, days)
            return False
    return True


def close(server, db, league, only=None):
    """The open votes (`only`: that one) go, with who answered them. How many."""
    mail = {k: d.get("mailBoxItemId") for k, d in server.doc_map(db, league, "mailBoxItem").items()
            if d.get("mailBoxItemType") == VOTE_MAIL and only in (None, d.get("mailBoxItemId"))}
    if mail:
        server.store.note_id(db, league, "mail", server.mail_top(db, league))  # its id is not given again
        server.delete_keys(db, league, "mailBoxItem", list(mail))
    for i in mail.values():
        db.execute("DELETE FROM gmc_mail_hidden WHERE league = ? AND mail = ?", (league, i))
        db.execute("DELETE FROM gmc_votes WHERE league = ? AND mail = ?", (league, i))
    return len(mail)


def commissioner_back(server, db, league):
    """A commissioner is back (his first request in an hour): no vote on him goes on."""
    n = close(server, db, league)
    if n:
        log.info("gmc: league %d: its commissioner is back, %d votes closed", league, n)


def crown(server, db, league, members, me):
    old = [x for x in members if x.get("role") == "commish"]
    for x in old:
        server.save_member(db, league, dict(x, role="gm" if x.get("teamid", -1) >= 0 else "member"))
    server.save_member(db, league, dict(next(x for x in members if x["personaid"] == me), role="commish"))
    log.warning("gmc: league %d: %d is its commissioner now, for %s", league, me,
                ", ".join(str(x["personaid"]) for x in old) or "nobody")
    close(server, db, league)


def count(server, db, league, members, asker, mail):
    """Counts the vote on `asker` (his own is a yes) and makes him the commissioner on a majority of the GMs who still
    play."""
    voted = {r[0] for r in db.execute("SELECT persona FROM gmc_votes WHERE league = ? AND mail = ?", (league, mail))} | {asker}
    gms = []
    for who in {x["personaid"] for x in members}:
        days = days_away(db, league, who)
        if is_gm(members, who) and (who == asker or days is not None and days < AWAY_DAYS):
            gms.append(who)
    yes = sum(who in voted for who in gms)
    log.info("gmc: league %d vote on %d as commissioner: %d of %d GMs", league, asker, yes, len(gms))
    if yes * 2 <= len(gms):
        return False
    crown(server, db, league, members, asker)
    return True


def ask(server, db, league, me):
    """voting/becomecommissioner. Asked again it counts again: GMs may have stopped playing since."""
    members = server.members(db, league)
    if not is_gm(members, me):
        log.info("gmc: league %d new commissioner %d refused: not a GM with a team", league, me)
        return 403, {"error": "not a GM"}
    if not all_away(server, db, league, members, me):
        return 200, {}
    if not any(x.get("role") == "commish" for x in members):
        crown(server, db, league, members, me)  # nobody to replace, and nobody can advance: no vote
        return 200, {}
    mail = next((d.get("mailBoxItemId") for d in server.docs(db, league, "mailBoxItem")
                 if d.get("mailBoxItemType") == VOTE_MAIL and gmc_mailbox.sender(members, d) == me), None)
    if not count(server, db, league, members, me, -1 if mail is None else mail) and mail is None:
        # the sender is a persona, as in a join request: the game looks him up by account and leaves the league
        # when there is none (a member id, rig 2026-12-21)
        server.new_mail(db, league, {"mailBoxItemId": -1, "locString": "TXT_MAILBOX_COMISSIONER_CHANGE",
                                     "senderType": "member", "senderId": me, "recipientType": "gm", "recipientId": -1,
                                     "status": "unread", "metaData": ""}, me, VOTE_MAIL)
    return 200, {}


def approve(server, db, league, mail, me):
    """voting/<mail id>/approvecommissioner: a yes. On the one that decides it the answer names the new commissioner's
    teamid: the voter's game then posts "The League has a new Commissioner." (sub_831C2BD0)."""
    members, item = server.members(db, league), server.mail_by_id(db, league, mail)
    if item is None or item.get("mailBoxItemType") != VOTE_MAIL:
        return 404, {"error": "no such vote"}
    asker = gmc_mailbox.sender(members, item)
    if not is_gm(members, me) or me == asker:
        log.info("gmc: league %d vote %d from %d refused: not his to give", league, mail, me)
        return 403, {"error": "not your vote"}
    if not is_gm(members, asker) or not all_away(server, db, league, members, asker):
        close(server, db, league)
        return 404, {"error": "no such vote"}
    db.execute("INSERT OR IGNORE INTO gmc_votes VALUES (?, ?, ?)", (league, mail, me))
    if count(server, db, league, members, asker, mail):
        return 200, {"teamid": gmc_mailbox.team_of(members, asker)}
    # Answered: it leaves his mailbox, and goes for good with the last answer.
    if gmc_mailbox.mail_delete(server, db, league, item, me, False) == "delete":
        log.info("gmc: league %d vote on %d as commissioner: no majority", league, asker)
        close(server, db, league, mail)
    else:
        db.execute("INSERT OR IGNORE INTO gmc_mail_hidden VALUES (?, ?, ?)", (league, mail, me))
    return 200, {}
