// The player's own club (its members, requests and settings, or the ways into one), any other club, and the Performance Tracker.
window.EashlClub = (() => {
  "use strict";
  const { esc } = window.HutCards, R = window.EashlRules;
  let api = null, mine = null, other = null, track = null, position = "9";
  const REGIONS = ["Canada West", "Canada Prairies", "Canada Central", "Canada East", "USA West", "USA Southwest", "USA Midwest", "USA Southeast", "USA Northeast", "Europe West", "Europe East", "Europe South", "Europe North", "Europe Central", "Australia"];
  const TEAMS = ["Anaheim Ducks", "Winnipeg Jets", "Boston Bruins", "Buffalo Sabres", "Calgary Flames", "Carolina Hurricanes", "Chicago Blackhawks", "Colorado Avalanche", "Columbus Blue Jackets", "Dallas Stars", "Detroit Red Wings", "Edmonton Oilers", "Florida Panthers", "Los Angeles Kings", "Minnesota Wild", "Montreal Canadiens", "Nashville Predators", "New Jersey Devils", "New York Islanders", "New York Rangers", "Ottawa Senators", "Philadelphia Flyers", "Utah Mammoth", "Pittsburgh Penguins", "St. Louis Blues", "San Jose Sharks", "Tampa Bay Lightning", "Toronto Maple Leafs", "Vancouver Canucks", "Washington Capitals", "Seattle Kraken", "Vegas Golden Knights"];
  const ROLES = { owner: "Owner", gm: "Manager", member: "Member" };
  const player = (n) => `<a href="player/${encodeURIComponent(n)}">${esc(n)}</a>`;
  const signed = (n) => (n > 0 ? `+${n}` : `${n}`), rate = (part, all, digits = 1) => (all ? `${((100 * part) / all).toFixed(digits)}%` : "–");
  const grade = (g, games) => (games && g != null ? R.letter(g) : "–");
  const button = (what, text, line = true, more = "") => `<button type="button" class="pill${line ? " line" : ""}" data-do="${what}" ${more}>${text}</button>`;

  async function load() { const r = await api.own("mine"); if (!r.ok) throw r.status; mine = r.data; }
  async function act(body) {
    const r = await api.own("act", body);
    if (!r.ok) return api.why(r);
    mine = r.data; api.hero(); api.draw();
    return "";
  }
  const told = async (body) => { const no = await act(body); if (no) api.popup(`<h3>That didn't work</h3><p class="about">${esc(no)}</p>`, null); return no; };

  // --- A club, for its members and for others ---
  const head = (c, extra = "") => `<div class="club-head">${api.logo(c.team, c.abbr || c.name)}<div><h2>${esc(c.name)}</h2><p><span class="abbr">${esc(c.abbr || "")}</span>${esc([REGIONS[c.region - 1], EashlBoard.DOORS[c.door] + (c.password ? ", with a password" : "")].filter(Boolean).join(" \u00b7 "))}</p>${c.about ? `<p>${esc(c.about)}</p>` : ""}</div>${extra}</div>
    <dl class="stats"><div><dt>Record</dt><dd>${c.record.join("-")}</dd><small>this season</small></div><div><dt>Members</dt><dd>${c.members}</dd><small>of ${c.most}</small></div>
      <div><dt>Last game</dt><dd>${c.last_game ? esc({ W: "Won", L: "Lost", O: "Lost" }[String(c.last_game.result)[0]] || "Played") : "–"}</dd><small>${c.last_game ? `${c.last_game.against ? `against ${esc(c.last_game.against)}, ` : ""}${api.ago(c.last_game.at)}` : "No club games yet"}</small></div></dl>`;
  function roster(c, role) {
    const order = { owner: 0, gm: 1, member: 2 }, list = c.roster.slice().sort((a, b) => order[a.role] - order[b.role] || a.since - b.since);
    const can = (m) => !api.isMe(m.name) && role && m.role !== "owner" && (role === "owner" || (role === "gm" && m.role === "member"));
    return `<div class="table-box"><table><caption class="sr">Members</caption><thead><tr><th class="l">Member</th><th class="l">Role</th><th><abbr title="Games played as a skater">GP</abbr></th><th><abbr title="Goals">G</abbr></th><th><abbr title="Assists">A</abbr></th><th class="sm"><abbr title="Plus/minus">+/-</abbr></th><th class="sm"><abbr title="Overall grade of the last 10 games">Grade</abbr></th><th class="md"><abbr title="Goalie's wins, losses and overtime losses">In net</abbr></th><th class="md"><abbr title="Save percentage">SV%</abbr></th>${role && role !== "member" ? `<th><span class="sr">Change</span></th>` : ""}</tr></thead><tbody>${list.map((m) => { const s = m.skater, g = m.goalie; return `<tr class="still${api.isMe(m.name) ? " me" : ""}"><td class="l named-cell">${m.online ? `<span class="dot" title="Online"></span>` : ""}${player(m.name)}</td><td class="l">${ROLES[m.role]}</td><td>${s ? s.gp : 0}</td><td class="strong">${s ? s.g : 0}</td><td class="strong">${s ? s.a : 0}</td><td class="sm">${s ? signed(s.pm) : 0}</td><td class="sm">${s ? grade(s.rating, s.gp) : "–"}</td><td class="md">${g?.gp ? `${g.w}-${g.l}-${g.otl}` : "–"}</td><td class="md">${g?.gp ? rate(g.saves, g.shots) : "–"}</td>${role && role !== "member" ? `<td>${can(m) ? button("member", "Manage", true, `data-player="${esc(m.name)}" data-key="m-${esc(m.name)}"`) : ""}</td>` : ""}</tr>`; }).join("")}</tbody></table></div>`;
  }
  const wait = (title, list, buttons, name) => (list?.length ? `<section class="part"><h3>${title}</h3><ul class="asks">${list.map((m) => `<li><span><b>${name(m)}</b><small>${api.ago(m.at)}</small></span>${buttons(m)}</li>`).join("")}</ul></section>` : "");

  function draw() {
    if (!mine) return;
    api.frame("club", `<div data-body></div>`);
    const c = mine.club, role = mine.role, boss = role === "owner" || role === "gm";
    if (!c) {
      return api.body(`${wait("You're invited", mine.invitations, (m) => button("accept", "Join", false, `data-message="${m.id}"`) + button("decline", "Decline", true, `data-message="${m.id}"`), (m) => `<a href="eashl/clubs/${m.club}" data-go>${esc(m.club_name)}</a>`)}
        ${wait("You asked to join", mine.asked, (m) => button("withdraw", "Take it back", true, `data-message="${m.id}"`), (m) => `<a href="eashl/clubs/${m.club}" data-go>${esc(m.club_name)}</a>`)}
        <div class="two ways-in"><section class="note"><h3>Make a club</h3><p>Name it, pick its uniform and region, and invite who you like. It's in the game the moment you make it.</p>${button("create", "Create a club", false, 'data-key="create"')}</section>
        <section class="note"><h3>Join a club</h3><p>Look for one by name. Some take anyone, some want to be asked first.</p><a class="pill" href="eashl/clubs" data-go>Find a club</a></section></div>`);
    }
    api.body(`${head(c, `<div class="club-do">${boss ? button("invite", "Invite a player", false, 'data-key="invite"') + button("settings", "Club settings", true, 'data-key="settings"') : ""}${button("leave", "Leave club", true, 'data-key="leave"')}${role === "owner" && c.members > 1 ? button("disband", "Disband", true, 'data-key="disband"') : ""}</div>`)}
      ${boss ? wait("Asking to join", mine.requests, (m) => button("let_in", "Let in", false, `data-message="${m.id}"`) + button("turn_away", "Turn away", true, `data-message="${m.id}"`), (m) => player(m.from)) : ""}
      <section class="part"><h3>Members</h3>${roster(c, role)}</section>
      ${boss ? wait("Invited", mine.invited, (m) => button("uninvite", "Take it back", true, `data-message="${m.id}"`), (m) => player(m.to)) : ""}`);
  }
  const one = {
    every: 30000,
    load: async () => { const id = api.at().id; other = null; const c = await api.get(`eashl/club/${id}`); if (id === api.at().id) other = c; },
    draw: () => {
      if (!other) return;
      api.frame("one", `<div data-body></div>`);
      const c = other, mineToo = mine?.club?.id === c.id, asked = mine?.asked?.find((m) => m.club === c.id), invited = mine?.invitations?.find((m) => m.club === c.id);
      const way = !api.me() ? `<a class="pill" href="./#signin">Sign in to join</a>` : mineToo ? `<a class="pill" href="eashl/club" data-go>This is your club</a>` : !mine || mine.club ? "" : invited ? button("accept", "Accept the invitation", false, `data-message="${invited.id}"`)
        : asked ? button("withdraw", "Take back your request", true, `data-message="${asked.id}"`) : c.members >= c.most ? `<span class="fine">This club is full.</span>` : c.door === "open" ? button("join", "Join this club", false) : c.door === "ask" ? button("ask", "Ask to join", false) : `<span class="fine">Only by invitation.</span>`;
      api.body(`<a class="back" href="eashl/clubs" data-go><svg class="ic" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"><path d="M15 5l-7 7 7 7"/></svg>Clubs</a>${head(c, `<div class="club-do">${way}</div>`)}<section class="part"><h3>Members</h3>${roster(c)}</section>`);
    },
  };

  // --- Forms ---
  const doors = (v) => `<fieldset class="ways"><legend>Who can join</legend>${Object.entries({ open: "Anyone", ask: "Players ask, managers answer", invite: "Only who you invite" }).map(([k, t]) => `<label><input type="radio" name="door" value="${k}"${k === v ? " checked" : ""}>${t}</label>`).join("")}</fieldset>`;
  function form(c) {
    const team = c ? c.team : 0, teams = TEAMS.map((n, i) => [i, n]).sort((a, b) => a[1].localeCompare(b[1]));
    api.popup(`<h3>${c ? "Club settings" : "Create a club"}</h3><form class="names" data-form>
      ${c ? "" : `<label>Name<input name="name" minlength="5" maxlength="25" required autocomplete="off"><small>5 to 25 characters. It can't be changed later.</small></label>`}
      <div class="pair"><label>Abbreviation<input name="abbr" value="${esc(c?.abbr || "")}" maxlength="3" pattern="[A-Za-z0-9]{1,3}" required autocomplete="off"></label>
      <label>Region<select name="region" required>${c?.region ? "" : `<option value="">Pick one</option>`}${REGIONS.map((n, i) => `<option value="${i + 1}"${c?.region === i + 1 ? " selected" : ""}>${n}</option>`).join("")}</select></label></div>
      <label>Uniform<span class="uniform"><span data-logo>${api.logo(team, "")}</span><select name="team">${c && !TEAMS[team] ? `<option value="${team}" selected>The one from the game</option>` : ""}${teams.map(([i, n]) => `<option value="${i}"${i === team ? " selected" : ""}>${n}</option>`).join("")}</select></span></label>
      <label>About<input name="about" value="${esc(c?.about || "")}" maxlength="64" autocomplete="off"></label>${doors(c?.door || "ask")}
      <p class="said" data-said hidden></p><button class="pill wide">${c ? "Save" : "Create the club"}</button></form>`, async (f, x) => {
      if (!x) return;
      const b = f.querySelector("button.wide");
      b.disabled = true;
      const no = await act({ do: c ? "settings" : "create", ...x, team: +x.team, region: +x.region });
      b.disabled = false;
      no ? api.said(no) : api.sheet.close();
    });
  }
  function manage(name) {
    const m = mine.club.roster.find((x) => x.name === name), owner = mine.role === "owner";
    api.popup(`<h3>${esc(name)}</h3><p class="about">${ROLES[m.role]}</p><p class="said" data-said hidden></p><div class="stack">${m.role === "member" ? button("promote", "Make a manager") : owner ? button("demote", "Make a member again") : ""}${owner ? button("transfer", "Hand the club over") : ""}${button("remove", "Remove from the club")}</div>`, async (b) => {
      const what = b.dataset.do;
      const ask = { transfer: [`Make ${name} the owner?`, "You become a manager. Only the new owner can give the club back.", "Hand it over"], remove: [`Remove ${name}?`, "They can join again only the way anyone can.", "Remove"] }[what];
      if (ask) return api.sure(...ask, () => act({ do: what, player: name }));
      const no = await act({ do: what, player: name });
      no ? api.said(no) : api.sheet.close();
    });
  }
  function leave() {
    const c = mine.club, alone = c.members === 1, heir = mine.role === "owner" && !alone;
    api.sure(`Leave ${c.name}?`, alone ? "You're its only member: the club and its record are gone for good." : heir ? "The club goes to a manager, or to who has been in it the longest." : "You can join another club right away.", alone ? "Leave and delete the club" : "Leave", () => act({ do: "leave" }));
  }
  const DO = {
    create: () => form(null), settings: () => form(mine.club), leave, member: (b) => manage(b.dataset.player),
    disband: () => api.sure(`Disband ${mine.club.name}?`, "Every member is out, and the club and its record are gone for good.", "Disband the club", () => act({ do: "disband" })),
    invite: () => api.popup(`<h3>Invite a player</h3><form class="names" data-form><label>Their RinkSide name<input name="player" required maxlength="30" autocomplete="off"></label><p class="said" data-said hidden></p><button class="pill wide">Invite</button></form>`, async (f, x) => { if (!x) return; const no = await act({ do: "invite", player: x.player.trim() }); no ? api.said(no) : api.sheet.close(); }),
    join: () => enter("join"), ask: () => enter("ask"),
  };
  /** Into the club on the page, by its password if it has one. */
  function enter(what) {
    const c = other;
    const done = async (body) => { const no = await act({ do: what, club: c.id, ...body }); if (!no) { if (what === "join") api.go("eashl/club"); else api.refresh(); } return no; };
    if (!c.password) return done({}).then((no) => { if (no) api.popup(`<h3>That didn't work</h3><p class="about">${esc(no)}</p>`, null); });
    api.popup(`<h3>${esc(c.name)} has a password</h3><form class="names" data-form><label>Password<input name="password" required autocomplete="off"></label><p class="said" data-said hidden></p><button class="pill wide">${what === "join" ? "Join" : "Ask to join"}</button></form>`, async (f, x) => { if (!x) return; const no = await done(x); no ? api.said(no) : api.sheet.close(); });
  }

  // --- Performance Tracker ---
  const SPOTS = [["9", "All skaters"], ["4", "Center"], ["3", "Left Wing"], ["5", "Right Wing"], ["1", "Defense"], ["0", "Goalie"]];
  const PREFIX = { 9: "Skater", 4: "C", 3: "LW", 5: "RW", 1: "D", 0: "Goalie" };
  function drawTracker() {
    if (!track) return;
    api.frame("tracker", `<div data-body></div>`);
    const s = track.positions[position], g = track.grades, inNet = position === "0", games = inNet ? s.GoalieGamesPlayed : s.SkaterGamesPlayed;
    const per = (n) => (games ? (n / games).toFixed(2) : "–");
    const clock = (m) => (m ? (60 * s.ShotsAgainst - 60 * s.Saves) / m : null);
    const box = (rows) => `<dl class="sums">${rows.map(([k, v, more]) => `<div><dt>${k}</dt><dd>${v}${more ? ` <small>${more}</small>` : ""}</dd></div>`).join("")}</dl>`;
    const parts = inNet ? [["Results", [["Games", s.GoalieGamesPlayed], ["Wins", s.GoalieWins], ["Losses", s.GoalieLosses], ["Overtime losses", s.OvertimeLosses], ["Shutouts", s.Shutouts], ["Shutout periods", s.ShutoutPeriods]]],
      ["Saves", [["Shots against", api.num(s.ShotsAgainst)], ["Saves", api.num(s.Saves), rate(s.Saves, s.ShotsAgainst)], ["Goals against average", clock(s.GoalieMinutes)?.toFixed(2) ?? "–"], ["Desperation saves", s.DesperationSaves]]],
      ["One on one", [["Breakaway saves", s.BreakawaySaves, `of ${s.BreakawayShots}`], ["Penalty shot saves", s.PenaltyShotSaves, `of ${s.PenaltyShots}`]]]]
      : [["Scoring", [["Goals", api.num(s.Goals), `${per(s.Goals)} a game`], ["Assists", api.num(s.Assists), `${per(s.Assists)} a game`], ["Points", api.num(s.Goals + s.Assists), `${per(s.Goals + s.Assists)} a game`], ["Shots", api.num(s.Shots), `${rate(s.Goals, s.Shots)} in`], ["Good shots", api.num(s.GoodShots)], ["Power play goals", s.PowerplayGoals], ["Shorthanded goals", s.ShorthandedGoals], ["Game winners", s.GameWinningGoals], ["Goals off a screen", s.GoalsScreeningGoalie]]],
        ["Results", [["Games", api.num(s.SkaterGamesPlayed)], ["Wins", api.num(s.SkaterWins), rate(s.SkaterWins, games)], ["Losses", api.num(s.SkaterLosses)], ["Plus/minus", signed(s.PlusMinus)]]],
        ["With the puck", [["Dekes", api.num(s.SuccessfulDekes), `of ${api.num(s.DekeAttempts)}`], ["Faceoffs won", api.num(s.FaceoffWins), `${rate(s.FaceoffWins, s.Faceoffs)}`], ["Turnovers", api.num(s.Turnovers)], ["Offsides", s.Offsides]]],
        ["Without it", [["Hits", api.num(s.Hits), `${per(s.Hits)} a game`], ["Takeaways", api.num(s.Takeaways)], ["Blocked shots", api.num(s.BlockedShots)], ["Penalty minutes", api.num(s.PenaltyMinutes)], ["Fights won", s.FightsWon, `of ${s.Fights}`]]]];
    const grades = [["Overall", "Overall"], ["Position", "Position"], ["Team play", "TeamPlay"], ["Stats", "Stats"]].map(([n, k]) => [n, g[`Rating_${PREFIX[position]}_${k}`]]);
    api.body(`<div class="picks spots" role="group" aria-label="Position">${SPOTS.map(([v, n]) => `<button type="button" data-spot="${v}" data-key="spot${v}" aria-pressed="${v === position}">${n}</button>`).join("")}</div>
      <dl class="stats grades">${grades.map(([n, v]) => `<div><dt>${n}</dt><dd>${grade(v, games)}</dd><small>last 10 games</small></div>`).join("")}</dl>
      ${games ? `<div class="tracker">${parts.map(([t, rows]) => `<section><h4>${t}</h4>${box(rows)}</section>`).join("")}</div>` : `<p class="note">No EASHL games at this position yet.</p>`}`);
  }
  const tracker = { every: 60000, draw: drawTracker, load: async () => { const r = await api.own("tracker"); if (!r.ok) throw r.status; track = r.data; } };

  function setup(a) {
    api = a;
    api.view.addEventListener("click", async (e) => {
      const b = e.target.closest("button");
      if (!b) return;
      if (b.dataset.spot) { position = b.dataset.spot; return drawTracker(); }
      const what = b.dataset.do;
      if (!what) return;
      if (DO[what]) return DO[what](b);
      b.disabled = true;
      if (await told({ do: what, message: +b.dataset.message })) b.disabled = false;
      else if (what === "accept") api.go("eashl/club");
    });
    api.sheet.addEventListener("input", (e) => { const l = e.target.name === "team" && api.sheet.querySelector("[data-logo]"); if (l) l.innerHTML = api.logo(+e.target.value, ""); });
  }
  const summary = () => (mine ? { name: mine.club?.name, role: mine.club ? ROLES[mine.role].toLowerCase() : "", waiting: (mine.requests || mine.invitations || []).length } : null);
  return { setup, summary, one, tracker, mine: { load, draw, every: 10000 }, forget: () => { mine = track = null; } };
})();
