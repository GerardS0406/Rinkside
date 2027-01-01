// The EASHL page: the leaderboard, the player's own pro, club and performance tracker, and the clubs. This has the addresses, the
// session, the server and the top of the page; each tab is a file of its own. All addresses are relative to the page's <base>.
(() => {
  "use strict";
  const { load, logo, esc } = window.HutCards, Rules = window.EashlRules;
  const $ = (s, r = document) => r.querySelector(s);
  const num = (n) => Number(n).toLocaleString("en-US");
  const plural = (n, one, many = one + "s") => `${num(n)} ${n === 1 ? one : many}`;
  const view = $("#view"), sheet = $("#sheet");
  const TABS = { players: EashlBoard.players, clubs: EashlBoard.clubs, pro: EashlPro, club: EashlClub.mine, tracker: EashlClub.tracker, one: EashlClub.one };
  const TITLES = { players: "EASHL", clubs: "Clubs | EASHL", pro: "My Pro | EASHL", club: "My Club | EASHL", tracker: "Performance Tracker | EASHL", one: "Club | EASHL" };
  const OWN = ["pro", "club", "tracker"];

  // --- Addresses: eashl, eashl/pro, eashl/club, eashl/tracker, eashl/clubs, eashl/clubs/<id> ---
  const base = new URL(document.baseURI).pathname;
  const where = () => {
    // The whole address, by way of its href: zamboni.gg's proxy replaces the short form in this file by the address
    // without its /rinkside folder, which `base` has.
    const [, tab = "", id = ""] = new URL(location.href).pathname.slice(base.length).replace(/^\/+/, "").split("/");
    if (tab === "clubs" && /^\d+$/.test(id)) return { tab: "one", id: +id };
    return { tab: ["pro", "club", "tracker", "clubs"].includes(tab) ? tab : "players" };
  };
  let at = where();

  // --- Who is signed in: the home page signs in and keeps it; in the launcher the launcher does (its hut_page.rs) ---
  const launcher = window.RS_LAUNCHER;
  const session = () => { if (launcher) return launcher.username ? { username: launcher.username, token: "" } : null; try { return JSON.parse(localStorage.getItem("rs-session")); } catch { return null; } };
  let signedIn = session();
  const isMe = (player) => !!signedIn && !!player && player.toLowerCase() === signedIn.username.toLowerCase();

  // --- The server ---
  async function get(what) {
    const r = await fetch(`api/${what}`, { cache: "no-store" });
    if (!r.ok) throw r.status;
    return r.json();
  }
  /** One of the player's own: { ok, status, data }; status 0 when no answer came. */
  async function own(what, body = {}) {
    if (!signedIn) return { ok: false, status: 401, data: {} };
    try {
      const r = await fetch(`api/eashl/${what}`, { method: "POST", headers: { Authorization: `Bearer ${signedIn.token}`, "Content-Type": "application/json" }, body: JSON.stringify(body) });
      const data = await r.json().catch(() => ({}));
      if (r.status === 401) { signedIn = null; account(); }
      return { ok: r.ok, status: r.status, data };
    } catch { return { ok: false, status: 0, data: {} }; }
  }
  /** What to tell the player of an answer that isn't ok. */
  const why = (r) => (r.status === 409 || r.status === 429 || r.status === 400) && r.data.error ? r.data.error
    : r.status === 401 ? "Sign in again." : "The server can't be reached. Try again.";

  function account() {
    const a = $("#account");
    for (const t of OWN) $(`[data-tab="${t}"]`).hidden = !signedIn;
    a.textContent = signedIn ? signedIn.username : "Sign in";
    a.href = signedIn ? `player/${encodeURIComponent(signedIn.username)}` : "./#signin";
    hero();
  }

  // --- The top: the player's pro and club, in the title's place ---
  function hero() {
    const pro = signedIn && EashlPro.summary(), club = signedIn && EashlClub.summary(), box = $("#hero");
    box.hidden = !pro; $("#title").hidden = !!pro;
    $("#waiting").textContent = club?.waiting ? num(club.waiting) : "";
    if (!pro) return;
    const html = `<span class="hero-face">${pro.face}</span><div class="club-names"><p class="club-top">My pro<span class="abbr">#${pro.number}</span></p><h1>${esc(pro.name)}</h1>
      <p class="club-line">${club?.name ? `<a href="eashl/club" data-go>${esc(club.name)}</a>, ${club.role}` : club ? `Not in a club. <a href="eashl/clubs" data-go>Find one</a> or <a href="eashl/club" data-go>make your own</a>.` : ""}</p></div>
      <div class="hero-five">${pro.positions.map((p) => `<a href="eashl/pro" data-go data-position="${p.slot}"><b>${p.overall}</b><span>${p.code}</span><small>${esc(p.build)}</small></a>`).join("")}</div>`;
    if (box.dataset.html !== html) { box.dataset.html = html; box.innerHTML = html; }
  }

  // --- Drawing: a page's frame stays while its body changes, so that a search box keeps the cursor ---
  let framed = "", drawn = "";
  function frame(key, html) { if (framed !== key) { framed = key; drawn = ""; view.innerHTML = html; } }
  function body(html) {
    if (html === drawn) return;
    const box = $("[data-body]", view), had = box.contains(document.activeElement) && document.activeElement.dataset.key;
    drawn = html; box.innerHTML = html;
    if (had) $(`[data-key="${CSS.escape(had)}"]`, box)?.focus({ preventScroll: true });
  }
  const signInNote = (what) => { framed = ""; view.innerHTML = `<div class="note"><p>Sign in to ${what}.</p><a class="pill" href="./#signin">Sign in</a></div>`; };
  const WHAT = { pro: "build your pro", club: "see your club", tracker: "see your performance tracker" };
  function draw() {
    if (OWN.includes(at.tab) && !signedIn) return signInNote(WHAT[at.tab]);
    TABS[at.tab].draw();
  }

  let asked = 0, timer = 0;
  async function refresh() {
    clearTimeout(timer);
    const mine = ++asked, tab = TABS[at.tab], fresh = $("#fresh");
    // The top shows the pro and the club on every tab.
    const top = signedIn ? [EashlPro, EashlClub.mine].filter((t) => t !== tab).map((t) => t.load().catch(() => {})) : [];
    try {
      if (signedIn || !OWN.includes(at.tab)) await tab.load();
      await Promise.all(top);
      if (mine !== asked) return;
      account(); draw();
      fresh.className = "fresh"; fresh.innerHTML = `<span class="dot"></span>Live`;
    } catch (e) {
      if (mine !== asked) return;
      if (e === 404 && at.tab === "one") { framed = ""; view.innerHTML = `<p class="note">That club is gone. <a href="eashl/clubs" data-go>Back to the clubs</a></p>`; }
      else if (framed || drawn) { fresh.className = "fresh old"; fresh.innerHTML = `<span class="dot"></span>Can't refresh right now`; }
      else view.innerHTML = `<div class="note"><p>The server can't be reached right now.</p><button type="button" class="pill" data-again>Try again</button></div>`;
    }
    if (!document.hidden && !launcher?.away) timer = setTimeout(refresh, tab.every);
  }
  function show() {
    at = where();
    document.title = `${TITLES[at.tab]} | RinkSide`;
    document.querySelectorAll("[data-tab]").forEach((a) => { (a.dataset.tab === (at.tab === "one" ? "clubs" : at.tab)) ? a.setAttribute("aria-current", "page") : a.removeAttribute("aria-current"); });
    framed = ""; view.innerHTML = `<p class="note">Loading.</p>`;
    if (OWN.includes(at.tab) && !signedIn) draw();
    refresh();
  }
  const go = (href) => { history.pushState(null, "", href); show(); };
  const open = (href) => (launcher ? parent.postMessage({ link: new URL(href, document.baseURI).pathname }, "*") : location.assign(href));

  // --- The popup: a question, a form, a list to pick from ---
  const CLOSE = `<button type="button" class="pill line close" data-close>Close</button>`;
  let answered = null;
  /** `html` up close; `done(element, data)` gets each press and form inside, and closes it by returning true. */
  function popup(html, done, wide) {
    sheet.classList.toggle("broad", !!wide);
    sheet.innerHTML = CLOSE + html; answered = done;
    if (!sheet.open) sheet.showModal();
    sheet.scrollTop = 0;
  }
  /** Asks before something that can't be undone; `act` answers "" or what went wrong. */
  function sure(title, text, button, act) {
    popup(`<h3>${esc(title)}</h3><p class="about">${esc(text)}</p><p class="said" data-said hidden></p><button type="button" class="pill sure wide" data-yes>${esc(button)}</button>`, async (b) => {
      if (!("yes" in b.dataset)) return;
      b.disabled = true;
      const no = await act();
      if (!no) return sheet.close();
      b.disabled = false; said(no);
    });
  }
  const said = (text, good) => { const s = $("[data-said]", sheet); s.textContent = text; s.hidden = !text; s.classList.toggle("good", !!good); };
  sheet.addEventListener("click", (e) => {
    if (e.target === sheet || e.target.closest("[data-close]")) return sheet.close();
    const b = e.target.closest("button:not([type=submit])");
    if (b && answered) answered(b);
  });
  sheet.addEventListener("submit", (e) => { e.preventDefault(); answered?.(e.target, Object.fromEntries(new FormData(e.target))); });
  sheet.addEventListener("close", () => { if (!sheet.open) { answered = null; sheet.innerHTML = ""; } });

  const ago = (t) => { const s = Math.max(0, Date.now() / 1000 - t); return s < 90 ? "just now" : s < 5400 ? `${Math.round(s / 60)} minutes ago` : s < 129600 ? `${Math.round(s / 3600)} hours ago` : `${Math.round(s / 86400)} days ago`; };
  const api = { view, sheet, get, own, why, isMe, num, plural, logo, ago, frame, body, refresh, hero, go, open, popup, sure, said, draw, at: () => at, me: () => signedIn?.username };
  EashlBoard.setup(api); EashlPro.setup(api); EashlClub.setup(api);

  document.addEventListener("click", (e) => {
    const a = e.target.closest("a[data-go]");
    if (a && !e.ctrlKey && !e.metaKey && !e.shiftKey && !e.button) {
      e.preventDefault();
      if (a.dataset.position) EashlPro.pick(+a.dataset.position);
      if (sheet.open) sheet.close();
      return go(a.href);
    }
    if (e.target.closest("[data-again]")) refresh();
  });
  addEventListener("popstate", show);
  addEventListener("beforeunload", (e) => { if (EashlPro.unsaved()) e.preventDefault(); });
  document.addEventListener("visibilitychange", () => { if (document.hidden) clearTimeout(timer); else refresh(); });
  addEventListener("storage", (e) => { if (e.key === "rs-session") { signedIn = session(); EashlPro.forget(); EashlClub.forget(); account(); show(); } });
  addEventListener("scroll", () => $("#nav").classList.toggle("scrolled", scrollY > 8), { passive: true });

  if (launcher) {
    document.documentElement.classList.add("in-launcher");
    // Its other pages, and the way out, are the launcher's and the browser's.
    document.addEventListener("click", (e) => {
      const a = e.target.closest("a[href]");
      if (!a || a.matches("[data-go]")) return;
      e.preventDefault();
      const to = new URL(a.href);
      parent.postMessage(to.hash === "#signin" ? { signIn: true } : { link: to.origin === location.origin ? to.pathname + to.hash : to.href }, "*");
    }, true);
    addEventListener("message", (e) => {
      if (e.source !== parent) return;
      if (e.data.theme) { launcher.theme = e.data.theme; theme(chosen()); }
      const away = !e.data.shown;
      if (away === !!launcher.away) return;
      launcher.away = away;
      if (away) clearTimeout(timer); else refresh();
    });
  }

  const theme = (v, save) => {
    document.documentElement.dataset.theme = v === "dark" || (v === "system" && matchMedia("(prefers-color-scheme: dark)").matches) ? "dark" : "light";
    [...document.querySelectorAll("#theme button")].forEach((b, i) => { const on = b.dataset.v === v; b.classList.toggle("on", on); b.setAttribute("aria-checked", on); if (on) $(".seg-ink").style.transform = `translateX(${i * 36}px)`; });
    if (save) try { localStorage.setItem("rs-theme", v); } catch {}
  };
  const chosen = () => { if (launcher) return launcher.theme; try { return localStorage.getItem("rs-theme") || "light"; } catch { return "light"; } };
  $("#theme").addEventListener("click", (e) => { const b = e.target.closest("button"); if (b) theme(b.dataset.v, true); });
  matchMedia("(prefers-color-scheme: dark)").addEventListener("change", () => theme(chosen()));
  theme(chosen());
  account();
  show();
  // The clubs' logos come with the card set; without it there are letters.
  load().then(() => { drawn = ""; draw(); }).catch(() => {});
})();
