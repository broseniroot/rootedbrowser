// Test the exact HTML returned by the Linux binary. No cefQuery mock, HTTP server,
// remote requests, persistent profile or browser executable other than Playwright.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {readFileSync} from "node:fs";
import {createRequire} from "node:module";
import {dirname, join, resolve} from "node:path";
const {chromium} = createRequire(new URL("../../tests/package.json", import.meta.url))("playwright");
if (!process.argv[2]) throw Error("Supply the real pilot executable next to ui/");
const executable = resolve(process.argv[2]);
const greeting = readFileSync(join(dirname(executable), "ui", "greeting.js"));
const env = {...process.env};
if (env.ROOTED_CEF_LIB_DIR) env.LD_LIBRARY_PATH = env.ROOTED_CEF_LIB_DIR;
const browser = await chromium.launch({headless:true});
try {
  for (const locale of ["en-US", "ru-RU"]) {
    const en = locale === "en-US";
    const pageHtml = execFileSync(executable, ["--locale="+locale, "--print-newtab"],
      {env,timeout:10000,maxBuffer:4*1024*1024});
    for (const dpr of [1, 1.5, 2]) {
      const context = await browser.newContext({
        offline:true, serviceWorkers:"block", deviceScaleFactor:dpr,
        viewport:{width:1080,height:740}, locale:en?"ru-RU":"en-US"
      });
      try {
        const errors = [];
        const page = await context.newPage();
        page.on("pageerror", error=>errors.push(error.message));
        await context.route("**/*", route=>{
          switch (route.request().url()) {
            case "https://pilot.invalid/newtab.html":
              return route.fulfill({contentType:"text/html; charset=utf-8",body:pageHtml});
            case "https://pilot.invalid/greeting.js":
              return route.fulfill({contentType:"text/javascript",body:greeting});
            default: return route.abort();
          }
        });
        await page.goto("https://pilot.invalid/newtab.html");
        assert.deepEqual(await page.evaluate(()=>({
          locale:window.RootedI18n.locale, lang:document.documentElement.lang,
          native:window.RootedUI.native, dpr:window.devicePixelRatio,
          greeting:window.rootedGreeting(new Date(2026,0,1,9),""),
          hint:document.getElementById("q").placeholder,
          overflow:document.documentElement.scrollWidth > innerWidth+1,
        })),{
          locale,lang:locale,native:false,dpr,
          greeting:en?"Good morning":"Доброе утро",
          hint:en?"Search or enter a web address":"Поиск или адрес сайта",
          overflow:false,
        });
        const button = page.locator("#focusToggle");
        const initial = en?"Show only search":"Оставить только поиск";
        assert.equal(await button.getAttribute("title"), initial);
        await button.click();
        assert.equal(await button.getAttribute("aria-pressed"), "true");
        assert.equal(await button.getAttribute("title"),
          en?"Show sites and statistics":"Показать сайты и статистику");
        await button.click();
        assert.equal(await button.getAttribute("aria-pressed"), "false");
        assert.equal(await button.getAttribute("title"), initial);
        assert.deepEqual(errors, []);
        console.log("PASS offline HTML",locale,"DPR",dpr);
      } finally { await context.close(); }
    }
  }
} finally { await browser.close(); }
