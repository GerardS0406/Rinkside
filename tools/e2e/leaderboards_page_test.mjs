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
  const press = (box, value, key = "v") => run(`document.querySelector('${box} button[data-${key}="${value}"]').click()`);
  await cdp("Runtime.enable"); await cdp("Page.enable");
  await cdp("Page.navigate", { url: site + "/eashl" });

  const sort = (key) => run(`document.querySelector('#view [data-by="${key}"]').click()`);
  const find = (text) => run(`(() => { const i = document.querySelector("[data-find]"); i.value = ${JSON.stringify(text)}; i.dispatchEvent(new Event("input", { bubbles: true })); })()`);
  const column = (n) => run(`[...document.querySelectorAll("#view tbody tr")].map((r) => r.cells[${n}].textContent)`);
  check("EASHL players: skaters or goalies, and seven columns to sort by", await until(`document.querySelectorAll("#view [data-by]").length === 7`)
    && await run(`document.querySelectorAll("[data-groups] button").length === 2`));
  check("EASHL points, all time: by points a game, few games counting less", await until(`document.querySelector("#view tbody a.name")?.textContent === "Old_Star"`)
    && (await names("#view")).slice(1, 3).join() === "Fewer_Games,Many_Games" && await run(`document.querySelector("#view tbody tr:nth-child(2) .strong").textContent === "2.00" && document.querySelector("#view .count").textContent.includes("points per game")`), (await names("#view")).join(", "));
  await shot("points-light", "[data-periods]");
  await sort("goals");
  check("EASHL goals, all time: the career leader first", await until(`document.querySelector("#view tbody tr:nth-child(2) a.name")?.textContent === "Many_Games"`) && (await names("#view"))[0] === "Old_Star", (await names("#view")).join(", "));
  await until(`document.querySelector("#view tbody a.name.lead")`);
  const gold = await lead("#view", "Old_Star");
  check("the leader's name glows in gold", /lead-1/.test(gold) && !/none/.test(gold), gold);
  const best = await names("#view"), places = await column(0);
  await sort("goals");
  check("the same column again: turned round, everyone keeps their place", (await names("#view")).join() === best.toReversed().join() && (await column(0)).join() === places.toReversed().join()
    && await run(`document.querySelector("#view [aria-sort]").getAttribute("aria-sort") === "ascending"`), (await names("#view")).join(", "));
  await sort("goals");
  await find("many_g");
  check("a name looked for, whatever its case, with its place in the whole list", (await names("#view")).join() === "Many_Games" && (await column(0)).join() === "2", (await column(0)).join());
  await find("nobody at all");
  check("nobody by that name: it says so", await run(`document.querySelector("[data-body]").textContent === "No player matches."`));
  await find("");
  check("an emptied search has everyone again", (await names("#view")).join() === best.join());
  await press("[data-periods]", "week", "period");
  check("EASHL goals, this week: only this week's players", await until(`document.querySelector("#view tbody a.name")?.textContent === "This_Monday"`)
    && !(await names("#view")).includes("Old_Star"), (await names("#view")).join(", "));
  check("the pressed buttons follow", await run(`document.querySelectorAll("[data-periods] [aria-pressed=true]").length === 1 && document.querySelector("[data-periods] [aria-pressed=true]").dataset.period === "week"`));
  await press("[data-groups]", "goalies", "group");
  check("EASHL save %, this week: goalie columns, few games last", await until(`document.querySelector("#view tbody a.name")?.textContent === "Three_Better"`)
    && (await names("#view")).at(-1) === "One_Perfect" && await run(`document.querySelector("#view .count").textContent.includes("3 games")`), (await names("#view")).join(", "));
  await sort("gaa");
  check("EASHL goals against, this week: the lowest first, few games last", (await names("#view")).join() === "Three_Better,Three_Good,One_Perfect", (await names("#view")).join(", "));
  await sort("gaa");
  check("turned round, few games stay last", (await names("#view")).join() === "Three_Good,Three_Better,One_Perfect", (await names("#view")).join(", "));
  await shot("eashl-light", "[data-periods]");
  await run(`document.documentElement.dataset.theme = "dark"`);
  await press("[data-groups]", "skaters", "group"); await press("[data-periods]", "all", "period");
  await until(`document.querySelector("#view tbody a.name")?.textContent === "Old_Star"`);
  await shot("eashl-dark", "[data-periods]");
  await cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 2, mobile: true });
  await shot("phone-dark", "[data-periods]");
  check("a phone's page does not scroll sideways", await run(`document.documentElement.scrollWidth <= innerWidth`), await run(`document.documentElement.scrollWidth + " of " + innerWidth`));
  check("a phone sorts from a list", await run(`(() => { const s = document.querySelector("[data-sort]"); if (!s.offsetHeight) return false; s.value = "wins"; for (const e of ["input", "change"]) s.dispatchEvent(new Event(e, { bubbles: true }));
    return document.querySelector("#view [aria-sort] button").dataset.by === "wins" && document.querySelector("#view [aria-sort]").offsetWidth > 0; })()`));
  await cdp("Emulation.clearDeviceMetricsOverride");
  // More players than the servers here have.
  await run(`(() => { const real = window.fetch, players = Array.from({ length: 120 }, (_, i) => ({ name: "Player_" + i, club: i % 2 ? "Night Owls" : "", games: 10, goals: 120 - i, assists: 0, points: 120 - i, plus_minus: 0, wins: i, losses: 0, otl: 0 }));
    window.fetch = (u, o) => String(u).includes("api/eashl/players") ? Promise.resolve(new Response(JSON.stringify({ goalies: false, min_games: 1, players }), { headers: { "Content-Type": "application/json" } })) : real(u, o); })()`);
  await press("[data-periods]", "month", "period");
  check("a long list: 50 first", await until(`document.querySelectorAll("#view tbody tr").length === 50 && !!document.querySelector("[data-more]")`), await run(`document.querySelector("#view .count").textContent`));
  await sort("ppg");
  await shot("long-list", "#view");
  await find("player_119");
  check("a long list: someone past the 50 is found", (await column(0)).join() === "120", (await column(0)).join());
  await find("night owls");
  check("a long list: a club's players", (await names("#view")).length === 50 && await run(`/of 60/.test(document.querySelector("#view .count").textContent)`));
  await find("");
  for (let i = 0; i < 2; i++) await run(`document.querySelector("[data-more]").click()`);
  check("a long list: Show more, to the end", await run(`document.querySelectorAll("#view tbody tr").length === 120 && !document.querySelector("[data-more]")`));
  // The ranked standings are still on the home page.
  await cdp("Page.navigate", { url: site + "/#versus" });
  await until(`document.querySelector("#boardPeriod button")`);
  await press("#boardPeriod", "week");
  check("Ranked, this week: the rating gained", await until(`document.querySelector("#boardValue").textContent === "Gained" && document.querySelector("#board .strong")?.textContent === "+16"`),
    await run(`document.querySelector("#board").innerText`));
  await shot("standings-light", "#versus");
  await run(`document.documentElement.dataset.theme = "dark"`);
  await shot("standings-dark", "#versus");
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
