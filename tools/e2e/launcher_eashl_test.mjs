// E2E: the launcher's EASHL tab, in the real launcher (WebView2 over the DevTools protocol) with its own config folder, against the servers
// `rinkside-blaze-harness eashlsite --hold` keeps up. What the frame may reach is launcher_hut_test.mjs's.
//
//   node tools/e2e/launcher_eashl_test.mjs <rinkside.exe> <run dir> <site>
//
// What could fail: a blank frame, the page not signed in, a POST that loses its body or its session, the token in the page's reach, pictures
// that don't load or are asked for again at each redraw, HUT and EASHL in one another's place, the page asking while another tab is open, a
// sign-out that leaves the old player's page.
import { spawn } from "node:child_process";
import fs from "node:fs";
import http from "node:http";
import path from "node:path";

const [exe, dir, site] = process.argv.slice(2);
if (!site) throw new Error("usage: launcher_eashl_test.mjs <rinkside.exe> <run dir> <site>");
const cfg = path.resolve(dir, "cfg");
fs.rmSync(dir, { recursive: true, force: true });
fs.mkdirSync(cfg, { recursive: true });
const checks = [];
const check = (name, ok, detail = "") => { checks.push({ name, ok: !!ok }); console.log(`${ok ? "ok  " : "FAIL"} ${name}${detail && !ok ? ": " + detail : ""}`); };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// The site, with what the launcher asked of it written down.
const asked = [];
const proxy = http.createServer(async (req, res) => {
  const body = []; for await (const b of req) body.push(b);
  asked.push({ method: req.method, url: req.url, auth: req.headers.authorization || "", at: Date.now() });
  const headers = { ...req.headers }; delete headers.host; delete headers.connection; delete headers["content-length"]; delete headers["transfer-encoding"];
  try {
    const r = await fetch(site + req.url, { method: req.method, headers, body: req.method === "GET" ? undefined : Buffer.concat(body), redirect: "manual" });
    const out = Object.fromEntries(r.headers); delete out["content-encoding"]; delete out["content-length"]; delete out["transfer-encoding"]; delete out.connection;
    res.writeHead(r.status, out).end(Buffer.from(await r.arrayBuffer()));
  } catch { res.writeHead(502).end(); }
});
await new Promise((r) => proxy.listen(0, "127.0.0.1", r));
const session = await fetch(`${site}/api/login`, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ username: "web_center", password: "hut-site-check-1" }) }).then((r) => r.json());
const call = (what, body = {}) => fetch(`${site}/api/eashl/${what}`, { method: "POST", headers: { "Content-Type": "application/json", Authorization: `Bearer ${session.token}` }, body: JSON.stringify(body) }).then((r) => r.json());
fs.writeFileSync(path.join(cfg, "launcher.json"), JSON.stringify({ server: `http://127.0.0.1:${proxy.address().port}`, token: session.token, username: session.username, auto_update: false, theme: "dark" }));

