// The website's weekly, monthly and all-time leaderboards and the leaders' glowing names, in real headless
// Chrome over the DevTools protocol, against the servers `rinkside-blaze-harness leaders --hold` keeps up.
//
//   rinkside-blaze-harness leaders --match <rinkside-match> --out <dir> --hold 600     (prints the site's address)
//   node tools/e2e/leaderboards_page_test.mjs <run dir> <site> [chrome exe]
//
// <run dir>\result.json has every check, *.png the sections in both themes and on a phone's width. Exit 1 on a failure.
import { spawn } from "node:child_process";
import { mkdirSync, writeFileSync, rmSync } from "node:fs";
import { join, resolve } from "node:path";

const [dirArg, site, chromeArg] = process.argv.slice(2);
if (!site) throw new Error("usage: leaderboards_page_test.mjs <run dir> <site> [chrome exe]");
const dir = resolve(dirArg), profile = join(dir, "chrome-profile"), port = 9300 + Math.floor(Math.random() * 600);
mkdirSync(dir, { recursive: true });
const checks = [];
const check = (name, ok, detail = "") => { checks.push({ name, ok: !!ok, detail }); console.log(`${ok ? "ok  " : "FAIL"} ${name}${detail ? ": " + detail : ""}`); };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const browser = spawn(chromeArg || "C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe", ["--headless=new", `--remote-debugging-port=${port}`,
  `--user-data-dir=${profile}`, "--no-first-run", "--window-size=1280,900", "about:blank"], { stdio: "ignore" });
