// My Pro's rules for the page to show things as they are changed: XP, overall, what one setting does to another. The server has the
// same ones (blazeserver components/pro/build.rs) and has the last word.
window.EashlRules = (() => {
  "use strict";
  let C = null;
  const setup = (catalog) => { C = catalog; };
  const position = (slot) => C.positions.find((p) => p.slot === slot);
  const goalie = (slot) => position(slot).types === "G";
  const types = (slot) => C.types.filter((t) => t.for === position(slot).types);
  const type = (slot, v) => types(slot).find((t) => t.v === v) || types(slot)[0];
  const categories = (slot) => C.attributes[goalie(slot) ? "goalie" : "skater"];
  const settings = (slot, tab) => C.settings.filter((s) => s.tab === tab && (!s.for || (s.for === "goalie") === goalie(slot)));
  const setting = (id) => C.settings.find((s) => s.id === id);

  const cost = (t, attribute, to) => t.cost[attribute].slice(0, Math.max(0, to - C.start)).reduce((a, b) => a + b, 0);
  const spent = (t, category, ratings) => category.attributes.reduce((sum, [a]) => sum + cost(t, a, ratings[a]), 0);
  /** The most `attribute` can go to with the XP its category has left. */
  function reach(t, category, ratings, attribute) {
    let left = C.xp - spent(t, category, ratings) + cost(t, attribute, ratings[attribute]), to = C.start;
    while (to < t.cap[attribute] && t.cost[attribute][to - C.start] <= left) left -= t.cost[attribute][to++ - C.start];
    return to;
  }
  function overall(slot, ratings) {
    const group = position(slot).types;
    const total = C.overall[group].reduce((all, [low, high, share, ...pairs], i) => {
      let sum = 0;
      for (let k = 0; k < pairs.length; k += 2) sum += ratings[pairs[k]] * pairs[k + 1];
      const score = Math.max(0, Math.trunc(((sum - low * 100) * 10) / (high - low)));
      return all + share * (group !== "G" && (i === 1 || i === 3) && sum > high * 100 ? score : Math.min(score, 999));
    }, 0);
    return Math.min(99, Math.max(36, Math.trunc(total / 1000)));
  }

  const places = (slot) => C.boost_slots.filter((s) => (s.for === "goalie") === goalie(slot));
  const boost = (item) => (item < 0 ? null : C.boosts.find((b) => item >= b.id && item < b.id + 3));
  const amount = (item) => C.boost_amounts[item - boost(item).id];
  const fitting = (slot, place) => C.boosts.filter((b) => (b.id >= 72) === goalie(slot) && (place.any || b.fits === place.type));
  /** What the boosts add, by attribute. */
  function added(boosts) {
    const sum = {};
    for (const i of boosts) if (i >= 0) sum[boost(i).attr] = (sum[boost(i).attr] || 0) + amount(i);
    return sum;
  }
  /** `d`'s own ratings with its boosts, up to the player type's caps, as the game's. */
  function boosted(slot, d) {
    const sum = added(d.boosts), { cap } = type(slot, d.type);
    return d.ratings.map((r, a) => Math.min(cap[a], r + (sum[a] || 0)));
  }

  // A boost pack is a whole set of ratings: while one is equipped the game plays with it, and with none of the build's own or its boosts.
  const packs = (slot) => C.packs.filter((p) => p.for === position(slot).types);
  const pack = (id) => C.packs.find((p) => p.id === id);
  /** The ratings `d` is played with. */
  const played = (slot, d) => { const p = pack(d.pack); return p ? d.ratings.map((r, a) => p.ratings[a] || r) : boosted(slot, d); };

  const GENERIC = "234,96";
  const named = (id, v) => setting(id).options.findIndex((o) => String(o.v) === String(v));
  /** `view` with `id` set to `v`, and what the game changes with it; `base` is how it was. */
  function put(view, base, id, v) {
    const next = { ...view, [id]: v }, looks = ["head", "head_kind", "skin"];
    const back = () => looks.forEach((k) => { next[k] = base[k]; });
    if (id === "gender") {
      const bytes = setting("gender").options[v].v;
      if (v === base.gender) back();
      else Object.assign(next, { head: v ? named("head", bytes.slice(0, 2)) : null, head_kind: String(bytes.slice(0, 2)) === GENERIC ? 1 : 0, skin: named("skin", bytes.slice(2)) });
    }
    if (id === "head_kind") next.head = v ? null : v === base.head_kind && base.gender === next.gender ? base.head : 0;
    if (id === "head") next.head_kind = 0;
    if (id === "helmet" && setting("helmet").options[v].no_visor) next.visor = 0;
    if (next.visor === 0 && (id === "helmet" || id === "visor")) next.tint = 0;
    return next;
  }
  /** Why a setting can't be changed now, or "". */
  function shut(view, s) {
    if (s.id === "visor" && setting("helmet").options[view.helmet]?.no_visor) return "This helmet takes no visor.";
    if (s.id === "tint" && view.visor === 0) return "Needs a visor.";
    return "";
  }
  /** Not there at all for this player. */
  const absent = (view, s) => (s.id === "head_kind" && view.gender === 1) || (s.id === "head" && view.head_kind === 1);
  const options = (view, s) => s.options.map((o, i) => ({ o, i })).filter(({ o }) => !o.when?.gender || (o.when.gender === "Female") === (view.gender === 1));

  const LETTERS = ["A+", "A", "A-", "B+", "B", "B-", "C+", "C", "C-", "D+", "D", "D-", "F"];
  /** The game's letter for a grade of 0 to 100. */
  const letter = (grade) => LETTERS[Math.min(12, Math.floor((1 - grade / 100) * 13))];

  return { setup, position, goalie, types, type, categories, settings, setting, cost, spent, reach, overall, places, boost, amount, fitting, added, boosted, packs, pack, played, put, shut, absent, options, letter,
    get catalog() { return C; } };
})();
