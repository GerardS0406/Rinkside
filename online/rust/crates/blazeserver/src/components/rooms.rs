//! Rooms (21): the game's lobby (EASHL > Lobby; C# `Components/Blaze/RoomsComponent.cs`). One
//! view, a permanent Team Play Lobby and the rooms players make (Create Room, with a password if
//! they give one). A room shows who is in it, its chat and the games its members are in; nothing is
//! stored, a player who signs off leaves their room, and a player's room goes when it empties.
//! Notifications that follow a command go out 50 ms after its answer, as C# sends them.
//!
//! Lock order: the game lock (`Server::gm`) may be held when this module's lock is taken, never
//! the other way round (what a population needs from the games is read first).

use std::collections::{BTreeMap, HashMap, HashSet};
use std::sync::{Arc, LazyLock, Mutex};
use std::time::Duration;

use blaze_proto::types::*;
use blaze_proto::{Message, Struct};

use crate::components::game_manager::signed_in;
use crate::components::matchmaking::rule;
use crate::log::log_info;
use crate::net::dispatch::{Answer, Fail};
use crate::net::Conn;
use crate::state::games::{set_attr, sorted};
use crate::state::{Player, Server, NOTIFY_EXTENDED_DATA_UPDATE, NOTIFY_USER_ADDED, USER_SESSIONS};

pub const ROOMS: u16 = 21;
const N_VIEW_ADDED: u16 = 11;
const N_CATEGORY_ADDED: u16 = 21;
const N_ROOM_ADDED: u16 = 31;
const N_ROOM_REMOVED: u16 = 32;
const N_POPULATION: u16 = 40;
const N_MEMBER_JOINED: u16 = 50;
const N_MEMBER_LEFT: u16 = 51;
const N_KICK: u16 = 60;
const N_HOST_TRANSFER: u16 = 70;
const N_ROOM_ATTRIBUTES: u16 = 80;
const N_MEMBER_ATTRIBUTES: u16 = 90;

const ERR_NO_PERMISSION: u32 = 655381;
const ERR_NOT_FOUND: u32 = 720917;
const ERR_ROOM_FULL: u32 = 786453;
const ERR_UNKNOWN_VIEW: u32 = 851989;
const ERR_NOT_MEMBER: u32 = 983061;
const ERR_JOIN_WRONG_PASSWORD: u32 = 1245205;
const ERR_CREATE_BLANK_NAME: u32 = 1441813;
const ERR_CREATE_DUPLICATE_NAME: u32 = 1507349;
const ERR_CREATE_MAX_ROOMS: u32 = 1572885;
const ERR_JOIN_BANNED: u32 = 1835029;
const ERR_MEMBER_NOT_FOUND: u32 = 1900565;

const VIEW_ID: u32 = 1;
/// The Team Play category's id is the client config's OSDK_OTP_ROOM_CAT_ID (util.rs).
const OTP_CATEGORY: u32 = 2;
const USER_CATEGORY: u32 = 3;
const ROOM_CAPACITY: i32 = 100;
const USER_ROOM_CAPACITY: i32 = 24;
const MAX_USER_ROOMS: usize = 50;
const MAX_ROOM_ATTRIBUTES: usize = 64;
const LATER: Duration = Duration::from_millis(50);

struct Room {
    data: RoomData,
    members: Vec<(Arc<Player>, RoomMemberData)>,
}

struct Rooms {
    categories: BTreeMap<u32, RoomCategoryData>,
    rooms: BTreeMap<u32, Room>,
    /// Blaze ids of who has the room list open (they hear of rooms coming and going).
    watchers: HashSet<i64>,
    last_room: u32,
    sent_population: BTreeMap<u32, u32>,
    /// Per room: the players of its matches in progress, listed as members though they left the
    /// room when the match started (refresh_playing; C# RoomsComponent.Playing), so a member can
    /// pick one and Join Game Session mid-match (documentation/online/mid-match-join.md).
    playing: BTreeMap<u32, HashMap<i64, (Arc<Player>, RoomMemberData)>>,
    /// Passwords of locked player rooms that closed. A room empties as its players go to their
    /// match, yet the match stays locked by its room's password (join_access; run r15 2026-12-20:
    /// with the room gone, its match counted as public). Room ids are never reused.
    closed_passwords: BTreeMap<u32, String>,
    /// Per room and member: who that member's game was told is in the room, by name (sync).
    shown: BTreeMap<u32, HashMap<i64, HashMap<i64, String>>>,
}

/// Each player in a game (any state, observers aside): the game and its players in the order they
/// came in. Read from the games before this module's lock is taken (lock order).
type Groups = HashMap<i64, (u64, Arc<Vec<i64>>)>;

fn groups(srv: &Server) -> Groups {
    let gm = srv.gm.lock().unwrap();
    let mut out = Groups::new();
    for g in gm.games.values() {
        let ids: Arc<Vec<i64>> = Arc::new(g.members.iter().filter(|m| m.player.observer().is_none()).map(|m| &m.player)
            .chain(g.joiners()).map(|p| p.user.blaze_id).collect());
        for &id in ids.iter() {
            out.insert(id, (g.id(), ids.clone()));
        }
    }
    out
}

