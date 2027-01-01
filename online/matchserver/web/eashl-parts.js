// What My Pro's three sections look like (eashl-pro.js has the state and takes the presses): Hockey Shop, Edit Pro, Edit Attributes.
window.EashlParts = (() => {
  "use strict";
  const { esc } = window.HutCards, R = window.EashlRules;
  const pic = (p, alt = "") => `<img src="pro/${p}.webp" alt="${alt}" loading="lazy">`;
  // The game's empty circle of each kind of equipment, by its picture in the shop.
  const EMPTY = { 1: 5, 2: 6, 3: 7, 4: 8, 7: 10, 8: 9, 9: 11, 10: 12, 11: 13 };
  const BADGE = { 3: 2, 5: 3, 7: 4 };

  // --- Hockey Shop ---
  const SHELVES = [["boosts", "Attribute Boosts", "icon/2"], ["packs", "Boost Packs", "icon/4"]];
  const shop = (slot, d, shelf) => `<div class="picks edit-tabs" role="group" aria-label="Hockey Shop">${SHELVES.map(([k, n, i]) => `<button type="button" data-shelf="${k}" data-key="shelf-${k}" aria-pressed="${k === shelf}">${pic(i)}${n}</button>`).join("")}</div>
    ${shelf === "packs" ? packs(slot, d) : waiting(d, "these boosts") + boosts(slot, d)}`;
  /** Said where the build's own ratings and boosts are changed while a pack is played instead. */
  function waiting(d, what) {
    const p = R.pack(d.pack);
    return p ? `<div class="pack-on" role="status"><p>You play with the <b>${esc(p.name)}</b> pack now, not with ${what}. They count again once the pack is off.</p><button type="button" class="pill line" data-pack="${p.id}" data-key="packoff">Take the pack off</button></div>` : "";
  }
  function packs(slot, d) {
    const on = R.pack(d.pack), names = R.categories(slot);
    return `<p class="fine">A pack is a ready-made set of ratings. It replaces this build's own attributes and boosts, which are kept for when you take it off.</p>
      <div class="shop"><div class="boost-packs">${R.packs(slot).map((p) => `<button type="button" class="boost-pack" data-pack="${p.id}" data-key="pack${p.id}" aria-pressed="${p === on}">${pic(p.pic)}<span>${esc(p.name)}<small>${p === on ? "Equipped" : "Boost pack"}</small></span><b>${R.overall(slot, R.played(slot, { ...d, pack: p.id }))}</b></button>`).join("")}</div>
      <aside class="side"><h4>${on ? `${esc(on.name)} ratings` : "No pack equipped"}</h4>${on ? `${names.map((c) => `<h5>${esc(c.name)}</h5><dl class="sums">${c.attributes.map(([a, n]) => `<div><dt>${esc(n)}</dt><dd><small>yours ${d.ratings[a]}</small> ${on.ratings[a]}</dd></div>`).join("")}</dl>`).join("")}
        <button type="button" class="pill line" data-pack="${on.id}" data-key="packoff">Take the pack off</button>` : `<p class="fine">You play with this build's own attributes and boosts. Pick a pack to see its ratings; nothing changes until you save.</p>`}</aside></div>`;
  }
  function boosts(slot, d) {
    const added = R.added(d.boosts), boosted = R.boosted(slot, d), cats = R.categories(slot);
    const names = Object.fromEntries(cats.flatMap((c) => c.attributes));
    const list = Object.entries(added).sort((a, b) => b[1] - a[1] || names[a[0]].localeCompare(names[b[0]]));
    return `<div class="shop"><div class="gear">${R.places(slot).map((p) => `<section class="gear-card"><span class="gear-pic">${pic(`shop/${p.pic}`)}</span><h4>${esc(p.name)}</h4>
      <div class="slots">${[0, 1, 2].map((n) => { const at = 3 * p.type + n, item = d.boosts[at], b = R.boost(item); return `<button type="button" class="boost-slot${b ? " full" : ""}" data-slot="${at}" data-key="slot${at}" aria-label="${esc(b ? `${b.name} +${R.amount(item)}, slot ${n + 1} of ${p.name}` : `Empty slot ${n + 1} of ${p.name}`)}">${pic(`boost/${b ? BADGE[R.amount(item)] : EMPTY[p.pic]}`)}<span>${b ? esc(b.name) : "Empty"}</span></button>`; }).join("")}</div></section>`).join("")}</div>
      <aside class="side"><h4>Your boosts</h4>${list.length ? `<dl class="sums">${list.map(([a, n]) => `<div><dt>${esc(names[a])}</dt><dd><small>${d.ratings[a]}</small> ${boosted[a]} <b>+${n}</b></dd></div>`).join("")}</dl>
        <button type="button" class="pill line" data-no-boosts data-key="noboosts">Take all off</button>` : `<p class="fine">Pick a slot to equip an attribute boost. Everything is unlocked.</p>`}</aside></div>`;
  }
  /** The boosts that fit slot `at`; one that is in use elsewhere can't be picked twice. */
  function boostPicker(slot, d, at) {
    const place = R.places(slot).find((p) => p.type === Math.floor(at / 3)), fits = R.fitting(slot, place);
    const where = (item) => { const i = d.boosts.indexOf(item); return i < 0 || i === at ? "" : R.places(slot).find((p) => p.type === Math.floor(i / 3)).name; };
    return `<h3>${esc(place.name)}, slot ${(at % 3) + 1}</h3>${R.catalog.boost_groups.map((g, i) => [g, fits.filter((b) => b.group === i + 1)]).filter(([, l]) => l.length).map(([g, l]) => `<h4>${esc(g)}</h4><div class="boost-list">${l.map((b) =>
      `<div class="boost-row"><span>${esc(b.name)}<small>${d.ratings[b.attr]} now</small></span>${R.catalog.boost_amounts.map((n, k) => { const item = b.id + k, used = where(item); return `<button type="button" data-item="${item}" aria-pressed="${d.boosts[at] === item}"${used ? ` disabled title="In use: ${esc(used)}"` : ""} aria-label="${esc(b.name)} +${n}${used ? `, in use on ${esc(used)}` : ""}">${pic(`boost/${BADGE[n]}`)}</button>`; }).join("")}</div>`).join("")}</div>`).join("")}
      ${d.boosts[at] >= 0 ? `<button type="button" class="pill line wide" data-item="-1">Take the boost off</button>` : ""}`;
  }

  // --- Edit Pro ---
  const feet = (n) => `${Math.floor(n / 12)}' ${n % 12}"`;
  const label = (s, inner, note) => `<div class="set-row"><span class="set-name" id="l-${s.id}">${esc(s.name)}</span>${inner}${note ? `<small class="fine">${esc(note)}</small>` : ""}</div>`;
  function control(s, view) {
    const v = view[s.id], key = `data-key="set-${s.id}" aria-labelledby="l-${s.id}"`, shut = R.shut(view, s), off = shut ? " disabled" : "";
    if (s.kind === "text") return label(s, `<input data-text="${s.id}" ${key} value="${esc(v)}" maxlength="${s.most}" autocomplete="off" spellcheck="false"${s.options ? ` list="cities"` : ""}>${s.options ? `<datalist id="cities">${s.options.map((c) => `<option value="${esc(c)}">`).join("")}</datalist>` : ""}`);
    if (s.kind === "number") {
      const text = (n) => (s.id === "height" ? feet(n) : s.id === "weight" ? `${n} lb` : `${n}`);
      if (s.id !== "number") {
        // A value from outside the list (an old save's) stays until another is picked.
        const all = Array.from({ length: s.max - s.min + 1 }, (_, i) => s.min + i);
        return label(s, `<select data-number="${s.id}" ${key}>${(all.includes(v) ? all : [v, ...all]).map((n) => `<option value="${n}"${n === v ? " selected" : ""}>${text(n)}</option>`).join("")}</select>`);
      }
      return label(s, `<input type="number" inputmode="numeric" data-number="${s.id}" ${key} min="${s.min}" max="${s.max}" value="${v}">`);
    }
    if (s.kind === "colors") {
      const of = R.setting(s.of), model = of.options[view[s.of]], zones = s.zones.slice(0, s.fewer?.[model?.v[0]] || s.zones.length);
      return `<div class="set-row colors"><span class="set-name">${esc(s.name)}</span><div class="zones">${zones.map((z, i) => `<label><input type="color" data-zone="${s.id}/${i}" data-key="zone-${s.id}-${i}" value="${v[i]}"><span>${esc(z)}</span></label>`).join("")}</div><button type="button" class="pill line" data-one-color="${s.id}">Base color everywhere</button></div>`;
    }
    const options = R.options(view, s), now = s.options[v];
    if (options.some(({ o }) => o.pic)) {
      return `<button type="button" class="pic-set${/color|eyes/.test(s.id) ? " swatch" : ""}" data-choose="${s.id}" data-key="set-${s.id}"${off}><span class="set-name">${esc(s.name)}</span><span class="pic-box">${now?.pic ? pic(now.pic) : ""}</span><b>${esc(now?.name || "Not picked")}</b>${shut ? `<small class="fine">${esc(shut)}</small>` : ""}</button>`;
    }
    if (options.length <= 4) return label(s, `<div class="picks" role="group" aria-labelledby="l-${s.id}">${options.map(({ o, i }) => `<button type="button" data-option="${s.id}/${i}" data-key="opt-${s.id}-${i}" aria-pressed="${i === v}"${off}>${esc(o.name)}</button>`).join("")}</div>`, shut || now?.about);
    return label(s, `<select data-pick="${s.id}" ${key}${off}>${v == null ? `<option value="" selected>Not picked</option>` : ""}${options.map(({ o, i }) => `<option value="${i}"${i === v ? " selected" : ""}>${esc(o.name)}</option>`).join("")}</select>`, shut || now?.about);
  }
  const TABS = [["equipment", "Equipment", "icon/2"], ["info", "Player info", "icon/0"], ["look", "Appearance", "icon/1"], ["custom", "Customization", "icon/5"]];
  function edit(slot, tab, view) {
    const all = R.settings(slot, tab).filter((s) => !R.absent(view, s)), code = R.position(slot).name;
    const group = (title, list) => {
      const pics = list.filter((s) => s.kind === "pick" && s.options.some((o) => o.pic)), rest = list.filter((s) => !pics.includes(s));
      return list.length ? `${title ? `<h4 class="for">${title}</h4>` : ""}${pics.length ? `<div class="pics">${pics.map((s) => control(s, view)).join("")}</div>` : ""}${rest.length ? `<div class="set-rows">${rest.map((s) => control(s, view)).join("")}</div>` : ""}` : "";
    };
    const shared = all.filter((s) => s.shared), own = all.filter((s) => !s.shared);
    return `<div class="picks edit-tabs" role="group" aria-label="Edit Pro">${TABS.map(([k, n, i]) => `<button type="button" data-sub="${k}" data-key="sub-${k}" aria-pressed="${k === tab}">${pic(i)}${n}</button>`).join("")}</div>
      ${group(shared.length ? "For all your builds" : "", shared)}${group(shared.length && own.length ? `For this ${esc(code)} build` : "", own)}`;
  }
  /** Everything a setting can be, with the game's pictures. */
  const optionPicker = (s, view) => `<h3>${esc(s.name)}</h3><div class="option-grid${/color|eyes/.test(s.id) ? " swatch" : ""}">${R.options(view, s).map(({ o, i }) =>
    `<button type="button" data-option="${s.id}/${i}" aria-pressed="${i === view[s.id]}">${pic(o.pic)}<span>${esc(o.name)}</span></button>`).join("")}</div>`;

  // --- Edit Attributes ---
  function attributes(slot, d) {
    const t = R.type(slot, d.type);
    return `${waiting(d, "these attributes")}<div class="types" role="group" aria-label="Player type">${R.types(slot).map((x) => `<button type="button" data-type="${x.v}" data-key="type${x.v}" aria-pressed="${x.v === d.type}">${esc(x.name)}</button>`).join("")}</div>
      <p class="fine">Another player type starts the attributes over, as in the game. Each category has its own ${R.catalog.xp.toLocaleString("en-US")} XP.</p>
      <div class="cats-row">${R.categories(slot).map((c, n) => `<section class="cat"><div class="cat-head"><h4>${esc(c.name)}</h4><p><b data-left="${n}"></b> XP left</p></div><div class="xp" aria-hidden="true"><i data-bar="${n}"></i></div>
        ${c.attributes.map(([a, name]) => `<div class="attr" data-attr="${a}" data-cat="${n}"><span class="attr-name" id="a-${a}">${esc(name)}</span><output data-value></output>
          <button type="button" data-step="-1" data-key="less${a}" aria-label="Lower ${esc(name)}">&minus;</button><span class="track"><input type="range" min="${R.catalog.start}" max="99" data-range data-key="range${a}" aria-labelledby="a-${a}" style="--cap:${(t.cap[a] - R.catalog.start) / (99 - R.catalog.start)}"></span><button type="button" data-step="1" data-key="more${a}" aria-label="Raise ${esc(name)}">+</button>
          <small data-next></small></div>`).join("")}<button type="button" class="see" data-reset="${n}" data-key="reset${n}">Start ${esc(c.name.toLowerCase())} over</button></section>`).join("")}</div>`;
  }
  /** The numbers of the attributes, without drawing them anew: a slider is being pulled. */
  function numbers(root, slot, d) {
    const t = R.type(slot, d.type), cats = R.categories(slot), added = R.added(d.boosts), start = R.catalog.start;
    cats.forEach((c, n) => {
      const left = R.catalog.xp - R.spent(t, c, d.ratings);
      root.querySelector(`[data-left="${n}"]`).textContent = left.toLocaleString("en-US");
      root.querySelector(`[data-bar="${n}"]`).style.width = `${(100 * left) / R.catalog.xp}%`;
      for (const [a] of c.attributes) {
        const row = root.querySelector(`[data-attr="${a}"]`), v = d.ratings[a], next = t.cost[a][v - start], range = row.querySelector("[data-range]");
        row.querySelector("[data-value]").innerHTML = `${v}${added[a] ? ` <b>+${added[a]}</b>` : ""}`;
        range.value = v; range.style.setProperty("--at", (v - start) / (99 - start));
        const top = v >= t.cap[a];
        row.querySelector("[data-next]").textContent = top ? "At its cap" : `Next: ${next} XP, cap ${t.cap[a]}`;
        row.querySelector('[data-step="1"]').disabled = top || next > left;
        row.querySelector('[data-step="-1"]').disabled = v <= start;
      }
    });
  }
  return { shop, boostPicker, edit, optionPicker, attributes, numbers, pic };
})();
