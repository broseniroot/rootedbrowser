// Isolated strip integration. This is not CEF IPC, a native window or a tab host.
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {createRequire} from "node:module";
import {resolve} from "node:path";
import {createInterface} from "node:readline";
import {fileURLToPath} from "node:url";
const {chromium} = createRequire(new URL("../../../tests/package.json", import.meta.url))("playwright");
if (!process.argv[2]) throw Error("Pass the test_strip binary");
const ui = new URL("../../../ui/", import.meta.url);
const origin = "https://strip.invalid/";
const allowed = ["index.html", "app.css", "app.js", "omnibox-core.js", "omnibox.js", "omnibox-worker.js"];
const browser = await chromium.launch();
const child = spawn(resolve(process.argv[2]), [], {stdio:["pipe", "pipe", "inherit"]});
const exit = once(child, "exit");
const lines = createInterface({input:child.stdout})[Symbol.asyncIterator]();
const trace = [], errors = [], loaded = new Map(), boot = [], hidden = [];
async function step(op, id = 0) {
  child.stdin.write(op + " " + id + "\n");
  const {done, value} = await lines.next();
  assert.equal(done, false, "model closed its pipe");
  const answer = JSON.parse(value);
  console.log(op, id, value);
  trace.push({op, id, ...answer});
  return answer;
}