type Attrs = Vec<(String, String)>;

/// A room's (and its category's) OSDK metadata; the game reads a boolean as true when it starts
/// with T or Y.
fn room_meta(mode: &str) -> Attrs {
    let mut a = Vec::new();
    for (k, v) in [("OSDK.mode", mode), ("OSDK.type", "1"), ("OSDK.games", "true"), ("OSDK.allowRoomInvites", "true")] {
        set_attr(&mut a, k, v.to_string());
    }
    a
}

fn s(v: &str) -> Option<String> {
    Some(v.to_string())
}

static STATE: LazyLock<Mutex<Rooms>> = LazyLock::new(|| {
    let mut r = Rooms { categories: BTreeMap::new(), rooms: BTreeMap::new(), watchers: HashSet::new(), last_room: 0, sent_population: BTreeMap::new(), playing: BTreeMap::new(), closed_passwords: BTreeMap::new(), shown: BTreeMap::new() };
    for (id, name, description, user) in [(OTP_CATEGORY, "Online Team Play", "Team up: up to six a side.", false),
        (USER_CATEGORY, "Player Rooms", "Rooms players made.", true)] {
        r.categories.insert(id, RoomCategoryData {
            category_id: id, view_id: VIEW_ID, name: s(name), display_name: s(name), room_display_name: s(name), description: s(description),
            capacity: (if user { USER_ROOM_CAPACITY } else { ROOM_CAPACITY }) as u32, client_meta_data: Some(room_meta("3")),
            game_meta_data: Some(vec![]), entry_criteria: Some(vec![]), flags: RoomCategoryFlags::None, is_user_created: user,
            locale: s(""), password: s(""), ..Default::default()
        });
    }
    add_room(&mut r, OTP_CATEGORY, "Team Play Lobby", ROOM_CAPACITY, None, "", room_meta("3"));
    Mutex::new(r)
});

fn add_room(r: &mut Rooms, category: u32, name: &str, capacity: i32, creator: Option<&Player>, password: &str, attributes: Attrs) -> u32 {
    r.last_room += 1;
    let id = r.last_room;
    let creator_name = creator.map(|c| c.name.clone());
    r.rooms.insert(id, Room {
        data: RoomData {
            room_id: id, category_id: category, name: s(name), capacity, attributes: Some(attributes), entry_criteria: Some(vec![]),
            banned_users: Some(vec![]), creation_time: crate::state::games::now_s() as u32,
            creator_persona_name: Some(creator_name.clone().unwrap_or_else(|| "RinkSide".into())),
            creator_user_id: creator.map_or(0, |c| c.user.blaze_id), host_persona_name: Some(creator_name.unwrap_or_default()),
            host_user_id: creator.map_or(0, |c| c.user.blaze_id), is_user_created: creator.is_some(), auto_remove: creator.is_some(),
            password: s(password), pseudo_value: s(""), room_number: id, population: 0,
        },
        members: Vec::new(),
    });
    id
}

/// The lobby's pictures, from the match server's port at this machine's public address; at most
/// 31 characters (the game cuts a longer address), none without an http match server.
fn picture_url(srv: &Server, name: &str) -> String {
    let Some(rest) = srv.cfg.match_server_url.strip_prefix("http://") else { return String::new() };
    let authority = rest.split(['/', '?', '#']).next().unwrap_or("");
    let port = authority.rsplit_once(':').and_then(|(_, p)| p.parse::<u16>().ok()).unwrap_or(80);
    if authority.is_empty() || srv.game_server_ip.is_empty() {
        return String::new();
    }
    let url = format!("http://{}:{port}/{name}", srv.game_server_ip);
    if url.len() <= 31 { url } else { String::new() }
}

fn view(srv: &Server, r: &Rooms) -> RoomViewData {
    let mut meta = Vec::new();
    for (k, v) in [("OSDK.defaultView", "true".to_string()), ("OSDK.createrooms", "true".into()), ("OSDK.createmaxpop", USER_ROOM_CAPACITY.to_string()),
        ("OSDK.lounge", "false".into()), ("OSDK.image0", picture_url(srv, "l.png"))] {
        set_attr(&mut meta, k, v);
    }
    RoomViewData {
        view_id: VIEW_ID, name: s("RinkSide"), display_name: s("RinkSide"), client_meta_data: Some(meta), game_meta_data: Some(vec![]),
        max_user_rooms: MAX_USER_ROOMS as u32, num_user_rooms: r.rooms.values().filter(|x| x.data.is_user_created).count() as u32,
    }
}

