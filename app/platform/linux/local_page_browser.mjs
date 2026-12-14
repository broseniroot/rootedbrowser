// node local_page_browser.mjs /path/to/test_tab_content /path/to/build/platform/linux/ui
// Two renderer documents with the real --tabs HTML, not a CEF Views window.
// The parent simulates visibility changes only. No network or persistent profile.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {createRequire} from "node:module";
import {join, resolve} from "node:path";
const {chromium} = createRequire(new URL("../../tests/package.json", import.meta.url))("playwright");
const [tool, ui] = process.argv.slice(2);
if (!tool || !ui) throw Error("Supply test_tab_content and the ui directory");
const root = "https://local.invalid/";
const state = el => [el.value, el.selectionStart, el.selectionEnd, el.selectionDirection];
const label = {
  "en-US": ["This tab is not available yet.", "Type here",
    "Sites are unavailable. Reloading or closing the tab clears this text."],
  "ru-RU": ["Вкладка пока недоступна.", "Введите текст",
    "Сайты не открываются. При обновлении или закрытии вкладки текст исчезнет."],
};
async function run(browser, locale, width, fail = false) {
  const html = execFileSync(resolve(tool), [join(ui,"newtab.html"),locale], {timeout:10000});
  const [status, placeholder, hint] = label[locale];
  const other = locale === "en-US" ? "ru-RU" : "en-US";
  const context = await browser.newContext({offline:true, serviceWorkers:"block", locale:other,
    viewport:{width,height:544}, deviceScaleFactor:width === 800 ? 1.25 : 1,
    reducedMotion:width === 640 ? "reduce" : "no-preference"});
  const page = await context.newPage();
  page.setDefaultTimeout(6000);
  let release;
  const gate = new Promise(resolve => { release = resolve; });
  const errors = [];
  page.on("pageerror", err => errors.push(err.message));
  page.on("popup", () => errors.push("unexpected window"));
  try {
    await context.route("**/*", async route => {
      switch (route.request().url()) {
        case root: return route.fulfill({contentType:"text/html",body:
          '<style>body{margin:0}iframe{width:100%;height:100vh;border:0}</style>' +
          '<iframe name="a" src="newtab.html"></iframe><iframe hidden name="b" src="newtab.html"></iframe>'});
        case root+"newtab.html": return route.fulfill({contentType:"text/html; charset=utf-8",body:html});
        case root+"greeting.js": return route.fulfill({path:join(ui,"greeting.js")});
        case root+"local-page.js":
          await gate;
          return fail ? route.abort() : route.fulfill({path:join(ui,"local-page.js")});
        default: errors.push(route.request().url()); return route.abort();
      }
    });
    await context.addInitScript(() => {
      window.commands = [];
      window.cefQuery = ({request,onSuccess,onFailure}) => {
        const {cmd} = JSON.parse(request);
        commands.push(cmd);
        if (cmd === "newtabData") return onSuccess('{"top":[],"stats":{}}');
        onFailure(403,"Unavailable");
      };
      window.events = [];
      for (const name of ["compositionstart","compositionend","submit"]) {
        document.addEventListener(name, () => events.push(name), true);
      }
      window.samples = 0;
      window.flash = [];
      function inspect() {
        if (document.getElementById("q")) {
          ++window.samples;
          const visible = Array.from(document.querySelectorAll("button,a,input,form"))
            .filter(node => node.checkVisibility({visibilityProperty:true}));
          const waiting = document.getElementById("local-status");
          if (visible.some(node => node.id !== "q" || node.form || waiting)) flash.push(samples);
        }
        requestAnimationFrame(inspect);
      }
      requestAnimationFrame(inspect);
    });
    await page.goto(root, {waitUntil:"commit"});
    await page.waitForFunction(() => window.frames.a?.samples >= 5);
    const a = page.frame({name:"a"}), b = page.frame({name:"b"});
    const first = a.locator("#q"), second = b.locator("#q");
    const fallback = async () => {
      assert.equal(await a.locator("#local-status:visible").textContent(), status);
      assert.equal(await a.locator("#local-content[hidden][inert]").count(), 1);
      assert.equal(await a.locator("#searchForm:is([action],[method],[target])").count(), 0);
      assert.ok(!await first.isVisible());
      assert.ok(await first.evaluate(el => { el.focus(); return el !== document.activeElement; }));
      await page.keyboard.press("Enter");
      assert.deepEqual(await a.evaluate(() => flash), []);
      assert.ok(!await a.evaluate(() => commands.includes("navigate") || events.includes("submit")));
    };
    await fallback();
    release();
    await page.waitForLoadState();
    if (fail) {
      await fallback();
      assert.deepEqual(errors, []);
      console.log("PASS",locale,"unavailable script, status only");
      return;
    }
    await first.waitFor();
    // CEF reserves 56 DIP for the strip: check the content at the full
    // 640x420 window minimum, not just at the everyday 640x600 size.
    for (const viewport of [{width:640,height:364}, {width,height:width === 1080 ? 684 : 544}]) {
      await page.setViewportSize(viewport);
      await a.evaluate(() => new Promise(done => requestAnimationFrame(() => requestAnimationFrame(() => done()))));
      assert.ok(await a.evaluate(() => {
        const main = document.querySelector("main");
        return [document.getElementById("q"), document.getElementById("local-input-hint")].every(el => {
          const rect = el.getBoundingClientRect();
          return el.checkVisibility({visibilityProperty:true}) && rect.width > 0 && rect.height > 0
            && rect.top >= 0 && rect.left >= 0 && rect.right <= innerWidth && rect.bottom <= innerHeight
            && el.scrollWidth <= el.clientWidth + 1 && el.scrollHeight <= el.clientHeight + 1;
        }) && main.scrollHeight <= main.clientHeight + 1 && document.documentElement.scrollWidth <= innerWidth;
      }), "Both the field and offline warning must fit: "+JSON.stringify(viewport));
    }
    assert.deepEqual(await a.evaluate(() => {
      const q = document.getElementById("q");
      const groups = document.querySelectorAll(".top-actions,.favorites,.mini,#dataNote,.foot,dialog");
      document.getElementById("focusToggle").focus();
      return [q.form === null, q.type, q.placeholder, q.labels[0].textContent,
        document.getElementById(q.getAttribute("aria-describedby")).textContent,
        Array.from(groups).every(el => el.inert && !el.checkVisibility()),
        !document.getElementById("local-status"), document.activeElement.id];
    }), [true,"text",placeholder,placeholder,hint,true,true,""]);
    const before = await a.evaluate(() => commands.slice());
    assert.ok(before.every(cmd => ["settingsData","designGet","newtabData"].includes(cmd)));
    await first.focus();
    // Chromium composition events, not a claim about a particular OS input method.
    const dev = await context.newCDPSession(page);
    await dev.send("Input.imeSetComposition",{text:"тест",selectionStart:4,selectionEnd:4});
    await dev.send("Input.insertText",{text:"тест"});
    await first.press("Enter");
    await first.press("Escape");
    assert.equal(await first.inputValue(),"тест");
    assert.deepEqual(await a.evaluate(() => events), ["compositionstart","compositionend"]);
    const show = frame => page.evaluate(name => {
      for (const el of document.querySelectorAll("iframe")) el.hidden = el.name !== name;
    }, frame);
    await first.fill("Alpha АБВ");
    await first.evaluate(q => q.setSelectionRange(1,6,"backward"));
    const original = await first.evaluate(state);
    await show("b");
    await second.fill("Beta β");
    await second.evaluate(q => q.setSelectionRange(1,3,"forward"));
    const background = await second.evaluate(state);
    await show("a");
    assert.deepEqual(await first.evaluate(state), original);
    assert.deepEqual(await a.evaluate(() => commands), before);
    assert.deepEqual(await a.evaluate(() => flash), []);
    assert.ok(!await a.evaluate(() => Object.values(localStorage).some(s => s.includes("Alpha"))));
    const next = a.waitForNavigation();
    await a.evaluate(() => location.reload());
    await next;
    await first.waitFor();
    assert.equal(await first.inputValue(), "");
    await show("b");
    assert.deepEqual(await second.evaluate(state), background);
    await b.evaluate(locale => RootedI18n.setLocale(locale), other);
    assert.equal(await second.getAttribute("placeholder"), label[other][1]);
    assert.deepEqual(await second.evaluate(state), background);
    assert.deepEqual(await b.evaluate(() => flash), []);
    assert.deepEqual(errors, []);
    console.log("PASS",locale,width,"first frames, inert, IME, Enter/Escape, selection, reload, locale");
  } finally {
    release();
    await context.close();
  }
}
const browser = await chromium.launch({headless:true});
try {
  for (const locale of ["en-US","ru-RU"]) {
    await run(browser,locale,800,true);
    for (const width of [640,800,1080]) await run(browser,locale,width);
  }
} finally { await browser.close(); }