try {
  const page = await browser.newPage({offline:true, serviceWorkers:"block",
    viewport:{width:1100, height:600}, reducedMotion:"reduce"});
  page.setDefaultTimeout(5000);
  page.on("pageerror", e => errors.push(e.message));
  await page.route("**/*", route => {
    const url = route.request().url();
    const file = allowed.find(name => url === origin + name);
    if (!file) {
      errors.push("unexpected request: " + url);
      return route.abort();
    }
    loaded.set(file, (loaded.get(file) || 0) + 1);
    return route.fulfill({path:fileURLToPath(new URL(file, ui))});
  });

  let refuseOnce = false;
  await page.exposeBinding("stripFixture", async ({frame}, raw) => {
    try {
      assert.equal(frame, page.mainFrame());
      assert.equal(frame.url(), origin + "index.html");
      const d = JSON.parse(raw);
      switch (d.cmd) {
        case "settingsData":
        case "designGet":
          boot.push(d.cmd);
          return {data:d.cmd === "settingsData" ? {motion:"none"} : {api:"rooted.design/v1", revision:1}};
        case "omniboxHide":
          // Clicks outside the address bar and changes of active tab both emit
          // this command. No popup in this fixture: deny rather than grant it.
          assert.equal(typeof d.immediate, "boolean");
          assert.deepEqual(d, {cmd:"omniboxHide", immediate:d.immediate});
          hidden.push(d.immediate);
          return {error:"popup out of scope"};
        case "ready": assert.deepEqual(d, {cmd:"ready"}); break;
        case "newTab": assert.deepEqual(d, {cmd:"newTab", url:""}); break;
        case "activateTab":
        case "closeTab":
          assert.ok(Number.isInteger(d.id) && d.id > 0 && d.id <= 2147483647);
          assert.deepEqual(d, {cmd:d.cmd, id:d.id});
          if (d.cmd === "closeTab" && refuseOnce) {
            refuseOnce = false;
            console.log("injected refusal", d.id);
            return {error:"fixture refusal"};
          }
          break;
        default: throw Error("unexpected command: " + d.cmd);
      }
      const {result, event} = await step(d.cmd, d.id);
      return {event, error:result === "stale" ? "stale" : null};
    } catch (e) {
      errors.push(e.message);
      return {error:"invalid fixture request"};
    }
  });
  await page.addInitScript(() => {
    window.pendingFixture = [];
    window.cefQuery = q => {
      window.pendingFixture.push(window.stripFixture(q.request).then(({data, event, error}) => {
        if (event) window.__rootedEvent(JSON.stringify(event));
        if (error) q.onFailure(409, error);
        else q.onSuccess(JSON.stringify(data || {}));
      }));
      return window.pendingFixture.length;
    };
  });
  const chip = id => page.locator('#tabs .tab[data-id="' + id + '"]');
  async function check(ids, active, loading = []) {
    const actual = await page.evaluate(async () => {
      while (window.pendingFixture.length) await Promise.all(window.pendingFixture.splice(0));
      await new Promise(done => requestAnimationFrame(() => requestAnimationFrame(done)));
      const list = [...document.querySelectorAll("#tabs [role=tab]")];
      const matching = selector => list.filter(n => n.matches(selector)).map(n => +n.dataset.id);
      return [matching(".tab"), matching(".active"), matching('[aria-selected="true"]'), matching(".loading")];
    });
    assert.deepEqual(errors, []);
    assert.deepEqual(actual, [ids, [active], [active], loading]);
    const {event} = trace.at(-1);
    assert.equal(event.active, active);
    assert.deepEqual(event.tabs.map(t => t.id), ids);
    assert.deepEqual(event.tabs.filter(t => t.loading).map(t => t.id), loading);
  }
  async function callback(op, id, close = []) {
    const reply = await step(op, id);
    assert.deepEqual(reply.close, close);
    await page.evaluate(event => window.__rootedEvent(JSON.stringify(event)), reply.event);
  }

  await page.goto(origin + "index.html");
  await check([1], 1);
  await page.locator("#newtab").click();
  await check([1,2], 2, [2]);
  assert.equal(trace.at(-1).create, 2);
  await page.keyboard.press("Control+t");
  await check([1,2,3], 3, [2,3]);
  assert.equal(trace.at(-1).create, 3);
  await callback("created", 3);
  await check([1,2,3], 3, [2]);
  await chip(3).press("ArrowLeft");
  await check([1,2,3], 2, [2]);
  await page.keyboard.press("Enter");
  await check([1,2,3], 2, [2]);
  assert.equal(trace.at(-1).result, "unchanged");
  assert.equal(await chip(2).evaluate(n => n === document.activeElement), true);

  // The non-last chip should suppress a second close before its first reply.
  await chip(2).locator(".x").evaluate(x => { x.click(); x.click(); });
  await check([1,3], 3);
  assert.equal(trace.filter(r => r.op === "closeTab").length, 1);
  assert.deepEqual(trace.at(-1).close, []);
  await callback("created", 2, [2]);
  await callback("created", 2);
  await callback("closed", 2);
  await check([1,3], 3);
  const stale = await page.evaluate(() => window.RootedUI.query({cmd:"closeTab", id:2})
    .then(() => "unexpected success", e => e.message));
  assert.equal(stale, "stale");
  await check([1,3], 3);
  await chip(1).click();
  await check([1,3], 1);
  await page.reload();
  await check([1,3], 1);
  assert.equal(trace.filter(r => r.op === "ready").length, 2);

  // A refused close must clear the optimistic UI tombstone without a snapshot.
  refuseOnce = true;
  await chip(3).locator(".x").click();
  await check([1,3], 1);
  assert.equal(await page.locator("#toast").textContent(), "fixture refusal");
  await chip(3).click({button:"middle"});
  await check([1], 1);
  assert.deepEqual(trace.at(-1).close, [3]);
  await callback("closed", 3);
  await page.locator("#newtab").click();
  await check([1,4], 4, [4]);
  await callback("failed", 4);
  await check([1], 1);

  // Last tab is NOT hidden optimistically. Only the host can coalesce prompts.
  await page.keyboard.press("Control+w");
  await check([1], 1);
  const ticket = trace.at(-1).confirm;
  assert.ok(ticket > 0);
  await chip(1).locator(".x").click();
  await check([1], 1);
  assert.equal(trace.at(-1).result, "pending");
  assert.equal(trace.at(-1).confirm, 0);
  await callback("cancel", ticket);
  await check([1], 1);
  assert.equal(trace.filter(r => r.confirm).length, 1);
  assert.deepEqual(new Set(loaded.keys()), new Set(allowed));
  console.log("PASS strip + model, mock pipe only", {chromium:browser.version(),
    resources:Object.fromEntries(loaded), boot, deniedOmniboxHide:hidden, snapshots:trace.length, errors});
} finally {
  child.stdin.end();
  await browser.close();
  assert.deepEqual(await exit, [0, null]);
}
