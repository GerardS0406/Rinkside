// The website's EASHL page in real headless Chrome over the DevTools protocol, against the servers `rinkside-blaze-harness eashlsite
// --hold` keeps up: a build trained, equipped, dressed and saved, presets, a conflict, a club made and left, the leaderboard.
//
//   rinkside-blaze-harness eashlsite --match <rinkside-match> --out <dir> --hold 600     (prints the site's address)
//   node tools/e2e/eashl_page_test.mjs <run dir> <site> [chrome exe]
//
// <run dir>\result.json has every check, *.png the pages in both themes and on a phone's width. Exit 1 on a failure.
import { spawn } from "node:child_process";
import { mkdirSync, writeFileSync, rmSync } from "node:fs";
import { join, resolve } from "node:path";

const [dirArg, siteArg, chromeArg] = process.argv.slice(2);
if (!siteArg) throw new Error("usage: eashl_page_test.mjs <run dir> <site> [chrome exe]");
const site = siteArg.replace(/\/$/, ""), dir = resolve(dirArg), profile = join(dir, "chrome-profile"), port = 9300 + Math.floor(Math.random() * 600);
mkdirSync(dir, { recursive: true });
const checks = [];
const check = (name, ok, detail = "") => { checks.push({ name, ok: !!ok, detail }); console.log(`${ok ? "ok  " : "FAIL"} ${name}${!ok && detail !== "" ? ": " + JSON.stringify(detail).slice(0, 400) : ""}`); };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const browser = spawn(chromeArg || "C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe", ["--headless=new", `--remote-debugging-port=${port}`,
  `--user-data-dir=${profile}`, "--no-first-run", "--window-size=1360,950", "about:blank"], { stdio: "ignore" });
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
    if (d.method === "Network.responseReceived" && d.params.response.status === 404 && d.params.response.url.startsWith(site) && !d.params.response.url.includes("/updates/")) errors.push(`404 ${d.params.response.url}`);
    if (d.method === "Page.javascriptDialogOpening") cdp("Page.handleJavaScriptDialog", { accept: true });
  };
  const cdp = (method, params = {}) => new Promise((r) => { waiting.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
  const run = async (expression) => {
    const r = (await cdp("Runtime.evaluate", { expression, awaitPromise: true, returnByValue: true })).result;
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  const until = async (expression) => { for (let i = 0; i < 70; i++) { if (await run(expression).catch(() => false)) return true; await sleep(120); } return false; };
  const shot = async (name, whole) => {
    await sleep(500);
    const h = whole ? await run("Math.min(4200, document.documentElement.scrollHeight)") : 0, w = await run("innerWidth");
    const r = await cdp("Page.captureScreenshot", { format: "png", captureBeyondViewport: !!whole, ...(whole ? { clip: { x: 0, y: 0, width: w, height: h, scale: 1 } } : {}) });
    writeFileSync(join(dir, name + ".png"), Buffer.from(r.result.data, "base64"));
  };
  const S = JSON.stringify;
  const click = (selector) => run(`(() => { const b = document.querySelector(${S(selector)}); if (!b || b.disabled) return false; b.click(); return true; })()`);
  const text = (selector) => run(`document.querySelector(${S(selector)})?.innerText.replace(/\\s+/g, " ").trim() || ""`);
  const has = (selector) => run(`!!document.querySelector(${S(selector)})?.getClientRects().length`);
  const set = (selector, value, event = "input") => run(`(() => { const i = document.querySelector(${S(selector)}); i.value = ${S(value)}; i.dispatchEvent(new Event("input", { bubbles: true })); if (${S(event)} === "change") i.dispatchEvent(new Event("change", { bubbles: true })); })()`);
  const form = async (values) => { for (const [k, v] of Object.entries(values)) await run(`(() => { const i = document.querySelector('#sheet [name="${k}"]'); if (i.type === "checkbox") i.checked = ${!!v}; else if (i.type === "radio") document.querySelector('#sheet [name="${k}"][value="${v}"]').checked = true; else { i.value = ${S(v)}; i.dispatchEvent(new Event("input", { bubbles: true })); } })()`); await run(`document.querySelector("#sheet form").requestSubmit()`); };
  const closed = () => until(`!document.querySelector("#sheet").open`);
  const call = (path, token, body) => fetch(`${site}/api/${path}`, { method: "POST", headers: { "Content-Type": "application/json", ...(token ? { Authorization: `Bearer ${token}` } : {}) }, body: S(body) }).then((r) => r.json());
  const open = async (path) => { await cdp("Page.navigate", { url: site + path }); await until(`document.readyState === "complete"`); };
  const signIn = async (username) => { const r = await call("login", null, { username, password: "hut-site-check-1" }); await run(`localStorage.setItem("rs-session", ${S(S({ token: r.token, username }))})`); return r.token; };
  const narrow = (width, height) => cdp("Emulation.setDeviceMetricsOverride", { width, height, deviceScaleFactor: 1, mobile: width < 500 });
  for (const d of ["Runtime", "Page", "Network"]) await cdp(`${d}.enable`);
  await cdp("Network.setCacheDisabled", { cacheDisabled: true });

  // ---- signed out ----
  await open("/"); await run("localStorage.clear()"); await open("/");
  check("home: the EASHL tab leads to the page", await run(`[...document.querySelectorAll("#nav a")].some((a) => a.innerText === "EASHL" && new URL(a.href).pathname === "/eashl")`));
  await open("/#eashl"); check("the old address leads there", await until(`location.pathname === "/eashl"`));
  await open("/#clubs"); check("the old clubs address too", await until(`location.pathname === "/eashl/clubs"`));
  await open("/eashl");
  check("the leaderboard is the first thing", await until(`/Leaderboard/.test(document.querySelector("[data-tab][aria-current]")?.innerText) && !!document.querySelector("[data-period]")`));
  check("signed out: the title, not a pro", await has("#title") && !(await has("#hero")));
  const tabs = () => run(`[...document.querySelectorAll("[data-tab]")].filter((a) => a.offsetHeight > 0).map((a) => a.dataset.tab).join()`);
  check("signed out: only the leaderboard and the clubs", (await tabs()) === "players,clubs", await tabs());
  for (const own of ["club", "tracker"]) { await open(`/eashl/${own}`); check(`signed out: the address of ${own} asks to sign in`, await until(`/Sign in to see your/.test(document.querySelector("#view").innerText)`)); }
  await open("/eashl/pro"); check("signed out: My Pro's address asks to sign in", await until(`/Sign in to build your pro/.test(document.querySelector("#view").innerText)`));

  // ---- a player whose game never brought a pro ----
  await signIn("no_pro"); await open("/eashl/pro");
  check("no pro yet: how to get one", await until(`/Start the game and sign in once/.test(document.querySelector("#view").innerText)`), await text("#view"));

  // ---- the pro ----
  const token = await signIn("web_center"), pro = () => call("eashl/pro", token, {});
  const act = (body) => call("eashl/build", token, body);
  const active = (p, slot) => p.positions.find((x) => x.slot === slot).builds.find((b) => b.active);
  await open("/eashl/pro");
  check("my pro is at the top, with five positions", await until(`document.querySelectorAll("#hero .hero-five a").length === 5`), await text("#hero"));
  check("signed in: every tab", (await tabs()) === "players,pro,club,tracker,clubs", await tabs());
  const before = active(await pro(), 2);
  await click('[data-at="2"]'); await until(`document.querySelector('[data-at="2"]').getAttribute("aria-pressed") === "true"`);
  check("the Hockey Shop: four pieces with three slots each, the packs on a tab beside them", await run(`document.querySelectorAll(".gear-card").length === 4 && document.querySelectorAll("[data-slot]").length === 12 && !!document.querySelector('[data-shelf="packs"]') && !document.querySelector(".boost-pack")`), await text("#view"));
  await shot("shop-light", true);
  await click('[data-slot="0"]'); await until(`document.querySelector("#sheet").open`);
  check("a skate slot takes speed, not shot power", /Speed/.test(await text("#sheet")) && !/Shot/.test(await text("#sheet")), await text("#sheet"));
  await shot("boost-picker"); await click('#sheet [data-item="2"]'); await closed();
  await click('[data-slot="1"]'); await until(`document.querySelector("#sheet").open`); await click('#sheet [data-item="5"]'); await closed();
  await click('[data-slot="2"]'); await until(`document.querySelector("#sheet").open`); await click('#sheet [data-item="8"]'); await closed();
  check("boosts raise the overall, as in the game", +(await text('.build[aria-pressed="true"] b')) > before.overall, `${before.overall} ${await text('.build[aria-pressed="true"] b')}`);
  check("the +7 is in the slot, and not saved yet", /Speed/.test(await text('[data-slot="0"]')) && /\+7/.test(await text(".side")) && /Not saved/.test(await text("[data-bar]")), await text("[data-bar]"));
  await click('[data-slot="9"]'); await until(`document.querySelector("#sheet").open`);
  check("the same boost can't go in a second place", await run(`document.querySelector('#sheet [data-item="2"]').disabled && !document.querySelector('#sheet [data-item="1"]').disabled`)); await click("#sheet [data-close]");

  await click('[data-section="attributes"]'); await until(`!!document.querySelector(".attr")`);
  check("each category has 2,500 XP", await run(`[...document.querySelectorAll("[data-left]")].map((b) => b.innerText).join()`) === "2,500,2,500,2,500", await text(".cats-row"));
  // The type the rig's Center had when this was read off the game's screen.
  await click('[data-type="6"]'); await set('[data-attr="7"] [data-range]', "87");
  check("87 Deking takes 520 XP, as in the game", (await text('[data-left="0"]')) === "1,980" && /^87/.test(await text('[data-attr="7"] output')), await text('[data-attr="7"]'));
  await click('[data-attr="7"] [data-step="1"]'); await click('[data-attr="7"] [data-step="-1"]');
  check("a step up and down is where it was", (await text('[data-left="0"]')) === "1,980");
  await run(`document.querySelectorAll('[data-cat="0"] [data-range]').forEach((r) => { r.value = 99; r.dispatchEvent(new Event("input", { bubbles: true })); })`);
  check("nothing goes over its cap or the XP", await run(`+document.querySelector('[data-left="0"]').innerText.replace(/\\D/g, "") >= 0 && !/^99/.test(document.querySelector('[data-attr="25"] output').innerText)`), await text('[data-left="0"]'));
  await shot("attributes-light", true);
  await click('[data-reset="0"]'); await set('[data-attr="7"] [data-range]', "87", "change");
  const shownOverall = await text('.build[aria-pressed="true"] b');

  await click('[data-section="edit"]'); await until(`!!document.querySelector('[data-choose="stick"]')`);
  await shot("equipment-light", true);
  await click('[data-choose="stick"]'); await until(`document.querySelector("#sheet").open`); await sleep(400);
  check("27 sticks, each with its picture", await run(`document.querySelectorAll("#sheet [data-option]").length === 27 && [...document.querySelectorAll("#sheet img")].slice(0, 6).every((i) => i.naturalWidth > 0)`)); await shot("stick-picker");
  await click('#sheet [data-option="stick/5"]'); await closed();
  await click('[data-sub="info"]'); await until(`!!document.querySelector('[data-text="first"]')`);
  await set('[data-text="last"]', "Tester", "change"); await set('[data-number="number"]', "91", "change"); await set('[data-number="height"]', "75", "change");
  await shot("info-light", true);
  await click('[data-sub="look"]'); await until(`!!document.querySelector('[data-choose="hair_color"]')`);
  await click('[data-option="gender/1"]'); await until(`!document.querySelector('[data-option="head_kind/0"]')`);
  await click('[data-choose="head"]'); await until(`document.querySelector("#sheet").open`);
  check("a woman has the game's two heads", await run(`document.querySelectorAll("#sheet [data-option]").length`) === 2); await click("#sheet [data-option]"); await closed();
  await shot("look-light", true);
  await click('[data-sub="custom"]'); await until(`!!document.querySelector('[data-choose="visor"]')`); await shot("custom-light", true);
  await click("[data-save]");
  check("saved, and said so", await until(`/^Saved/.test(document.querySelector("[data-bar]").innerText)`), await text("[data-bar]"));
  let p = await pro(), b = active(p, 2);
  check("the server has all of it", b.ratings[7] === 87 && b.boosts[0] === 2 && b.settings.stick === 5 && b.settings.number === 91 && b.settings.height === 75 && p.shared.last === "Tester" && p.shared.gender === 1, { b, s: p.shared });
  check("the overall shown is the server's", shownOverall === `${b.overall}`, `${shownOverall} ${b.overall}`);
  check("and nothing else changed", b.settings.skates === before.settings.skates && b.ratings[13] === before.ratings[13] && b.id === before.id);

  // ---- presets ----
  await click('[data-section="shop"]'); await click("[data-new]"); await until(`document.querySelector("#sheet").open`); await shot("new-build");
  await form({ name: "Playmaker" }); await closed();
  check("a new build: selected, from zero, not active", await until(`/Playmaker/.test(document.querySelector('.build[aria-pressed="true"]').innerText) && document.querySelectorAll('[data-left]').length === 3`) && (await text('[data-left="0"]')) === "2,500" && !(await run(`!!document.querySelector('.build[aria-pressed="true"] .on-ice')`)), await text(".builds"));
  await click("[data-use]");
  check("set active", await until(`!!document.querySelector('.build[aria-pressed="true"] .on-ice')`) && active(await pro(), 2).name === "Playmaker");
  await click("[data-rename]"); await until(`document.querySelector("#sheet").open`); await form({ name: "Setup man" }); await closed();
  check("renamed", await until(`/Setup man/.test(document.querySelector(".builds").innerText)`));
  await shot("builds-light");
  const first = (await pro()).positions.find((x) => x.slot === 2).builds.find((x) => !x.active);
  await click(`[data-build="${first.id}"]`); await until(`!!document.querySelector("[data-delete]")`); await click("[data-delete]"); await until(`document.querySelector("#sheet").open`); await click("#sheet [data-yes]"); await closed();
  check("deleted after a question", (await pro()).positions.find((x) => x.slot === 2).builds.every((x) => x.id !== first.id));

  // ---- boost packs ----
  await click('[data-section="shop"]'); await click('[data-shelf="packs"]');
  check("a forward has six packs, each with its picture and overall", await until(`document.querySelectorAll(".boost-pack").length === 6 && [...document.querySelectorAll(".boost-pack")].every((p) => p.querySelector("img").naturalWidth > 0 && +p.querySelector("b").innerText > 60 && p.offsetHeight < 130 && p.querySelector("span").offsetWidth > 80)`), await text("#view"));
  const plain = await text('.build[aria-pressed="true"] b'), sniper = await text('[data-pack="156"] b');
  await click('.boost-pack[data-pack="156"]');
  check("the Sniper pack: its ratings beside the build's own, its overall on the build", await until(`document.querySelector('.boost-pack[data-pack="156"]').getAttribute("aria-pressed") === "true"`) && /Wrist Shot Accuracy yours 65 82/.test(await text(".side")) && (await text('.build[aria-pressed="true"] b')) === sniper && /Sniper pack/.test(await text('.build[aria-pressed="true"]')), await text(".side"));
  await shot("packs-light", true);
  await click("[data-save]"); await until(`/^Saved/.test(document.querySelector("[data-bar]").innerText)`); b = active(await pro(), 2);
  check("saved: the pack, its overall, the build's own ratings as they were", b.pack === 156 && `${b.overall}` === sniper && b.ratings[24] === 65, b);
  await click('[data-section="attributes"]'); check("the attributes say that the pack is played", await until(`/You play with the Sniper pack/.test(document.querySelector("#view").innerText)`)); await shot("attributes-pack", true);
  await click('[data-section="shop"]'); await click('[data-shelf="boosts"]'); check("so do the boosts", await until(`/You play with the Sniper pack/.test(document.querySelector(".pack-on")?.innerText || "")`)); await shot("boosts-pack", true);
  await click("[data-copy]"); await until(`document.querySelector("#sheet").open`); await form({ name: "With pack" }); await closed();
  check("a duplicate has the pack too", await until(`/With pack Sniper pack/.test(document.querySelector('.build[aria-pressed="true"]').innerText.replace(/\\s+/g, " "))`), await text(".builds"));
  await click("[data-delete]"); await until(`document.querySelector("#sheet").open`); await click("#sheet [data-yes]"); await closed();
  await click(".pack-on [data-pack]"); await click("[data-save]"); await until(`/^Saved/.test(document.querySelector("[data-bar]").innerText)`);
  check("taken off: the build is as it was", active(await pro(), 2).pack === -1 && (await text('.build[aria-pressed="true"] b')) === plain);

  // ---- changed on both sides ----
  await click('[data-section="edit"]'); await click('[data-sub="info"]'); await until(`!!document.querySelector('[data-number="number"]')`);
  await set('[data-number="number"]', "44", "change");
  b = active(await pro(), 2); await act({ do: "save", id: b.id, rev: b.rev, set: { number: 7 } });
  await click("[data-save]");
  check("a build changed elsewhere isn't saved over: the page asks", await until(`!!document.querySelector("[data-mine]")`) && active(await pro(), 2).settings.number === 7, await text("[data-bar]"));
  await shot("conflict"); await click("[data-mine]"); await until(`!!document.querySelector("[data-save]")`); await click("[data-save]"); await until(`/^Saved/.test(document.querySelector("[data-bar]").innerText)`);
  check("kept: this page's number is saved", active(await pro(), 2).settings.number === 44);
  await set('[data-number="number"]', "45", "change"); await click("[data-undo]");
  check("undone", await run(`document.querySelector('[data-number="number"]').value`) === "44" && await run(`document.querySelector("[data-bar]").hidden`));

  // ---- the goalie ----
  await click('[data-at="5"]'); await click('[data-section="shop"]');
  check("a goalie's shop has five pieces", await until(`document.querySelectorAll(".gear-card").length === 5`)); await shot("goalie-shop", true);
  await click('[data-shelf="packs"]'); check("and three packs", await until(`document.querySelectorAll(".boost-pack").length === 3`)); await shot("goalie-packs", true);
  await click('[data-section="edit"]'); await click('[data-sub="equipment"]'); await until(`!!document.querySelector("[data-zone]")`);
  await set('[data-zone="pads_colors/0"]', "#c8102e", "change"); await click('[data-one-color="pads_colors"]'); await shot("goalie-equipment", true); await click("[data-save]"); await until(`/^Saved/.test(document.querySelector("[data-bar]").innerText)`);
  check("the pads are red all over", active(await pro(), 5).settings.pads_colors.every((c) => c === "#c8102e"));

  // ---- clubs ----
  await click('[data-tab="club"]'); await until(`!!document.querySelector('[data-do="create"]')`); await shot("no-club");
  await click('[data-do="create"]'); await until(`document.querySelector("#sheet").open`); await shot("create-club");
  await form({ name: "Harness HC", abbr: "HRN", region: "9", team: "30", about: "For the page test", door: "open" });
  check("a taken name is refused, with the reason", await until(`/Another club/.test(document.querySelector("#sheet .said")?.innerText || "")`), await text("#sheet"));
  await form({ name: "Page Test HC" }); await closed();
  check("a club is made: name, record, its owner", await until(`/Page Test HC/.test(document.querySelector("#view h2")?.innerText) && /Owner/.test(document.querySelector("#view").innerText)`), await text("#view"));
  check("the top says so too", /Page Test HC/.test(await text("#hero"))); await shot("my-club", true);
  await click('[data-do="settings"]'); await until(`document.querySelector("#sheet").open`); await form({ about: "Changed", door: "ask" }); await closed();
  check("its settings are changed", await until(`/Changed/.test(document.querySelector("#view").innerText) && /Ask to join/.test(document.querySelector("#view").innerText)`), await text("#view"));
  await click('[data-do="invite"]'); await until(`document.querySelector("#sheet").open`); await form({ player: "nobody_at_all" });
  check("an invitation to nobody says so", await until(`/Nobody/.test(document.querySelector("#sheet .said")?.innerText || "")`)); await click("#sheet [data-close]");
  await click('[data-tab="clubs"]'); await until(`!!document.querySelector("[data-club]")`); await set("[data-club]", "test hc");
  check("found by a part of its name", await until(`/Page Test HC/.test(document.querySelector(".club-row")?.innerText || "")`), await text("#view")); await click(".club-row");
  check("a club has a page", await until(`/This is your club/.test(document.querySelector("#view").innerText)`), await text("#view"));
  await click('[data-tab="club"]'); await until(`!!document.querySelector('[data-do="leave"]')`); await click('[data-do="leave"]'); await until(`document.querySelector("#sheet").open`);
  check("leaving alone says that the club goes", /gone for good/.test(await text("#sheet"))); await click("#sheet [data-yes]"); await closed();
  check("left", await until(`!!document.querySelector('[data-do="create"]')`));

  // ---- the tracker, the dark theme, a phone ----
  await click('[data-tab="tracker"]');
  check("the tracker has every position", await until(`document.querySelectorAll("[data-spot]").length === 6`)); await click('[data-spot="0"]');
  check("a position without games says so", /No EASHL games/.test(await text("#view")), await text("#view")); await shot("tracker");
  await click('#theme [data-v="dark"]'); await click('[data-tab="pro"]'); await until(`!!document.querySelector(".positions")`); await click('[data-at="0"]'); await click('[data-section="shop"]'); await shot("packs-dark", true); await click('[data-shelf="boosts"]'); await shot("shop-dark", true); await click('[data-section="attributes"]'); await shot("attributes-dark", true);
  await narrow(390, 844); await sleep(300);
  for (const s of ["shop", "attributes", "edit"]) { await click(`[data-section="${s}"]`); await sleep(200); check(`phone: ${s} fits the width`, await run(`document.documentElement.scrollWidth <= innerWidth`), await run(`document.documentElement.scrollWidth`)); await shot(`phone-${s}`, true); }
  await click('[data-section="shop"]'); await click('[data-shelf="packs"]'); await sleep(200); check("phone: the packs fit the width", await run(`document.documentElement.scrollWidth <= innerWidth`)); await shot("phone-packs", true);
  await click('#theme [data-v="light"]'); await click('[data-tab="players"]'); await sleep(400); check("phone: the leaderboard fits the width", await run(`document.documentElement.scrollWidth <= innerWidth`)); await shot("phone-board", true);
  check("no script errors, nothing missing", errors.length === 0, errors.slice(0, 5));
} catch (e) { check("the run went to its end", false, e.stack); }
finally {
  const gone = new Promise((r) => browser.once("exit", r));
  browser.kill(); await Promise.race([gone, sleep(4000)]);
  for (let i = 0; i < 5; i++) { try { rmSync(profile, { recursive: true, force: true }); break; } catch { await sleep(500); } }
  writeFileSync(join(dir, "result.json"), JSON.stringify(checks, null, 1));
}
const bad = checks.filter((c) => !c.ok).length;
console.log(`${checks.length - bad} passed, ${bad} failed`);
process.exit(bad ? 1 : 0);