try {
  let target;
  for (let i = 0; i < 60 && !target; i++) {
    await sleep(250);
    target = await fetch(`http://127.0.0.1:${port}/json`).then((r) => r.json()).then((l) => l.find((t) => t.type === "page")).catch(() => null);
  }
  if (!target) throw new Error("Chrome's DevTools never came up");
  const ws = new WebSocket(target.webSocketDebuggerUrl);
  await new Promise((r, j) => { ws.onopen = r; ws.onerror = j; });
  let id = 0;
  const waiting = new Map(), errors = [];
  ws.onmessage = (m) => {
    const d = JSON.parse(m.data);
    if (d.id) { waiting.get(d.id)?.(d); waiting.delete(d.id); }
    if (d.method === "Runtime.exceptionThrown") errors.push(d.params.exceptionDetails.exception?.description || d.params.exceptionDetails.text);
  };
  const cdp = (method, params = {}) => new Promise((r) => { waiting.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
  const run = async (expression) => {
    const r = (await cdp("Runtime.evaluate", { expression, awaitPromise: true, returnByValue: true })).result;
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  const until = async (expression) => { for (let i = 0; i < 60; i++) { if (await run(expression)) return true; await sleep(150); } return false; };
  const shot = async (name, selector) => {
    await run(`document.querySelectorAll(".reveal").forEach((e) => e.classList.add("in")); document.querySelector(${JSON.stringify(selector)}).scrollIntoView({ block: "start", behavior: "instant" })`);
    await sleep(900);
    const r = await cdp("Page.captureScreenshot", { format: "png" });
    writeFileSync(join(dir, name + ".png"), Buffer.from(r.result.data, "base64"));
  };
  const names = (body) => run(`[...document.querySelectorAll("${body} a.name")].map((a) => a.textContent)`);
  const lead = (body, name) => run(`(() => { const a = [...document.querySelectorAll("${body} a.name")].find((x) => x.textContent === "${name}"); return a ? a.className + "|" + getComputedStyle(a).textShadow : ""; })()`);
  const press = (box, value) => run(`document.querySelector('${box} button[data-v="${value}"]').click()`);
  await cdp("Runtime.enable"); await cdp("Page.enable");
  await cdp("Page.navigate", { url: site + "/#eashl" });

  const sort = (key) => run(`document.querySelector('#prosHead [data-sort="${key}"]').click()`);
  const find = (text) => run(`(() => { const i = document.querySelector("#prosFind"); i.value = ${JSON.stringify(text)}; i.dispatchEvent(new Event("input", { bubbles: true })); })()`);
  const column = (n) => run(`[...document.querySelectorAll("#pros tr")].map((r) => r.cells[${n}].textContent)`);
  check("EASHL players: skaters or goalies, and seven columns to sort by", await until(`document.querySelectorAll("#prosHead [data-sort]").length === 7`)
    && await run(`document.querySelectorAll("#prosGroup button").length === 2`));
  check("EASHL points, all time: by points a game, few games counting less", await until(`document.querySelector("#pros a.name")?.textContent === "Old_Star"`)
    && (await names("#pros")).slice(1, 3).join() === "Fewer_Games,Many_Games" && await run(`document.querySelector("#pros tr:nth-child(2) .strong").textContent === "2.00" && document.querySelector("#prosNote").textContent.includes("points per game")`), (await names("#pros")).join(", "));
  await shot("points-light", "#prosPeriod");
  await sort("goals");
  check("EASHL goals, all time: the career leader first", await until(`document.querySelector("#pros tr:nth-child(2) a.name")?.textContent === "Many_Games"`) && (await names("#pros"))[0] === "Old_Star", (await names("#pros")).join(", "));
  await until(`document.querySelector("#pros a.name.lead")`);
  const gold = await lead("#pros", "Old_Star");
  check("the leader's name glows in gold", /lead-1/.test(gold) && !/none/.test(gold), gold);
  const best = await names("#pros"), places = await column(0);
  await sort("goals");
  check("the same column again: turned round, everyone keeps their place", (await names("#pros")).join() === best.toReversed().join() && (await column(0)).join() === places.toReversed().join()
    && await run(`document.querySelector("#prosHead [aria-sort]").getAttribute("aria-sort") === "ascending"`), (await names("#pros")).join(", "));
  await sort("goals");
  await find("many_g");
  check("a name looked for, whatever its case, with its place in the whole list", (await names("#pros")).join() === "Many_Games" && (await column(0)).join() === "2", (await column(0)).join());
  await find("nobody at all");
  check("nobody by that name: it says so", await run(`document.querySelector("#pros").textContent === "No player matches."`));
  await find("");
  check("an emptied search has everyone again", (await names("#pros")).join() === best.join());
  await press("#prosPeriod", "week");
  check("EASHL goals, this week: only this week's players", await until(`document.querySelector("#pros a.name")?.textContent === "This_Monday"`)
    && !(await names("#pros")).includes("Old_Star"), (await names("#pros")).join(", "));
  check("the pressed buttons follow", await run(`document.querySelectorAll("#prosPeriod [aria-pressed=true]").length === 1 && document.querySelector("#prosPeriod [aria-pressed=true]").dataset.v === "week"`));
  await press("#prosGroup", "goalies");
  check("EASHL save %, this week: goalie columns, few games last", await until(`document.querySelector("#pros a.name")?.textContent === "Three_Better"`)
    && (await names("#pros")).at(-1) === "One_Perfect" && await run(`document.querySelector("#prosNote").textContent.includes("3 games")`), (await names("#pros")).join(", "));
  await sort("gaa");
  check("EASHL goals against, this week: the lowest first, few games last", (await names("#pros")).join() === "Three_Better,Three_Good,One_Perfect", (await names("#pros")).join(", "));
  await sort("gaa");
  check("turned round, few games stay last", (await names("#pros")).join() === "Three_Good,Three_Better,One_Perfect", (await names("#pros")).join(", "));
  await press("#boardPeriod", "week");
  check("Ranked, this week: the rating gained", await until(`document.querySelector("#boardValue").textContent === "Gained" && document.querySelector("#board .strong")?.textContent === "+16"`),
    await run(`document.querySelector("#board").innerText`));
  const to = async (hash) => { await run(`location.hash = "${hash}"`); await until(`document.querySelector("#${hash}").offsetHeight > 0`); };
  await to("versus"); await shot("standings-light", "#versus"); await to("eashl");
  await shot("eashl-light", "#prosPeriod");
  await run(`document.documentElement.dataset.theme = "dark"`);
  await to("versus"); await shot("standings-dark", "#versus"); await to("eashl");
  await press("#prosGroup", "skaters"); await press("#prosPeriod", "all");
  await until(`document.querySelector("#pros a.name")?.textContent === "Old_Star"`);
  await shot("eashl-dark", "#prosPeriod");
  await cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 2, mobile: true });
  await shot("phone-dark", "#prosPeriod");
  check("a phone's page does not scroll sideways", await run(`document.documentElement.scrollWidth <= innerWidth`), await run(`document.documentElement.scrollWidth + " of " + innerWidth`));
  check("a phone sorts from a list", await run(`(() => { const s = document.querySelector("#prosSort"); if (!s.offsetHeight) return false; s.value = "wins"; s.dispatchEvent(new Event("change", { bubbles: true }));
    return document.querySelector("#prosHead [aria-sort] button").dataset.sort === "wins" && document.querySelector("#prosHead [aria-sort]").offsetWidth > 0; })()`));
  await cdp("Emulation.clearDeviceMetricsOverride");
  // More players than the servers here have.
  await run(`(() => { const real = window.fetch, players = Array.from({ length: 120 }, (_, i) => ({ name: "Player_" + i, club: i % 2 ? "Night Owls" : "", games: 10, goals: 120 - i, assists: 0, points: 120 - i, plus_minus: 0, wins: i, losses: 0, otl: 0 }));
    window.fetch = (u, o) => String(u).includes("/api/eashl/players") ? Promise.resolve(new Response(JSON.stringify({ goalies: false, min_games: 1, players }), { headers: { "Content-Type": "application/json" } })) : real(u, o); })()`);
  await press("#prosPeriod", "month");
  check("a long list: 50 first", await until(`document.querySelectorAll("#pros tr").length === 50 && !document.querySelector("#prosMore").hidden`), await run(`document.querySelector("#prosNote").textContent`));
  await sort("ppg");
  await shot("long-list", "#eashl");
  await find("player_119");
  check("a long list: someone past the 50 is found", (await column(0)).join() === "120", (await column(0)).join());
  await find("night owls");
  check("a long list: a club's players", (await names("#pros")).length === 50 && await run(`/of 60/.test(document.querySelector("#prosNote").textContent)`));
  await find("");
  for (let i = 0; i < 2; i++) await run(`document.querySelector("#prosMore").click()`);
  check("a long list: Show more, to the end", await run(`document.querySelectorAll("#pros tr").length === 120 && document.querySelector("#prosMore").hidden`));
  await cdp("Page.navigate", { url: site + "/player/Old_Star" });
  check("the profile names the boards led", await until(`document.querySelectorAll(".chip.lead-1").length === 2`), await run(`[...document.querySelectorAll(".chip.lead")].map((c) => c.textContent).join(" | ")`));
  await shot("profile", ".p-head");
  check("no script errors", !errors.length, errors.join(" | "));
} finally {
  browser.kill();
  await sleep(500);
  try { rmSync(profile, { recursive: true, force: true }); } catch {}
  const failed = checks.filter((c) => !c.ok).length;
  writeFileSync(join(dir, "result.json"), JSON.stringify({ passed: checks.length - failed, failed, checks }, null, 2) + "\n");
  console.log(`${checks.length - failed} passed, ${failed} failed`);
  process.exitCode = failed || !checks.length ? 1 : 0;
}