/// Everyone in Team Play now (searching for, waiting in or playing a mode 3 game): the Team Play
/// Lobby counts them, so the room list shows how many play it. Read under the game lock, before
/// this module's.
fn team_play(srv: &Server) -> HashSet<i64> {
    let gm = srv.gm.lock().unwrap();
    let mut ids: HashSet<i64> = gm.queue.iter().filter(|q| q.player.conn.is_open() && rule(&q.req, "OSDK_gameMode") == "3")
        .flat_map(|q| std::iter::once(q.player.user.blaze_id).chain(q.companions.iter().map(|c| c.user.blaze_id))).collect();
    for g in gm.games.values().filter(|g| g.attr("OSDK_gameMode") == Some("3")) {
        ids.extend(g.members.iter().filter(|m| m.entry.player_name.as_deref().is_some_and(|n| !n.is_empty())).map(|m| m.entry.player_id));
        // Who joined the match in progress stays an observer to Blaze; who still catches up counts too.
        ids.extend(g.observers.iter().filter(|o| o.player.observer().is_some_and(|t| t.spectator)).map(|o| o.player.id()));
    }
    ids
}

fn population(room: &Room, tp: &HashSet<i64>) -> u32 {
    if room.data.category_id != OTP_CATEGORY {
        return room.members.len() as u32;
    }
    let mut ids: HashSet<i64> = room.members.iter().map(|(p, _)| p.user.blaze_id).collect();
    ids.extend(tp);
    ids.len() as u32
}

/// The room as everyone sees it: listed (the room list) with its population, else its members.
fn snapshot(srv: &Server, room: &Room, tp: Option<&HashSet<i64>>) -> RoomData {
    let mut d = room.data.clone();
    d.population = tp.map_or(room.members.len() as u32, |tp| population(room, tp));
    set_attr(d.attributes.get_or_insert_with(Vec::new), "OSDK.image0", picture_url(srv, "r.png"));
    d
}

fn member_data(room: &Room, p: &Player) -> RoomMemberData {
    RoomMemberData { blaze_id: p.user.blaze_id, room_id: room.data.room_id, member_attributes: Some(vec![]) }
}

fn room_of(r: &Rooms, p: &Player) -> Option<u32> {
    r.rooms.values().find(|x| x.members.iter().any(|(m, _)| m.user.blaze_id == p.user.blaze_id)).map(|x| x.data.room_id)
}

fn players(room: &Room) -> Vec<Arc<Player>> {
    room.members.iter().map(|(p, _)| p.clone()).collect()
}

fn watchers(srv: &Server, r: &Rooms) -> Vec<Arc<Player>> {
    srv.players().into_iter().filter(|p| r.watchers.contains(&p.user.blaze_id)).collect()
}

/// Who `viewer` sees in a room: everyone in no game and one player per game, the room's host if in
/// it, else whoever came in first, so a lobby or match is one row whose label counts its players
/// (game_lists.rs `band`); never the viewer (the join answer has them).
fn shown(room: &Room, playing: Option<&HashMap<i64, (Arc<Player>, RoomMemberData)>>, viewer: i64, gs: &Groups) -> HashSet<i64> {
    let mut all: HashSet<i64> = room.members.iter().map(|(p, _)| p.user.blaze_id).collect();
    all.extend(playing.into_iter().flat_map(|h| h.keys().copied()));
    let host = room.data.host_user_id;
    all.iter().copied().filter(|&c| c != viewer && match gs.get(&c) {
        None => true,
        Some((game, order)) => {
            let row = if all.contains(&host) && gs.get(&host).is_some_and(|(g, _)| g == game) {
                host
            } else {
                order.iter().copied().find(|o| all.contains(o)).unwrap_or(c)
            };
            row == c
        }
    }).collect()
}

/// Every member of room `id` hears who came into and went out of their view since the last sync.
fn sync(r: &mut Rooms, id: u32, gs: &Groups) {
    let Rooms { rooms, playing, shown: views, .. } = r;
    let Some(room) = rooms.get(&id) else {
        views.remove(&id);
        return;
    };
    let playing = playing.get(&id);
    let mut known: HashMap<i64, (Arc<Player>, RoomMemberData)> = playing.cloned().unwrap_or_default();
    known.extend(room.members.iter().map(|(p, d)| (p.user.blaze_id, (p.clone(), d.clone()))));
    let views = views.entry(id).or_default();
    views.retain(|v, _| room.members.iter().any(|(m, _)| m.user.blaze_id == *v));
    for (viewer, _) in &room.members {
        let want = shown(room, playing, viewer.user.blaze_id, gs);
        let had = views.entry(viewer.user.blaze_id).or_default();
        let added: Vec<i64> = want.iter().copied().filter(|k| !had.contains_key(k)).collect();
        let gone: Vec<i64> = had.keys().copied().filter(|k| !want.contains(k)).collect();
        if added.is_empty() && gone.is_empty() {
            continue;
        }
        let mut change: Vec<String> = added.iter().map(|k| format!("+{}", known[k].0.name)).collect();
        change.extend(gone.iter().map(|k| format!("-{}", had[k])));
        change.sort();
        log_info!("RoomsComponent", "room {id}: {} sees {}", viewer.name, change.join(" "));
        for k in added {
            let (p, d) = &known[&k];
            member_joined_later(viewer.clone(), p.clone(), d.clone());
            had.insert(k, p.name.clone());
        }
        for k in gone {
            later(vec![viewer.clone()], N_MEMBER_LEFT, RoomMemberRemoved { room_id: id, user_id: k });
            had.remove(&k);
        }
    }
}

type Send1 = Box<dyn FnOnce() + Send>;