const port = 9300 + Math.floor(Math.random() * 600);
const app = spawn(exe, [], { stdio: "ignore", env: { ...process.env, RINKSIDE_CONFIG_DIR: cfg, WEBVIEW2_USER_DATA_FOLDER: path.resolve(dir, "webview"), WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS: `--remote-debugging-port=${port}` } });
try {
  let target;
  for (let i = 0; i < 60 && !target; i++) { await sleep(500); target = await fetch(`http://127.0.0.1:${port}/json`).then((r) => r.json()).then((l) => l.find((t) => t.type === "page")).catch(() => null); }
  if (!target) throw new Error("the launcher's page never answered on the debugging port");
  const errors = [];
  const attach = async (t) => {
    const ws = new WebSocket(t.webSocketDebuggerUrl), pending = new Map();
    await new Promise((r, e) => { ws.onopen = r; ws.onerror = e; });
    ws.onmessage = (m) => {
      const d = JSON.parse(m.data);
      if (d.id) { pending.get(d.id)?.(d.result ?? { error: d.error }); pending.delete(d.id); }
      if (d.method === "Runtime.exceptionThrown") errors.push(d.params.exceptionDetails.exception?.description || d.params.exceptionDetails.text);
    };
    let seq = 0;
    const send = (method, params = {}) => new Promise((r) => { pending.set(++seq, r); ws.send(JSON.stringify({ id: seq, method, params })); });
    await send("Runtime.enable");
    return { ws, send, id: t.id };
  };
  const main = await attach(target), send = main.send;
  // The framed page is a target of its own, and a new one after each sign-in or sign-out.
  let frame = null;
  const framed = async () => {
    const t = (await fetch(`http://127.0.0.1:${port}/json`).then((r) => r.json())).find((x) => x.type === "iframe" && x.url.startsWith("http://hut.localhost/eashl"));
    if (!t) throw new Error("no EASHL frame");
    if (frame?.id !== t.id) { frame?.ws.close(); frame = await attach(t); }
    return frame;
  };
  const value = (r) => { if (r.exceptionDetails || r.error) throw new Error(JSON.stringify(r.exceptionDetails?.exception?.description || r.error || r)); return r.result.value; };
  const run = async (expression) => value(await send("Runtime.evaluate", { expression, awaitPromise: true, returnByValue: true }));
  const inside = async (expression) => value(await (await framed()).send("Runtime.evaluate", { expression, awaitPromise: true, returnByValue: true }));
  const until = async (f, n = 80) => { for (let i = 0; i < n; i++) { if (await f().catch(() => false)) return true; await sleep(150); } return false; };
  const shot = async (name) => fs.writeFileSync(path.join(dir, name + ".png"), Buffer.from((await send("Page.captureScreenshot", { format: "png" })).data, "base64"));
  await until(() => run(`!!document.querySelector("#tabs [data-page=EASHL]") && !document.body.classList.contains("booting")`));

  const tab = (name) => run(`document.querySelector('#tabs [data-page="${name}"]').click()`);
  const inTab = (name) => inside(`document.querySelector('[data-tab="${name}"]').click()`);
  await tab("EASHL");
  check("the tab shows the leaderboard", await until(() => inside(`document.querySelectorAll("#view tbody tr, #view .note").length > 0`)));
  check("in the launcher's theme", await inside(`document.documentElement.dataset.theme === "dark"`));
  await sleep(700); await shot("leaderboard");
  check("the page has no token", await inside(`!JSON.stringify([window.RS_LAUNCHER, { ...localStorage }]).includes(${JSON.stringify(session.token)})`));
  await inTab("pro");
  check("my pro, signed in", await until(() => inside(`!!document.querySelector(".boost-slot")`)));
  await inside(`document.querySelectorAll('img[src*="pro/"]').forEach((i) => { i.loading = "eager"; })`);
  await until(() => inside(`[...document.images].every((i) => i.complete)`)); await sleep(500); await shot("my-pro");
  check("its pictures are there", await inside(`(() => { const all = [...document.querySelectorAll('img[src*="pro/"]')]; return all.length > 5 && all.every((i) => i.naturalWidth > 0); })()`));
  const count = async () => (await call("pro")).positions.reduce((n, p) => n + p.builds.length, 0), before = await count();
  await inside(`[...document.querySelectorAll("button")].find((b) => b.textContent.trim() === "Duplicate").click()`);
  await sleep(600);
  if (await inside(`!!document.querySelector("#sheet")?.open`)) await inside(`document.querySelector("#sheet form").requestSubmit()`);
  check("a build made in it is on the server", await until(async () => (await count()) === before + 1, 30), await inside(`document.querySelector("#view").innerText.slice(0, 300)`));
  check("the session goes with what is the player's own, and with nothing else", asked.some((x) => x.url === "/api/eashl/build" && x.auth) && asked.filter((x) => x.method === "GET" && ["/eashl", "/api/eashl", "/pro/"].some((p) => x.url.startsWith(p))).every((x) => !x.auth));
  const pictures = asked.filter((x) => x.url.startsWith("/pro/")).map((x) => x.url);
  check("no picture is asked for twice", pictures.length > 5 && new Set(pictures).size === pictures.length, `${pictures.length} asked, ${new Set(pictures).size} pictures`);
  for (const name of ["club", "tracker"]) {
    await inTab(name); await sleep(1500); await shot(name);
    check(`${name} opens in it`, await inside(`location.pathname.endsWith("eashl/${name}") && document.querySelector("#view").innerText.length > 20`));
  }
  await tab("HUT");
  check("HUT beside it is HUT", await until(() => run(`document.querySelector('.page.site[data-page="HUT"] iframe').src.endsWith("/hut") && !document.querySelector('.page.site[data-page="HUT"]').hidden && document.querySelector('.page.site[data-page="EASHL"]').hidden`)));
  await sleep(1500);
  const left = Date.now(); await sleep(10000);
  const still = asked.filter((x) => x.at > left && x.url.startsWith("/api/eashl"));
  check("nothing is asked for it while another tab is open", still.length === 0, still.map((x) => x.url).join(" "));
  await tab("EASHL");
  check("back on it: where it was", await inside(`location.pathname.endsWith("eashl/tracker")`));
  await run(`window.__TAURI__.core.invoke("call", { action: "sign_out", args: {} })`); await sleep(1500);
  await until(() => inside(`!!document.querySelector('[data-tab="pro"]')`)); await inTab("pro"); await sleep(1000);
  check("signed out: a page without the player's own", await inside(`!document.querySelector(".boost-slot") && /sign in/i.test(document.querySelector("#view").innerText)`));
  check("no script errors", errors.length === 0, errors.join(" | "));
  main.ws.close(); frame?.ws.close();
} catch (e) { check("the test ran to its end", false, e.stack); }
app.kill(); proxy.close(); proxy.closeAllConnections();
const failed = checks.filter((c) => !c.ok).length;
fs.writeFileSync(path.join(dir, "result.json"), JSON.stringify({ passed: checks.length - failed, failed, checks }, null, 1));
console.log(`${checks.length - failed} passed, ${failed} failed`);
process.exit(failed ? 1 : 0);
