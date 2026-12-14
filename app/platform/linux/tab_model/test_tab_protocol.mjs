// node test_tab_protocol.mjs TEST_PROTOCOL TEST_TABS GENERATED_UI [LOCAL_ASSETS]
// Chromium runs the real generated strip. Only the transport and view lifecycle
// are simulated: every strip command and tabs event passes through C++.
import assert from "node:assert/strict";
import {execFileSync, spawn} from "node:child_process";
import {once} from "node:events";
import {createRequire} from "node:module";
import {resolve} from "node:path";
import {createInterface} from "node:readline";
import {fileURLToPath} from "node:url";

const {chromium} = createRequire(new URL("../../../tests/package.json", import.meta.url))("playwright");
const [, , protocol, emitStrip, ui, assets = fileURLToPath(new URL("../", import.meta.url))] = process.argv;
if (!ui) throw Error("Pass TEST_PROTOCOL TEST_TABS GENERATED_UI [LOCAL_ASSETS]");
const origin = "https://strip.invalid/";
const browser = await chromium.launch();

async function run(locale, width) {
  const html = execFileSync(resolve(emitStrip), [resolve(ui, "index.html"), locale]);
  const page = await browser.newPage({offline:true, serviceWorkers:"block",
    viewport:{width, height:56}, reducedMotion:"reduce"});
  page.setDefaultTimeout(5000);
  const child = spawn(resolve(protocol), ["--pipe", locale], {stdio:["pipe", "pipe", "inherit"]});
  const exit = once(child, "exit");
  const lines = createInterface({input:child.stdout})[Symbol.asyncIterator]();
  const errors = [], trace = [], loaded = new Set();
  const last = () => trace.at(-1).reply;
  const chip = id => page.locator('#tabs .tab[data-id="' + id + '"]');
  const add = page.locator("#newtab");

  async function step(command) {
    assert.doesNotMatch(command, /[\r\n]/);
    child.stdin.write(command + "\n");
    const {value, done} = await lines.next();
    assert.equal(done, false, "C++ test pipe stopped");
    const reply = JSON.parse(value);
    trace.push({command, reply});
    return reply;
  }
  async function callback(op, id, close = []) {
    const reply = await step(op + " " + id);
    assert.deepEqual(reply.close, close);
    assert.equal(reply.focus, false);
    await page.evaluate(event => window.testTabs(event), reply.event);
  }

  const title = locale === "ru-RU" ? "Новая вкладка" : "New tab";
  const closeLabel = (locale === "ru-RU" ? "Закрыть вкладку: " : "Close tab: ") + title;
  let snapshots = 0;
  async function check(ids, active, loading = [], focused = 0) {
    const state = await page.evaluate(async () => {
      while (window.pending.length) await Promise.all(window.pending.splice(0));
      await new Promise(done => requestAnimationFrame(() => requestAnimationFrame(done)));
      return [...document.querySelectorAll("#tabs [role=tab]")].map(el => ({
        id:+el.dataset.id, active:el.classList.contains("active"),
        selected:el.getAttribute("aria-selected"), loading:el.classList.contains("loading"),
        label:el.querySelector(".title").textContent, close:el.querySelector(".x").ariaLabel,
        focused:document.activeElement === el
      }));
    });
    assert.deepEqual(errors, []);
    assert.deepEqual(state.map(({focused, ...tab}) => tab), ids.map(id => ({
      id, active:id === active, selected:String(id === active), loading:loading.includes(id),
      label:title, close:closeLabel
    })));
    if (focused) assert.deepEqual(state.filter(t => t.focused).map(t => t.id), [focused]);
    assert.equal(await add.isDisabled(), ids.length === 12);
    if (last()) {
      const {event} = last();
      assert.equal(event.type, "tabs");
      assert.equal(event.active, active);
      assert.deepEqual(event.tabs.map(t => t.id), ids);
      assert.ok(event.tabs.every(t => t.url === "rooted://app/newtab.html" && t.title === title));
    }
    ++snapshots;
  }

  try {
    page.on("pageerror", e => errors.push(e.message));
    await page.route("**/*", route => {
      const url = route.request().url();
      const file = ["index.html", "app.css", "app.js", "local-tabs.js", "local-tabs.css"]
        .find(name => url === origin + name);
      if (!file) {
        errors.push("Unexpected resource: " + url);
        return route.abort();
      }
      loaded.add(file);
      if (file === "index.html") return route.fulfill({body:html, contentType:"text/html; charset=utf-8"});
      return route.fulfill({path:resolve(file.startsWith("local-") ? assets : ui, file)});
    });
    await page.exposeBinding("testQuery", async ({frame}, request) => {
      try {
        assert.equal(frame, page.mainFrame());
        assert.equal(frame.url(), origin + "index.html");
        if (request === '{"cmd":"designGet"}') return {data:{api:"rooted.design/v1", revision:1, layout:{tabsPosition:"top"}}};
        if (request === '{"cmd":"settingsData"}') return {data:{locale}};
        if (request === '{"cmd":"ready"}') assert.equal(await add.isDisabled(), true);
        const reply = await step("query " + request);
        return reply && {event:reply.event};
      } catch (e) {
        errors.push(e.message);
        return null;
      }
    });
    await page.addInitScript(() => {
      window.pending = [];
      window.testTabs = event => {
        // Preserve the host order (RootedShell::PushEventTo).
        window.dispatchEvent(new CustomEvent("rooted-native", {detail:event}));
        window.__rootedEvent(event);
      };
      window.cefQuery = q => window.pending.push(window.testQuery(q.request).then(reply => {
        if (!reply) return q.onFailure(403, "Rejected by the tab protocol");
        if (reply.event) window.testTabs(reply.event);
        q.onSuccess(JSON.stringify(reply.data || {}));
      }));
    });
    await page.goto(origin + "index.html");
    await check([1,2], 1);
    assert.equal(last().ready, true);
    assert.equal(last().create, 0);

    await chip(2).click();
    await check([1,2], 2, [], 2);
    for (const [key, id] of [["Home",1], ["ArrowRight",2], ["ArrowRight",1],
                              ["End",2], ["Enter",2], ["Space",2], ["ArrowLeft",1]]) {
      const before = trace.length;
      await page.keyboard.press(key);
      await check([1,2], id, [], id);
      assert.equal(trace.length, before + 1);
      assert.equal(last().focus, false, key);
    }

    await add.click();
    await check([1,2,3], 3, [3]);
    assert.equal(last().create, 3);
    assert.equal(last().focus, true);
    await page.keyboard.press("Control+t");
    await check([1,2,3,4], 4, [3,4]);
    await callback("created", 4);
    await chip(3).click({button:"middle"});
    await check([1,2,4], 4);
    assert.equal(last().focus, false);
    await callback("created", 3, [3]);
    await callback("created", 3);
    await callback("closed", 3);
    await check([1,2,4], 4);
    await page.reload();
    await check([1,2,4], 4);
    assert.ok(last().ready && !last().create && !last().focus);

    for (const request of [{cmd:"activateTab", id:3}, {cmd:"closeTab", id:3},
                            {cmd:"newTab", url:"https://example.invalid/"}, {cmd:"created", id:1}]) {
      assert.equal(await page.evaluate(d => RootedUI.query(d).then(() => false, () => true), request), true);
      await check([1,2,4], 4);
      assert.equal(last(), null);
    }
    await chip(2).locator(".x").click();
    await check([1,4], 4);
    assert.deepEqual(last().close, [2]);
    assert.equal(last().focus, false);
    await callback("closed", 2);
    await page.keyboard.press("Control+w");
    await check([1], 1);
    assert.deepEqual(last().close, [4]);
    assert.equal(last().focus, true);
    await callback("closed", 4);

    // Keep the current chip until a replacement really exists. Roll back
    // a failed reservation, then retry without recycling its ID.
    await page.keyboard.press("Control+w");
    await check([1], 1);
    assert.equal(last().create, 5);
    await page.keyboard.press("Control+w");
    await check([1], 1);
    assert.equal(last(), null);
    await callback("failed", 5);
    await check([1], 1);
    await page.keyboard.press("Control+w");
    await check([1], 1);
    assert.equal(last().create, 6);
    await callback("created", 6, [1]);
    await callback("closed", 1);
    await check([6], 6);

    // If the original disappears while its replacement is attaching, then
    // the replacement fails, recover by user action, never an automatic loop.
    await page.keyboard.press("Control+w");
    await check([6], 6);
    assert.equal(last().create, 7);
    await callback("closed", 6);
    await check([7], 7, [7]);
    await callback("failed", 7);
    await check([], 0);
    assert.equal(last().create, 0);
    await add.click();
    await check([8], 8, [8]);
    await callback("created", 8);

    const ids = [8];
    for (let id = 9; id <= 19; ++id) {
      if (id === 19) await add.click();
      else await page.keyboard.press("Control+t");
      ids.push(id);
      await check(ids, id, [id], id === 19 ? id : 0);
      assert.equal(last().create, id);
      await callback("created", id);
    }
    const atLimit = trace.length;
    await page.keyboard.press("Control+t");
    await check(ids, 19);
    assert.equal(trace.length, atLimit);
    await page.keyboard.press("Control+w");
    ids.pop();
    await check(ids, 18);
    await callback("closed", 19);
    await add.click();
    await check([...ids,20], 20, [20]);
    await callback("failed", 20);
    await check(ids, 18);

    assert.deepEqual(loaded, new Set(["index.html", "app.js", "app.css", "local-tabs.js", "local-tabs.css"]));
    assert.equal(trace.filter(t => t.reply === null).length, 5);
    console.log("PASS strip ↔ C++ test pipe", {locale, width, chromium:browser.version(),
      snapshots, messages:trace.length, denied:5, resources:[...loaded], errors});
  } finally {
    child.stdin.end();
    await page.close();
    assert.deepEqual(await exit, [0, null]);
  }
}

try {
  for (const locale of ["en-US", "ru-RU"]) {
    for (const width of [640, 1120]) await run(locale, width);
  }
} finally {
  await browser.close();
}
