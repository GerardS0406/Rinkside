// The EASHL page's public side: the players' leaderboard, and the clubs' standings with their last games.
window.EashlBoard = (() => {
  "use strict";
  const { esc } = window.HutCards;
  let api = null;
  const $ = (s) => api.view.querySelector(s);
  const signed = (n) => (n > 0 ? `+${n}` : `${n}`);
  const GLASS = `<svg class="ic" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><circle cx="11" cy="11" r="7"/><path d="M20 20l-4-4"/></svg>`;
  const PERIODS = [["week", "This week"], ["month", "This month"], ["all", "All time"]];
  const COLS = {
    skaters: [["games", "GP", "Games played"], ["goals", "G", "Goals"], ["assists", "A", "Assists"], ["points", "PTS", "Points"], ["ppg", "P/GP", "Points per game"], ["plus_minus", "+/-", "Plus/minus"], ["wins", "W", "Wins"]],
    goalies: [["games", "GP", "Games played"], ["wins", "W", "Wins"], ["losses", "L", "Losses"], ["otl", "OTL", "Overtime losses"], ["save_pct", "SV%", "Save percentage"], ["gaa", "GAA", "Goals against average"], ["shutouts", "SO", "Shutouts"]],
  };
  // The board each list comes from, and the column it is already sorted by (the server weighs the games played).
  const LISTS = { skaters: ["ClubPlayerPointsLB", "ppg"], goalies: ["ClubGoalieSavesLB", "save_pct"] };
  const PAGE = 50;
  const pros = { period: "all", group: "skaters", by: "ppg", worst: false, shown: PAGE, q: "", data: null };
  const picks = (name, list, value) => `<div class="picks" role="group">${list.map(([v, t]) => `<button type="button" data-${name}="${v}" aria-pressed="${v === value}">${t}</button>`).join("")}</div>`;
  // The leaderboards' first three, by lower-cased name: their place, for the name's glow.
  let leaders = {};
  const player = (n) => `<a class="name${leaders[n.toLowerCase()] ? ` lead lead-${leaders[n.toLowerCase()]}` : ""}" href="player/${encodeURIComponent(n)}">${esc(n)}</a>`;

  // Everyone by the picked column with their place in it, which stays theirs when the order is turned round or a name is looked for.
  function sorted() {
    const { by, group, data } = pros, most = group === "goalies" ? "wins" : "points";
    // An average of a few games says little: these goalies come after the others either way.
    const few = (p) => (by === "gaa" || by === "save_pct") && p.games < data.min_games;
    const list = by === LISTS[group][1] ? data.players.slice() : data.players.slice().sort((x, y) => few(x) - few(y)
      || (by === "gaa" ? x.gaa - y.gaa : y[by] - x[by]) || y[most] - x[most] || x.games - y.games || (x.name < y.name ? -1 : 1));
    const placed = list.map((p, i) => ({ p, place: i + 1 }));
    return pros.worst ? [...placed.filter(({ p }) => !few(p)).reverse(), ...placed.filter(({ p }) => few(p))] : placed;
  }
  function drawPlayers() {
    api.frame("players", `<div class="filters"><label class="field"><span class="sr">Find a player or club</span>${GLASS}<input data-find autocomplete="off" spellcheck="false" placeholder="Find a player or club"></label>
      <select data-sort aria-label="Sort by"></select></div><div class="board-picks"><div data-periods></div><div data-groups></div></div><div data-body></div>`);
    const { by, group, data, worst, q } = pros, cols = COLS[group];
    $("[data-periods]").innerHTML = picks("period", PERIODS, pros.period);
    $("[data-groups]").innerHTML = picks("group", [["skaters", "Skaters"], ["goalies", "Goalies"]], group);
    $("[data-find]").value = q;
    $("[data-sort]").innerHTML = cols.map(([k, , full]) => `<option value="${k}"${k === by ? " selected" : ""}>${full}</option>`).join("");
    if (!data) return api.body(`<p class="note">Loading the leaderboard.</p>`);
    const f = q.trim().toLowerCase(), list = sorted().filter(({ p }) => !f || p.name.toLowerCase().includes(f) || (p.club || "").toLowerCase().includes(f));
    const cls = (k) => (k === by || k === "games" ? "" : " class=\"sm\"");
    // A low goals against average is the best one: best first is upwards there.
    const order = (by === "gaa") === worst ? "descending" : "ascending";
    const why = by === "ppg" ? "Ranked by points per game. The more games you play, the more your average counts."
      : by === "gaa" || by === "save_pct" ? `Goalies with fewer than ${data.min_games} games are listed under the others.` : "";
    api.body(list.length ? `<div class="table-box"><table><caption class="sr">EASHL players, best first. Select a player to open their profile.</caption><thead><tr><th class="l">#</th><th class="l">Player</th>${cols.map(([k, t, full]) =>
      `<th${cls(k)}${k === by ? ` aria-sort="${order}"` : ""}><button type="button" data-by="${k}"><abbr title="${full}">${t}</abbr></button></th>`).join("")}</tr></thead><tbody>${list.slice(0, pros.shown).map(({ p, place }) =>
      `<tr data-player="${esc(p.name)}"${api.isMe(p.name) ? ' class="me"' : ""}><td class="l place">${place}</td><td class="l named-cell">${player(p.name)}${p.club ? `<small>${esc(p.club)}</small>` : ""}</td>${cols.map(([k]) =>
        `<td${k === by ? ' class="strong"' : cls(k)}>${k === "plus_minus" ? signed(p[k]) : esc(String(p[k]))}</td>`).join("")}</tr>`).join("")}</tbody></table></div>
      <p class="count">${api.num(Math.min(pros.shown, list.length))} of ${api.plural(list.length, group.slice(0, -1))}. ${why}</p>${list.length > pros.shown ? `<button type="button" class="pill line more" data-more>Show more</button>` : ""}`
      : `<p class="note">${data.players.length ? "No player matches." : `No EASHL games ${{ week: "this week", month: "this month" }[pros.period] || "yet"}.`}</p>`);
  }
  const url = () => `eashl/players?period=${pros.period}&board=${LISTS[pros.group][0]}`;
  async function loadPlayers() {
    const asked = url(), [d, l] = await Promise.all([api.get(asked), api.get("leaders").catch(() => null)]);
    if (asked !== url()) return;
    for (const p of d.players) p.ppg = (p.points / Math.max(1, p.games)).toFixed(2);
    if (l) leaders = Object.fromEntries(Object.entries(l.leaders).map(([n, { place }]) => [n.toLowerCase(), +place]));
    pros.data = d;
  }

  const clubs = { q: "", found: null, asked: 0, data: null };
  const DOORS = { open: "Anyone can join", ask: "Ask to join", invite: "Invitation only" };
  const clubRow = (c) => `<a class="club-row" href="eashl/clubs/${c.id}" data-go>${api.logo(c.team, c.abbr || c.name)}<span><b>${esc(c.name)}</b><small>${esc([c.about, `${c.members} of ${c.most} members`, DOORS[c.door] + (c.password ? ", with a password" : "")].filter(Boolean).join(" \u00b7 "))}</small></span></a>`;
  function drawClubs() {
    api.frame("clubs", `<div class="filters"><label class="field"><span class="sr">Find a club</span>${GLASS}<input data-club autocomplete="off" spellcheck="false" maxlength="30" placeholder="Find a club to join"></label></div><div data-body></div>`);
    $("[data-club]").value = clubs.q;
    if (clubs.q.trim()) {
      const f = clubs.found;
      return api.body(!f ? `<p class="note">Searching.</p>` : f.clubs.length ? `<p class="count">${api.plural(f.total, "club")} found.${f.total > f.clubs.length ? " Type more of the name to find the rest." : ""}</p><div class="club-rows">${f.clubs.map(clubRow).join("")}</div>`
        : `<p class="note">No club has that in its name.</p>`);
    }
    const d = clubs.data;
    if (!d) return api.body(`<p class="note">Loading the clubs.</p>`);
    api.body(`<div class="two"><div><h3>Standings</h3>${d.clubs.length ? `<div class="table-box"><table><caption class="sr">EASHL club standings</caption><thead><tr><th class="l">#</th><th class="l">Club</th><th><abbr title="Points">PTS</abbr></th><th><abbr title="Games played">GP</abbr></th><th><abbr title="Wins, losses and overtime losses">Record</abbr></th><th class="md"><abbr title="Goals for and against">Goals</abbr></th></tr></thead><tbody>${d.clubs.map((c, i) =>
      `<tr data-named="${esc(c.name)}"><td class="l place">${i + 1}</td><td class="l"><b>${esc(c.name)}</b></td><td class="strong">${c.points}</td><td>${c.games}</td><td>${c.wins}-${c.losses}-${c.otl}</td><td class="md">${c.goals_for}-${c.goals_against}</td></tr>`).join("")}</tbody></table></div>` : `<p class="note">No club games yet. Make a club and play one.</p>`}</div>
      <div><h3>Recent club games</h3>${d.games.length ? `<ol class="feed">${d.games.map((g) => `<li><p${g.home_score > g.away_score ? ' class="won"' : ""}><span>${esc(g.home)}</span><b>${g.home_score}</b></p><p${g.away_score > g.home_score ? ' class="won"' : ""}><span>${esc(g.away)}</span><b>${g.away_score}</b></p><small>${g.overtime ? "Overtime, " : ""}${api.ago(g.created)}</small></li>`).join("")}</ol>` : `<p class="note">No club games yet.</p>`}</div></div>`);
  }
  async function loadClubs() { clubs.data = await api.get("eashl"); if (clubs.q.trim()) await search(); }
  let typing = 0;
  async function search() {
    const mine = ++clubs.asked, q = clubs.q.trim();
    if (!q) { clubs.found = null; return; }
    const f = await api.get(`eashl/clubs/${encodeURIComponent(q)}`);
    if (mine === clubs.asked) clubs.found = f;
  }

  function setup(a) {
    api = a;
    api.view.addEventListener("click", (e) => {
      const b = e.target.closest("button, tr"), d = b?.dataset;
      if (!d || e.target.closest("a")) return;
      if (d.player) return api.open(`player/${encodeURIComponent(d.player)}`);
      if ("named" in d) { clubs.q = d.named; clubs.found = null; drawClubs(); return api.refresh(); }
      if ("more" in d) { pros.shown += PAGE; return drawPlayers(); }
      if (d.by && pros.data) { Object.assign(pros, { worst: d.by === pros.by && !pros.worst, by: d.by, shown: PAGE }); return drawPlayers(); }
      if (d.period || d.group) {
        Object.assign(pros, d.period ? { period: d.period } : { group: d.group, by: LISTS[d.group][1], worst: false }, { shown: PAGE, data: null });
        drawPlayers(); api.refresh();
      }
    });
    api.view.addEventListener("input", (e) => {
      const t = e.target;
      if (t.matches("[data-find]")) { pros.q = t.value; pros.shown = PAGE; drawPlayers(); }
      if (t.matches("[data-sort]") && pros.data) { Object.assign(pros, { by: t.value, worst: false, shown: PAGE }); drawPlayers(); }
      if (t.matches("[data-club]")) {
        clubs.q = t.value; clubs.found = null; drawClubs();
        clearTimeout(typing);
        typing = setTimeout(() => search().then(() => { if (api.at().tab === "clubs") drawClubs(); }, () => {}), 300);
      }
    });
  }
  return { setup, DOORS, clubRow, players: { load: loadPlayers, draw: drawPlayers, every: 60000 }, clubs: { load: loadClubs, draw: drawClubs, every: 60000 } };
})();