/// `send` runs LATER from now, in the order asked for: one timer a notification let two of the same
/// moment overtake each other.
fn in_order(send: Send1) {
    static QUEUE: LazyLock<tokio::sync::mpsc::UnboundedSender<(tokio::time::Instant, Send1)>> = LazyLock::new(|| {
        let (tx, mut rx) = tokio::sync::mpsc::unbounded_channel::<(tokio::time::Instant, Send1)>();
        tokio::spawn(async move {
            while let Some((at, send)) = rx.recv().await {
                tokio::time::sleep_until(at).await;
                send();
            }
        });
        tx
    });
    let _ = QUEUE.send((tokio::time::Instant::now() + LATER, send));
}

/// Sent 50 ms from now, after the command's answer.
fn later<T: Message + Send + 'static>(to: Vec<Arc<Player>>, id: u16, body: T) {
    in_order(Box::new(move || {
        for p in to {
            p.conn.notify(ROOMS, id, &body, false);
        }
    }));
}

/// `to` hears of the user `who` (UserAdded and their session data, without their address), then
/// that they are in the room: the game shows a member once it knows the user.
fn member_joined_later(to: Arc<Player>, who: Arc<Player>, member: RoomMemberData) {
    in_order(Box::new(move || {
        to.conn.notify(USER_SESSIONS, NOTIFY_USER_ADDED, &NotifyUserAdded { user_info: who.user.clone() }, false);
        let mut ext = who.ext.lock().unwrap().clone();
        if !Arc::ptr_eq(&to, &who) {
            ext.address = None;
        }
        to.conn.notify(USER_SESSIONS, NOTIFY_EXTENDED_DATA_UPDATE, &UserSessionExtendedDataUpdate { extended_data: ext, user_id: who.user.blaze_id }, false);
        to.conn.notify(ROOMS, N_MEMBER_JOINED, &member, false);
    }));
}

fn send_population(srv: &Server, r: &mut Rooms, tp: &HashSet<i64>) {
    let now: BTreeMap<u32, u32> = r.rooms.values().map(|x| (x.data.room_id, population(x, tp))).collect();
    for (id, n) in &now {
        if r.sent_population.get(id) != Some(n) {
            log_info!("RoomsComponent", "room {id}: the list shows {n}");
        }
    }
    r.sent_population = now.clone();
    let mut to = watchers(srv, r);
    to.extend(r.rooms.values().flat_map(players));
    let mut seen = HashSet::new();
    to.retain(|p| seen.insert(p.user.blaze_id));
    later(to, N_POPULATION, RoomsPopulationUpdate { population: Some(now.into_iter().collect()), population_attributes: Some(vec![]) });
}

fn population_changed(srv: &Server, r: &mut Rooms, tp: &HashSet<i64>) {
    send_population(srv, r, tp);
    srv.lobby_changed();
}

/// Every second: the rooms' rows follow who is in which game (sync), and the room list hears of
/// populations that changed without anyone joining or leaving a room (searches, games starting
/// and ending).
pub async fn run(srv: Arc<Server>) {
    let mut tick = tokio::time::interval(Duration::from_secs(1));
    loop {
        tick.tick().await;
        refresh_playing(&srv);
        let tp = team_play(&srv);
        let mut r = STATE.lock().unwrap();
        if r.rooms.values().any(|x| r.sent_population.get(&x.data.room_id) != Some(&population(x, &tp))) {
            send_population(&srv, &mut r, &tp);
        }
    }
}

/// Each room's `playing` brought in line with its matches in progress (made from the room, its
/// OSDK_roomId, on a relay that takes spectators); members hear who comes and goes.
fn refresh_playing(srv: &Server) {
    let gs = groups(srv);
    let mut in_play: HashMap<u32, Vec<Arc<Player>>> = HashMap::new();
    {
        let gm = srv.gm.lock().unwrap();
        for g in gm.games.values() {
            let Some(room) = g.attr("OSDK_roomId").and_then(|r| r.parse::<u32>().ok()).filter(|r| *r != 0) else { continue };
            if g.data.game_state != GameState::IN_GAME || !crate::state::observers::spectatable(&srv.cfg, g) {
                continue;
            }
            in_play.entry(room).or_default().extend(g.members.iter().map(|m| &m.player).filter(|p| p.observer().is_none()).chain(g.joiners()).cloned());
        }
    }
    let mut guard = STATE.lock().unwrap();
    let r = &mut *guard;
    let ids: Vec<u32> = r.rooms.keys().copied().collect();
    for id in ids {
        let room = &r.rooms[&id];
        let mut want: HashMap<i64, Arc<Player>> = HashMap::new();
        for p in in_play.get(&id).into_iter().flatten() {
            if !room.members.iter().any(|(m, _)| m.user.blaze_id == p.user.blaze_id) {
                want.insert(p.user.blaze_id, p.clone());
            }
        }
        let added: Vec<(Arc<Player>, RoomMemberData)> = {
            let have = r.playing.entry(id).or_default();
            let new: Vec<Arc<Player>> = want.values().filter(|p| !have.contains_key(&p.user.blaze_id)).cloned().collect();
            new.into_iter().map(|p| {
                let d = member_data(&r.rooms[&id], &p);
                (p, d)
            }).collect()
        };
        let name = r.rooms[&id].data.name.clone().unwrap_or_default();
        let have = r.playing.get_mut(&id).unwrap();
        for (p, d) in added {
            log_info!("RoomsComponent", "room {id} \"{name}\": {} listed, in its match in progress", p.name);
            have.insert(p.user.blaze_id, (p, d));
        }
        let gone: Vec<i64> = have.keys().filter(|k| !want.contains_key(k)).copied().collect();
        for key in gone {
            let (p, _) = have.remove(&key).unwrap();
            if !r.rooms[&id].members.iter().any(|(m, _)| m.user.blaze_id == key) {
                log_info!("RoomsComponent", "room {id} \"{name}\": {} no longer listed (match over)", p.name);
            }
        }
        if r.playing.get(&id).is_some_and(|h| h.is_empty()) {
            r.playing.remove(&id);
        }
        sync(r, id, &gs);
    }
}

