// node local_tabs_browser.mjs /path/to/test_tabs /path/to/build/platform/linux/ui
// Actual Linux strip markup/assets, synthetic CEF replies. No external requests.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {createRequire} from "node:module";
import {join, resolve} from "node:path";
const {chromium} = createRequire(new URL("../../tests/package.json", import.meta.url))("playwright");
const [tool, ui] = process.argv.slice(2);
if (!tool || !ui) throw Error("Supply test_tabs and its ui directory");
const root = "https://strip.invalid/";
const files = ["app.css", "local-tabs.css", "local-tabs.js", "app.js"];
const paint = () => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(() => requestAnimationFrame(() => resolve()))));

async function check(browser, locale, width) {
  const en = locale === "en-US";
  const title = en ? "New tab" : "Новая вкладка";
  const html = execFileSync(resolve(tool), [join(ui,"index.html"),locale], {timeout:10000});
  const context = await browser.newContext({offline:true, serviceWorkers:"block",
    locale:en?"ru-RU":"en-US", viewport:{width,height:56}, deviceScaleFactor:width === 800 ? 1.25 : 1,
    reducedMotion:width === 1080 ? "no-preference" : "reduce"});
  try {
    const page = await context.newPage();
    page.setDefaultTimeout(5000);
    const errors = [], requests = [];
    page.on("pageerror", error => errors.push(error.message));
    await context.route("**/*", route => {
      const url = route.request().url();
      if (url === root+"index.html") return route.fulfill({contentType:"text/html; charset=utf-8",body:html});
      const file = files.find(f => url === root+f);
      if (!file) { errors.push(url); return route.abort(); }
      requests.push(file);
      return route.fulfill({path:join(ui,file)});
    });
    await page.addInitScript(() => {
      window.calls = [];
      window.cefQuery = ({request,onSuccess,onFailure}) => {
        const item = JSON.parse(request);
        if (item.cmd === "designGet") return onSuccess('{"api":"rooted.design/v1","revision":0}');
        if (item.cmd === "settingsData") return onSuccess("{}");
        calls.push(item);
        if (window.hold === item.cmd) {
          window.hold = null;
          window.rejectRequest = () => onFailure(403,"Test refusal");
        } else onSuccess("{}");
      };
    });
    const inspect = async (...commands) => {
      await page.evaluate(paint);
      assert.deepEqual(await page.evaluate(() => calls.splice(0)), commands);
      assert.deepEqual(errors, []);
    };
    const chip = id => page.locator('#tabs .tab[data-id="'+id+'"]');
    const plus = page.locator("#newtab");
    const tabs = page.locator("#tabs");
    const snapshot = async (n, active, reverse = false) => {
      const packet = {type:"tabs", active, showBar:false, audioViz:false, bookmarks:[],
        tabs:Array.from({length:n},(_,i) => ({id:i+1, title, url:"rooted://app/newtab.html"}))};
      await page.evaluate(({packet, reverse}) => {
        window.pushTabs = detail => {
          if (reverse) window.__rootedEvent(detail);
          dispatchEvent(new CustomEvent("rooted-native",{detail}));
          if (!reverse) window.__rootedEvent(detail);
        };
        window.pushTabs(packet);
      }, {packet,reverse});
      await page.evaluate(paint);
      assert.equal(await tabs.locator(".tab").count(), n);
      assert.equal(await plus.isDisabled(), n === 12);
      assert.equal(await plus.isVisible(), n !== 12);
      if (active) assert.equal(await chip(active).getAttribute("aria-selected"),"true");
    };
    const activate = id => ({cmd:"activateTab",id});
    const close = id => ({cmd:"closeTab",id});
    const add = {cmd:"newTab",url:""};
    const focused = locator => locator.evaluate(el => el === document.activeElement);
    await page.goto(root+"index.html");
    await inspect({cmd:"ready"});
    assert.deepEqual(requests.sort(), files.slice().sort());
    assert.ok(await plus.isDisabled());
    await page.keyboard.press("Control+t");
    await inspect();
    await snapshot(2,1);
    assert.equal(await page.locator("#tabstrip").evaluate(el => getComputedStyle(el,"::before").content),
      JSON.stringify(en?"Offline":"Без сети"));
    assert.equal(await tabs.getAttribute("aria-label"), en?"Open tabs":"Открытые вкладки");
    assert.equal(await plus.getAttribute("aria-label"), title+" (Ctrl+T)");
    assert.equal(await chip(1).locator(".x").getAttribute("aria-label"), (en?"Close tab: ":"Закрыть вкладку: ")+title);
    assert.equal(await page.locator("#toolbar:visible,#wincontrols:visible,#bookmarksbar:visible,input:visible").count(),0);
    assert.equal(await page.locator("#tabstrip").evaluate(t => t.offsetHeight),56);
    await page.keyboard.press("Tab");
    assert.ok(await focused(chip(1)));
    await page.keyboard.press("Tab");
    assert.ok(await focused(chip(1).locator(".x")));
    await page.keyboard.press("Shift+Tab");
    assert.ok(await focused(chip(1)));
    await page.mouse.dblclick(25,26);
    await chip(1).click({button:"right"});
    await page.keyboard.press("F12");
    await page.keyboard.press("Control+l");
    await inspect();
    const rect = await chip(1).boundingBox();
    await page.mouse.move(rect.x+40,rect.y+12);
    await page.mouse.down();
    await page.mouse.move(rect.x+65,rect.y+12,{steps:3});
    assert.equal(await page.locator(".drag-ghost,.drag-source,body.tab-dragging").count(),0);
    await page.mouse.up();
    await inspect(activate(1));
    await chip(2).click();
    await inspect(activate(2));
    await snapshot(2,2);
    await page.keyboard.press("Control+t");
    await inspect(add);
    await snapshot(11,11);
    await plus.focus();
    await page.keyboard.press("Enter");
    await inspect(add);
    await snapshot(12,12);
    assert.ok(await focused(chip(12)), "native event first");
    await snapshot(11,11);
    await plus.focus();
    await snapshot(12,12,true);
    assert.ok(await focused(chip(12)), "shared renderer first");
    await snapshot(11,11);
    await plus.focus();
    await page.evaluate(title => {
      for (const n of [12,11]) {
        pushTabs({type:"tabs",active:n,showBar:false,audioViz:false,
          tabs:Array.from({length:n},(_,i) => ({id:i+1,title,url:"rooted://app/newtab.html"}))});
      }
    },title);
    await inspect();
    assert.ok(await focused(plus) && await plus.isEnabled(), "11→12→11");
    // Another view took focus between the command and its acknowledgement.
    const field = await page.evaluateHandle(() => {
      const input = document.createElement("input");
      document.body.append(input);
      input.focus();
      return input;
    });
    await snapshot(12,12);
    assert.ok(await field.evaluate(el => el === document.activeElement));
    await field.evaluate(el => el.remove());
    await chip(12).focus();
    assert.equal(await page.locator(".tabs-scroll:visible").count(),2);
    await page.keyboard.press("Control+t");
    await inspect();
    for (const [key,id] of [["Home",1],["ArrowLeft",12],["ArrowRight",1],["End",12],["Space",12]]) {
      await page.keyboard.press(key);
      await inspect(activate(id));
      await snapshot(12,id);
      assert.ok(await focused(chip(id)), key);
      assert.ok(await chip(id).evaluate(el => {
        const tab = el.getBoundingClientRect(), bar = el.parentElement.getBoundingClientRect();
        return tab.left >= bar.left-1 && tab.right <= bar.right+1 && tab.top >= 0 && tab.bottom <= innerHeight;
      }), "selected tab outside the strip: "+key);
    }
    // The general renderer removes a closing tab optimistically. No new
    // slot exists until the host confirms it, even if another key follows.
    await page.evaluate(() => { window.hold = "closeTab"; });
    await page.keyboard.press("Control+w");
    await page.keyboard.press("Control+w");
    await inspect(close(12));
    assert.equal(await tabs.locator(".tab").count(),11);
    assert.ok(await plus.isDisabled());
    await page.keyboard.press("Control+t");
    await inspect();
    await page.evaluate(() => rejectRequest());
    await inspect();
    assert.equal(await tabs.locator(".tab").count(),12);
    assert.equal(await page.locator("#toast.show").textContent(),"Test refusal");
    assert.ok(await plus.isDisabled() && await focused(chip(12)));
    await page.keyboard.press("Control+w");
    await inspect(close(12));
    await snapshot(11,11);
    assert.ok(await focused(chip(11)));
    await page.evaluate(() => { window.hold = "newTab"; });
    await plus.click();
    await inspect(add);
    await page.evaluate(() => rejectRequest());
    await inspect();
    assert.ok(await page.locator("#uiToast").isVisible());
    assert.equal(await tabs.locator(".tab").count(),11);
    await snapshot(0,0);
    await inspect();
    await plus.click();
    await inspect(add);
    await snapshot(1,1);
    await chip(1).locator(".x").click();
    await inspect(close(1));
    assert.equal(await tabs.locator(".tab").count(),1);
    console.log("PASS", locale, width+"x56", "2/12, keyboard, drag, cap, delayed refusals, empty/reopen");
  } finally { await context.close(); }
}
const browser = await chromium.launch({headless:true});
try {
  for (const locale of ["en-US","ru-RU"]) for (const width of [640,800,1080]) await check(browser,locale,width);
} finally { await browser.close(); }
