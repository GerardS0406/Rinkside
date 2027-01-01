// My Pro: the player's builds by position, which one is active, and the changes to them. A change is kept here, over what the server
// has, until it is saved; the server goes by the game's rules and the game picks it up from there.
window.EashlPro = (() => {
  "use strict";
  const { esc } = window.HutCards, R = window.EashlRules, P = window.EashlParts;
  const SECTIONS = [["shop", "Hockey Shop"], ["edit", "Edit Pro"], ["attributes", "Edit Attributes"]];
  let api = null, data = null, slot = 0, section = "shop", sub = "equipment", shelf = "boosts", busy = false, note = null;
  const chosen = {}; // position -> the build looked at
  const drafts = new Map(); // a build's id, or "shared" -> { rev, base, now }
  const $ = (s) => api.view.querySelector(s), same = (a, b) => JSON.stringify(a) === JSON.stringify(b);

  const buildsAt = (s) => data.positions.find((p) => p.slot === s).builds;
  const activeAt = (s) => buildsAt(s).find((b) => b.active);
  const build = () => buildsAt(slot).find((b) => b.id === chosen[slot]) || activeAt(slot);
  const plain = (b) => ({ type: b.type, ratings: b.ratings, boosts: b.boosts, pack: b.pack, view: b.settings });
  const now = (b) => drafts.get(b.id)?.now || plain(b);
  const looks = () => drafts.get("shared")?.now || data.shared;
  const behind = (key, rev) => drafts.has(key) && drafts.get(key).rev !== rev;

  function change(next) {
    const b = build(), had = drafts.get(b.id) || { rev: b.rev, base: plain(b) }, to = { ...now(b), ...next };
    same(to, had.base) ? drafts.delete(b.id) : drafts.set(b.id, { ...had, now: to });
    note = null;
  }
  function put(id, v) {
    if (R.setting(id).shared) {
      const had = drafts.get("shared") || { rev: data.shared_rev, base: data.shared }, to = R.put(looks(), had.base, id, v);
      same(to, had.base) ? drafts.delete("shared") : drafts.set("shared", { ...had, now: to });
      note = null;
    } else change({ view: R.put(now(build()).view, (drafts.get(build().id)?.base || plain(build())).view, id, v) });
  }

  async function load() {
    if (!R.catalog) R.setup(await api.get("eashl/catalog"));
    if (busy) return;
    const r = await api.own("pro");
    if (!r.ok) throw r.status;
    if (!busy) take(r.data);
  }
  function take(d) {
    data = d.ready ? d : { ready: false };
    if (!d.ready) return drafts.clear();
    for (const [key, x] of drafts) {
      const b = key === "shared" ? data.shared : data.positions.flatMap((p) => p.builds).find((y) => y.id === key);
      // Deleted elsewhere, or the same change made there.
      if (!b || same(key === "shared" ? b : plain(b), x.now)) drafts.delete(key);
    }
  }

  // --- To the server ---
  const send = async (body) => { const r = await api.own("build", body); if (r.ok) take(r.data); return r.ok ? "" : api.why(r); };
  const differs = (to, from) => Object.fromEntries(Object.entries(to).filter(([k, v]) => v != null && !same(v, from[k])));
  async function save() {
    busy = true; note = null; bar();
    let no = "";
    const shared = drafts.get("shared");
    if (shared) { no = await send({ do: "shared", rev: shared.rev, set: differs(shared.now, shared.base) }); if (!no) drafts.delete("shared"); }
    for (const [id, x] of [...drafts]) {
      if (no || id === "shared") continue;
      const trained = x.now.type !== x.base.type || !same(x.now.ratings, x.base.ratings);
      no = await send({ do: "save", id, rev: x.rev, set: differs(x.now.view, x.base.view), ...(trained ? { type: x.now.type, ratings: x.now.ratings } : {}), ...(same(x.now.boosts, x.base.boosts) ? {} : { boosts: x.now.boosts }), ...(x.now.pack === x.base.pack ? {} : { pack: x.now.pack }) });
      if (!no) drafts.delete(id);
    }
    busy = false;
    note = no ? { text: no } : { text: "Saved. Your game has it the next time you're in its menus.", good: true };
    // Refused as something changed in the meantime: see what.
    if (no) await load().catch(() => {});
    api.hero(); draw();
    return no;
  }
  async function act(body) {
    busy = true;
    const no = await send(body);
    busy = false; note = null;
    api.hero(); draw();
    return no;
  }

  // --- The page ---
  function draw() {
    if (!data) return;
    if (!data.ready) {
      api.frame("pro-none", `<div class="note"><h3>Your pro isn't here yet</h3><p>Start the game and sign in once. Your pro comes along from there, with every build you have.</p></div>`);
      return;
    }
    api.frame("pro", `<div data-body></div><div class="save-bar" data-bar role="status" hidden></div>`);
    const b = build(), d = now(b), p = R.position(slot), list = buildsAt(slot);
    chosen[slot] = b.id;
    const plays = (at, x) => R.overall(at, R.played(at, now(x)));
    const card = (x) => { const n = now(x), pack = R.pack(n.pack); return `<button type="button" class="build" data-build="${x.id}" data-key="build${x.id}" aria-pressed="${x === b}"><b>${plays(slot, x)}</b><span>${esc(x.name)}<small>${esc(pack ? `${pack.name} pack` : R.type(slot, n.type).name)}${drafts.has(x.id) ? ", not saved" : ""}</small></span>${x.active ? `<i class="on-ice">Active</i>` : ""}</button>`; };
    api.body(`<div class="positions" role="group" aria-label="Position">${R.catalog.positions.map((x) => { const a = activeAt(x.slot); return `<button type="button" data-at="${x.slot}" data-key="at${x.slot}" aria-pressed="${x.slot === slot}"><b>${x.code}</b><span>${esc(x.name)}</span><i>${plays(x.slot, a)}</i></button>`; }).join("")}</div>
      <div class="builds">${list.map(card).join("")}${list.length < data.most ? `<button type="button" class="build add" data-new data-key="new"><b>+</b><span>New build</span></button>` : ""}</div>
      <div class="build-do"><p>${b.active ? `<b>${esc(b.name)}</b> is the ${esc(p.name.toLowerCase())} you play with.` : `You play with <b>${esc(activeAt(slot).name)}</b> now.`}</p>
        ${b.active ? "" : `<button type="button" class="pill" data-use data-key="use">Set ${esc(b.name)} active</button>`}<button type="button" class="pill line" data-rename data-key="rename">Rename</button>${list.length < data.most ? `<button type="button" class="pill line" data-copy data-key="copy">Duplicate</button>` : ""}${b.active ? "" : `<button type="button" class="pill line" data-delete data-key="delete">Delete</button>`}</div>
      <div class="picks tabs sections" role="group" aria-label="My Pro">${SECTIONS.map(([k, n]) => `<button type="button" data-section="${k}" data-key="section-${k}" aria-pressed="${k === section}">${n}</button>`).join("")}</div>
      <div data-section-body>${section === "shop" ? P.shop(slot, d, shelf) : section === "attributes" ? P.attributes(slot, d) : P.edit(slot, sub, { ...looks(), ...d.view })}</div>`);
    if (section === "attributes") P.numbers(api.view, slot, d);
    bar();
  }
  function bar() {
    const box = $("[data-bar]");
    if (!box) return;
    const all = data.positions.flatMap((p) => p.builds), old = behind("shared", data.shared_rev) || all.some((b) => behind(b.id, b.rev)), dirty = drafts.size > 0;
    box.hidden = !dirty && !note;
    const names = [...drafts.keys()].map((k) => (k === "shared" ? "your player" : all.find((b) => b.id === k).name));
    box.innerHTML = old ? `<p>What you're changing was also changed in the game or on another page.</p><button type="button" class="pill line" data-undo>Use the new one</button><button type="button" class="pill" data-mine>Keep my changes</button>`
      : `<p${note && !note.good ? ' class="bad"' : ""}>${note ? esc(note.text) : `Not saved: ${esc(names.join(", "))}`}</p>${dirty ? `<button type="button" class="pill line" data-undo${busy ? " disabled" : ""}>Undo</button><button type="button" class="pill" data-save${busy ? " disabled" : ""}>${busy ? "Saving" : "Save"}</button>` : `<button type="button" class="pill line" data-ok>OK</button>`}`;
  }

  // --- Popups ---
  const nameForm = (title, value, extra, button) => `<h3>${title}</h3><form class="names" data-form><label>Name<input name="name" value="${esc(value)}" maxlength="24" required autocomplete="off"></label>${extra}<p class="said" data-said hidden></p><button class="pill wide">${button}</button></form>`;
  function make(copy) {
    const b = build(), d = now(b), start = R.catalog.start;
    const zero = { type: d.type, ratings: d.ratings.map((_, a) => (a ? start : d.ratings[0])), boosts: d.boosts.map(() => -1), pack: -1 };
    const mine = { type: d.type, ratings: d.ratings, boosts: d.boosts, pack: d.pack, set: differs(d.view, b.settings) };
    const trained = (x) => (x.type === b.type && same(x.ratings, b.ratings) ? { ...x, type: undefined, ratings: undefined } : x);
    api.popup(nameForm(copy ? "Duplicate this build" : `New ${esc(R.position(slot).name.toLowerCase())} build`, copy ? b.name : "", `${copy ? "" : `<fieldset class="ways"><legend>Start from</legend><label><input type="radio" name="from" value="zero" checked>Zero: all XP to spend, no boosts</label><label><input type="radio" name="from" value="copy">A copy of ${esc(b.name)}</label></fieldset>`}<label class="tick"><input type="checkbox" name="use">Set it active</label>`, copy ? "Duplicate" : "Create"), async (f, x) => {
      if (!x) return;
      const no = await act({ do: "new", id: b.id, name: x.name, use: x.use === "on", ...trained(copy || x.from === "copy" ? mine : zero) });
      if (no) return api.said(no);
      // The newest of the position is the one made.
      chosen[slot] = Math.max(...buildsAt(slot).map((y) => y.id));
      if (!copy && x.from === "zero") section = "attributes";
      api.sheet.close(); draw();
    });
  }
  const PRESS = {
    at: (v) => { slot = +v; }, build: (v) => { chosen[slot] = +v; }, section: (v) => { section = v; }, sub: (v) => { sub = v; }, shelf: (v) => { shelf = v; },
    pack: (v) => change({ pack: +v === now(build()).pack ? -1 : +v }),
    slot: (v) => api.popup(P.boostPicker(slot, now(build()), +v), (b) => { if (b.dataset.item == null) return; const boosts = now(build()).boosts.slice(); boosts[+v] = +b.dataset.item; change({ boosts }); api.sheet.close(); draw(); }, true),
    noBoosts: () => change({ boosts: now(build()).boosts.map(() => -1) }),
    choose: (id) => api.popup(P.optionPicker(R.setting(id), { ...looks(), ...now(build()).view }), (b) => { if (!b.dataset.option) return; put(id, +b.dataset.option.split("/")[1]); api.sheet.close(); draw(); }, true),
    option: (v) => { const [id, i] = v.split("/"); put(id, +i); },
    oneColor: (id) => { const v = now(build()).view[id]; put(id, v.map(() => v[0])); },
    type: (v) => { const d = now(build()); if (+v !== d.type) change({ type: +v, ratings: d.ratings.map((r, a) => (R.categories(slot).some((c) => c.attributes.some(([x]) => x === a)) ? R.catalog.start : r)) }); },
    reset: (n) => { const ratings = now(build()).ratings.slice(); for (const [a] of R.categories(slot)[+n].attributes) ratings[a] = R.catalog.start; change({ ratings }); },
    new: () => make(false), copy: () => make(true),
    rename: () => { const b = build(); api.popup(nameForm("Rename this build", b.name, "", "Save"), async (f, x) => { if (!x) return; const no = await act({ do: "rename", id: b.id, name: x.name }); no ? api.said(no) : api.sheet.close(); }); },
    delete: () => { const b = build(); api.sure(`Delete ${b.name}?`, "It can't be brought back.", "Delete it", () => act({ do: "delete", id: b.id })); },
    use: async () => { const b = build(); if (drafts.has(b.id) && (await save())) return; const no = await act({ do: "use", id: b.id }); note = no ? { text: no } : { text: `${b.name} is active. Your game has it the next time you're in its menus.`, good: true }; },
    save: () => save(), ok: () => { note = null; }, undo: () => { drafts.clear(); note = null; },
    // The changes, over what is there now.
    mine: () => { for (const [key, x] of drafts) { const b = key === "shared" ? null : data.positions.flatMap((p) => p.builds).find((y) => y.id === key); x.rev = b ? b.rev : data.shared_rev; x.base = b ? plain(b) : data.shared; } note = null; },
  };
  /** An attribute to `to`, or as near as its cap and the XP let it. */
  function train(row, to) {
    const d = now(build()), a = +row.dataset.attr, t = R.type(slot, d.type), ratings = d.ratings.slice();
    ratings[a] = Math.max(R.catalog.start, Math.min(to, R.reach(t, R.categories(slot)[+row.dataset.cat], ratings, a)));
    change({ ratings });
    P.numbers(api.view, slot, now(build())); bar();
  }
  function setup(a) {
    api = a;
    const here = () => api.at().tab === "pro" && data?.ready;
    api.view.addEventListener("click", async (e) => {
      const b = e.target.closest("button");
      if (!b || !here()) return;
      const row = b.closest("[data-attr]");
      if (row && b.dataset.step) return train(row, now(build()).ratings[+row.dataset.attr] + +b.dataset.step);
      const what = Object.keys(b.dataset).find((k) => PRESS[k]);
      if (!what || (busy && ["save", "use", "undo", "mine"].includes(what))) return;
      await PRESS[what](b.dataset[what]);
      draw();
    });
    api.view.addEventListener("input", (e) => {
      const t = e.target, d = t.dataset;
      if (!here()) return;
      if ("range" in d) return train(t.closest("[data-attr]"), +t.value);
      if (d.text) { put(d.text, t.value.trim().replace(/\s+/g, " ")); bar(); }
      if (d.zone) { const [id, i] = d.zone.split("/"), v = now(build()).view[id].slice(); v[+i] = t.value; put(id, v); bar(); }
      if (d.number === "number" && t.value) { put("number", Math.min(+t.max, Math.max(+t.min, Math.round(+t.value) || 1))); bar(); }
    });
    api.view.addEventListener("change", (e) => {
      const t = e.target, d = t.dataset;
      if (!here()) return;
      if (d.pick && t.value) put(d.pick, +t.value);
      if (d.number && d.number !== "number") put(d.number, +t.value);
      if ("range" in d || d.pick || d.number || d.text || d.zone) draw();
    });
  }
  function summary() {
    if (!data?.ready) return null;
    const s = data.shared, head = R.setting("head").options[s.head];
    return { name: `${s.first} ${s.last}`, number: activeAt(slot).settings.number, face: P.pic(head ? head.pic : "shop/4"),
      positions: R.catalog.positions.map((p) => ({ ...p, overall: activeAt(p.slot).overall, build: activeAt(p.slot).name })) };
  }
  return { setup, load, draw, summary, pick: (s) => { slot = s; }, unsaved: () => drafts.size > 0, forget: () => { data = null; drafts.clear(); }, every: 8000 };
})();