/// Out of the room; a host who goes hands it to the longest member, and a player's room that
/// empties goes away.
fn leave(srv: &Server, r: &mut Rooms, id: u32, p: &Arc<Player>, kicked: bool, tp: &HashSet<i64>, gs: &Groups) {
    let Some(room) = r.rooms.get_mut(&id) else { return };
    let Some(at) = room.members.iter().position(|(m, _)| m.user.blaze_id == p.user.blaze_id) else { return };
    room.members.remove(at);
    log_info!("RoomsComponent", "room {id} \"{}\": {} {} ({})", room.data.name.as_deref().unwrap_or(""), p.name,
        if kicked { "kicked" } else { "left" }, room.members.len());
    // The others hear it from sync, if they had them as a row.
    let own_left = RoomMemberRemoved { room_id: id, user_id: p.user.blaze_id };
    if room.data.is_user_created && room.members.is_empty() {
        log_info!("RoomsComponent", "room {id} \"{}\" closed (empty)", room.data.name.as_deref().unwrap_or(""));
        if let Some(pw) = r.rooms.remove(&id).and_then(|x| x.data.password).filter(|p| !p.is_empty()) {
            r.closed_passwords.insert(id, pw);
            // Old enough rooms' matches are long over.
            while r.closed_passwords.len() > 1000 {
                r.closed_passwords.pop_first();
            }
        }
        later(watchers(srv, r), N_ROOM_REMOVED, RoomRemoved { room_id: id });
    } else if room.data.host_user_id == p.user.blaze_id && !room.members.is_empty() {
        let host = room.members[0].0.clone();
        room.data.host_user_id = host.user.blaze_id;
        room.data.host_persona_name = Some(host.name.clone());
        log_info!("RoomsComponent", "room {id}: {} is the host now", host.name);
        later(players(room), N_HOST_TRANSFER, RoomHostTransfered { room_id: id, user_id: host.user.blaze_id });
    }
    if let Some(v) = r.shown.get_mut(&id) {
        v.remove(&p.user.blaze_id);
    }
    sync(r, id, gs);
    population_changed(srv, r, tp);
    later(vec![p.clone()], N_MEMBER_LEFT, own_left);
}

/// A player in a room is in no other: joining one leaves the last.
fn join(srv: &Server, r: &mut Rooms, id: u32, me: &Arc<Player>, tp: &HashSet<i64>, gs: &Groups) -> Result<JoinRoomResponse, Fail> {
    let room = &r.rooms[&id];
    let already = room.members.iter().any(|(m, _)| m.user.blaze_id == me.user.blaze_id);
    // Back from a match the room listed them in (playing): a member again.
    if let Some(h) = r.playing.get_mut(&id) {
        h.remove(&me.user.blaze_id);
    }
    let room = &r.rooms[&id];
    // A full room turns the player away before they leave the room they are in.
    if !already && room.members.len() as i64 >= room.data.capacity as i64 {
        return Err(Fail::Code(ERR_ROOM_FULL));
    }
    if let Some(current) = room_of(r, me).filter(|&c| c != id) {
        leave(srv, r, current, me, false, tp, gs);
    }
    let room = r.rooms.get_mut(&id).unwrap();
    if !already {
        let m = member_data(room, me);
        room.members.push((me.clone(), m));
        log_info!("RoomsComponent", "room {id} \"{}\": {} joined ({})", room.data.name.as_deref().unwrap_or(""), me.name, room.members.len());
    }
    // The joiner's game starts the room afresh: it hears of everyone it shows, the others of the
    // joiner if it is a row for them.
    let member = member_data(room, me);
    if let Some(v) = r.shown.get_mut(&id) {
        v.remove(&me.user.blaze_id);
    }
    sync(r, id, gs);
    population_changed(srv, r, tp);
    let room = &r.rooms[&id];
    // The game is in the room once it has heard of as many members as this answer counts: with more
    // than it is shown (one row a game), it gave up after 20 s ("the room you attempted to enter is
    // no longer available") and refused every later try.
    let mut room_data = snapshot(srv, room, None);
    room_data.population = 1 + r.shown.get(&id).and_then(|v| v.get(&me.user.blaze_id)).map_or(0, |v| v.len()) as u32;
    Ok(JoinRoomResponse {
        view_data: view(srv, r),
        category_data: r.categories[&room.data.category_id].clone(),
        room_data,
        member_data: member,
        failed_criteria: s(""),
        map_version: 1,
    })
}

// ---- what the rest of the server asks ----

/// Everyone in a room (the room chat).
pub fn players_of(room: u64) -> Vec<Arc<Player>> {
    STATE.lock().unwrap().rooms.get(&(room as u32)).map(players).unwrap_or_default()
}

/// A room's password ("" when it has none); None when there is no such room.
pub fn password_of(room: u64) -> Option<String> {
    let r = STATE.lock().unwrap();
    r.rooms.get(&(room as u32)).map(|x| x.data.password.clone().unwrap_or_default())
        .or_else(|| r.closed_passwords.get(&(room as u32)).cloned())
}

/// The members of the room this player is in (the audience of their session's game list).
pub fn room_mates(p: &Player) -> Vec<Arc<Player>> {
    let r = STATE.lock().unwrap();
    room_of(&r, p).map(|id| players(&r.rooms[&id])).unwrap_or_default()
}

/// The website's Lobbies: the rooms and who is in them (a password is only said to exist).
pub fn presence_snapshot() -> Vec<serde_json::Value> {
    let r = STATE.lock().unwrap();
    let mut rooms: Vec<&Room> = r.rooms.values().collect();
    rooms.sort_by_key(|x| (x.data.category_id, x.data.room_id));
    rooms.iter().map(|x| serde_json::json!({
        "name": x.data.name, "kind": if x.data.category_id == OTP_CATEGORY { "team_play" } else { "player" },
        "locked": x.data.password.as_deref().is_some_and(|p| !p.is_empty()), "capacity": x.data.capacity,
        "host": x.data.host_persona_name,
        "members": x.members.iter().map(|(p, _)| p.name.clone()).filter(|n| !n.is_empty()).collect::<Vec<_>>(),
    })).collect()
}

/// A player who signs off leaves their room and the room list.
pub fn player_left(srv: &Server, p: &Arc<Player>) {
    let tp = team_play(srv);
    let gs = groups(srv);
    let mut r = STATE.lock().unwrap();
    r.watchers.remove(&p.user.blaze_id);
    if let Some(id) = room_of(&r, p) {
        leave(srv, &mut r, id, p, false, &tp, &gs);
    }
}

// ---- commands ----

fn code(e: u32) -> Fail {
    Fail::Code(e)
}

/// The room list opens (UPDT 1) or closes (0).
pub fn select_view_updates(srv: &Arc<Server>, conn: &Conn, req: &Struct) -> Answer {
    let q = SelectViewUpdatesRequest::from_struct(req)?;
    let me = signed_in(srv, conn)?;
    log_info!("RoomsComponent", "{}: selectViewUpdates {}", me.name, q.updates);
    let mut r = STATE.lock().unwrap();
    if q.updates == 0 {
        r.watchers.remove(&me.user.blaze_id);
    } else {
        r.watchers.insert(me.user.blaze_id);
        later(vec![me], N_VIEW_ADDED, view(srv, &r));
    }
    Ok(Struct::new())
}

/// The view's categories, then its rooms, after the answer.
pub fn select_category_updates(srv: &Arc<Server>, conn: &Conn, req: &Struct) -> Answer {
    let q = SelectCategoryUpdatesRequest::from_struct(req)?;
    let me = signed_in(srv, conn)?;
    log_info!("RoomsComponent", "{}: selectCategoryUpdates view {}", me.name, q.view_id);
    if q.view_id != VIEW_ID {
        return Err(code(ERR_UNKNOWN_VIEW));
    }
    let tp = team_play(srv);
    let mut r = STATE.lock().unwrap();
    r.watchers.insert(me.user.blaze_id);
    let categories: Vec<RoomCategoryData> = r.categories.values().cloned().collect();
    let rooms: Vec<RoomData> = r.rooms.values().map(|x| snapshot(srv, x, Some(&tp))).collect();
    tokio::spawn(async move {
        tokio::time::sleep(LATER).await;
        for c in &categories {
            me.conn.notify(ROOMS, N_CATEGORY_ADDED, c, false);
        }
        for x in &rooms {
            me.conn.notify(ROOMS, N_ROOM_ADDED, x, false);
        }
    });
    Ok(SelectCategoryUpdatesResponse { view_id: VIEW_ID }.to_struct())
}

pub fn get_views(srv: &Server, conn: &Conn) -> Answer {
    log_info!("RoomsComponent", "{}: getViews", signed_in(srv, conn)?.name);
    Ok(Struct::new())
}

pub fn join_room(srv: &Arc<Server>, conn: &Conn, req: &Struct) -> Answer {
    let q = JoinRoomRequest::from_struct(req)?;
    let me = signed_in(srv, conn)?;
    log_info!("RoomsComponent", "{}: joinRoom {} (category {}, invited {})", me.name, q.room_id, q.category_id, q.is_user_invited);
    let tp = team_play(srv);
    let gs = groups(srv);
    let mut r = STATE.lock().unwrap();
    // A room by its id, else (the game's Team Play community play) the category's first with space.
    let id = Some(q.room_id).filter(|&i| i != 0 && r.rooms.contains_key(&i))
        .or_else(|| (q.room_id == 0 && q.category_id != 0).then(|| r.rooms.values()
            .find(|x| x.data.category_id == q.category_id && (x.members.len() as i64) < x.data.capacity as i64).map(|x| x.data.room_id)).flatten())
        .ok_or(code(ERR_NOT_FOUND))?;
    let room = &r.rooms[&id];
    if room.data.banned_users.as_ref().is_some_and(|b| b.contains(&me.user.blaze_id)) {
        return Err(code(ERR_JOIN_BANNED));
    }
    // An invite does not bypass the password (C# let `is_user_invited` alone in: the review's room
    // invite password bypass).
    let password = room.data.password.as_deref().unwrap_or("");
    if !password.is_empty() && password != q.password.as_deref().unwrap_or("") && room.data.host_user_id != me.user.blaze_id {
        return Err(code(ERR_JOIN_WRONG_PASSWORD));
    }
    Ok(join(srv, &mut r, id, &me, &tp, &gs)?.to_struct())
}

pub fn leave_room(srv: &Arc<Server>, conn: &Conn, req: &Struct) -> Answer {
    let q = LeaveRoomRequest::from_struct(req)?;
    let me = signed_in(srv, conn)?;
    log_info!("RoomsComponent", "{}: leaveRoom {}", me.name, q.room_id);
    let tp = team_play(srv);
    let gs = groups(srv);
    let mut r = STATE.lock().unwrap();
    let id = Some(q.room_id).filter(|i| r.rooms.contains_key(i)).or_else(|| room_of(&r, &me)).ok_or(code(ERR_NOT_MEMBER))?;
    let answer = LeaveRoomResponse { room_id: id, category_id: r.rooms[&id].data.category_id };
    leave(srv, &mut r, id, &me, false, &tp, &gs);
    Ok(answer.to_struct())
}

/// Create Room: a player's own Team Play room in the player rooms category, which they host.
pub fn create_room(srv: &Arc<Server>, conn: &Conn, req: &Struct) -> Answer {
    let q = CreateRoomRequest::from_struct(req)?;
    let me = signed_in(srv, conn)?;
    let mut name = q.name.as_deref().unwrap_or("").trim().to_string();
    let attribs: Vec<String> = q.room_attributes.iter().flatten().map(|(k, v)| format!("{k}={v}")).collect();
    log_info!("RoomsComponent", "{}: createRoom \"{name}\" (category {}, capacity {}, attribs {})", me.name, q.category_id, q.capacity, attribs.join(","));
    let tp = team_play(srv);
    let gs = groups(srv);
    let mut r = STATE.lock().unwrap();
    if name.is_empty() {
        return Err(code(ERR_CREATE_BLANK_NAME));
    }
    if let Some((cut, _)) = name.char_indices().nth(32) {
        name.truncate(cut);
    }
    if r.rooms.values().any(|x| x.data.name.as_deref().is_some_and(|n| n.to_lowercase() == name.to_lowercase())) {
        return Err(code(ERR_CREATE_DUPLICATE_NAME));
    }
    if r.rooms.values().filter(|x| x.data.is_user_created).count() >= MAX_USER_ROOMS {
        return Err(code(ERR_CREATE_MAX_ROOMS));
    }
    let category = if r.categories.get(&q.category_id).is_some_and(|c| c.is_user_created) { q.category_id } else { USER_CATEGORY };
    let capacity = (if q.capacity <= 0 { USER_ROOM_CAPACITY } else { q.capacity }).clamp(2, USER_ROOM_CAPACITY);
    // Every player room is a Team Play room, whatever mode Create Room was left on.
    let mut attributes = sorted(q.room_attributes).unwrap_or_default();
    for (k, v) in room_meta("3") {
        set_attr(&mut attributes, &k, v);
    }
    let id = add_room(&mut r, category, &name, capacity, Some(&me), q.password.as_deref().unwrap_or(""), attributes);
    log_info!("RoomsComponent", "room {id} \"{name}\" made by {}", me.name);
    let listed = snapshot(srv, &r.rooms[&id], Some(&tp));
    let others: Vec<Arc<Player>> = watchers(srv, &r).into_iter().filter(|p| p.user.blaze_id != me.user.blaze_id).collect();
    later(others, N_ROOM_ADDED, listed);
    let j = join(srv, &mut r, id, &me, &tp, &gs)?;
    Ok(CreateRoomResponse { view_data: j.view_data, category_data: j.category_data, room_data: j.room_data, member_data: j.member_data }.to_struct())
}

fn hosted(r: &Rooms, id: u32, me: &Player) -> Result<(), Fail> {
    let room = r.rooms.get(&id).ok_or(code(ERR_NOT_FOUND))?;
    if room.data.host_user_id != me.user.blaze_id { Err(code(ERR_NO_PERMISSION)) } else { Ok(()) }
}

fn member(r: &Rooms, id: u32, user: i64) -> Result<Arc<Player>, Fail> {
    r.rooms[&id].members.iter().find(|(p, _)| p.user.blaze_id == user).map(|(p, _)| p.clone()).ok_or(code(ERR_MEMBER_NOT_FOUND))
}

pub fn kick_user(srv: &Arc<Server>, conn: &Conn, req: &Struct) -> Answer {
    let q = KickUserRequest::from_struct(req)?;
    let me = signed_in(srv, conn)?;
    let tp = team_play(srv);
    let gs = groups(srv);
    let mut r = STATE.lock().unwrap();
    hosted(&r, q.room_id, &me)?;
    let target = member(&r, q.room_id, q.user_id)?;
    let room = r.rooms.get_mut(&q.room_id).unwrap();
    let banned = room.data.banned_users.get_or_insert_with(Vec::new);
    if q.ban_user && !banned.contains(&q.user_id) {
        banned.push(q.user_id);
    }
    later(players(room), N_KICK, RoomMemberKicked { room_id: q.room_id, user_id: q.user_id });
    leave(srv, &mut r, q.room_id, &target, true, &tp, &gs);
    Ok(Struct::new())
}

pub fn transfer_room_host(srv: &Arc<Server>, conn: &Conn, req: &Struct) -> Answer {
    let q = TransferRoomHostRequest::from_struct(req)?;
    let me = signed_in(srv, conn)?;
    let gs = groups(srv);
    let mut r = STATE.lock().unwrap();
    hosted(&r, q.room_id, &me)?;
    let target = member(&r, q.room_id, q.user_id)?;
    let room = r.rooms.get_mut(&q.room_id).unwrap();
    room.data.host_user_id = target.user.blaze_id;
    room.data.host_persona_name = Some(target.name.clone());
    later(players(room), N_HOST_TRANSFER, RoomHostTransfered { room_id: q.room_id, user_id: target.user.blaze_id });
    // The host is their game's row.
    sync(&mut r, q.room_id, &gs);
    Ok(Struct::new())
}

pub fn set_room_attributes(srv: &Arc<Server>, conn: &Conn, req: &Struct) -> Answer {
    let q = SetRoomAttributesRequest::from_struct(req)?;
    let me = signed_in(srv, conn)?;
    let mut r = STATE.lock().unwrap();
    let room = r.rooms.get_mut(&q.room_id).ok_or(code(ERR_NOT_FOUND))?;
    if !room.members.iter().any(|(p, _)| p.user.blaze_id == me.user.blaze_id) {
        return Err(code(ERR_NOT_MEMBER));
    }
    // The server's own metadata stays, and a room holds at most 64 keys.
    let a = room.data.attributes.get_or_insert_with(Vec::new);
    for (k, v) in q.room_attributes.unwrap_or_default() {
        if a.iter().any(|(x, _)| *x == k) || a.len() < MAX_ROOM_ATTRIBUTES {
            set_attr(a, &k, v);
        }
    }
    for (k, v) in room_meta("3") {
        set_attr(a, &k, v);
    }
    let set = RoomAttributesSet { room_id: q.room_id, room_attributes: Some(a.clone()) };
    later(players(room), N_ROOM_ATTRIBUTES, set);
    Ok(Struct::new())
}

pub fn set_member_attributes(srv: &Arc<Server>, conn: &Conn, req: &Struct) -> Answer {
    let q = RoomsSetMemberAttributesRequest::from_struct(req)?;
    let me = signed_in(srv, conn)?;
    let mut r = STATE.lock().unwrap();
    let room = r.rooms.get_mut(&q.room_id).ok_or(code(ERR_NOT_FOUND))?;
    let who = if q.blaze_id != 0 { q.blaze_id } else { me.user.blaze_id };
    if who != me.user.blaze_id && room.data.host_user_id != me.user.blaze_id {
        return Err(code(ERR_NO_PERMISSION));
    }
    let m = room.members.iter_mut().find(|(p, _)| p.user.blaze_id == who).ok_or(code(ERR_MEMBER_NOT_FOUND))?;
    let a = m.1.member_attributes.get_or_insert_with(Vec::new);
    for (k, v) in q.member_attributes.unwrap_or_default() {
        set_attr(a, &k, v);
    }
    let set = MemberAttributesSet { room_id: q.room_id, blaze_id: who, member_attributes: Some(a.clone()) };
    later(players(room), N_MEMBER_ATTRIBUTES, set);
    Ok(Struct::new())
}

pub fn lookup_room_data(srv: &Server, req: &Struct) -> Answer {
    let q = LookupRoomDataRequest::from_struct(req)?;
    let tp = team_play(srv);
    let r = STATE.lock().unwrap();
    let list = q.room_id_list.unwrap_or_default().iter().filter_map(|id| r.rooms.get(id)).map(|x| snapshot(srv, x, Some(&tp))).collect();
    Ok(LookupRoomDataList { room_data_list: Some(list) }.to_struct())
}

pub fn check_entry_criteria() -> Answer {
    Ok(CheckEntryCriteriaResponse::default().to_struct())
}
