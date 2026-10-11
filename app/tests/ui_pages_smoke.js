// 8.9.10.17: smoke test of every built rooted://app page (app/ui/*.html) in a
// headless Chromium with a stub cefQuery (= the native branch of common.js).
// Fails on any uncaught page error or when common.js did not publish
// window.RootedPreferences (8.9.10.16 regression: a bare `native` in the second
// common.js block threw and killed preferences, panel motion and popupReady).
// Run: node app/tests/ui_pages_smoke.js   (PLAYWRIGHT / CHROMIUM env to override paths)
const path = require("path"), fs = require("fs");
const { chromium } = require(process.env.PLAYWRIGHT || "playwright");
(async () => {
  const dir = path.join(__dirname, "..", "ui");
  const browser = await chromium.launch({ executablePath: process.env.CHROMIUM || undefined, args: ["--no-sandbox"] });
  let bad = 0;
  const pages = fs.readdirSync(dir).filter((f) => f.endsWith(".html"));
  for (const f of pages) {
    const page = await browser.newPage(), errors = [];
    page.on("pageerror", (e) => errors.push(e.message));
    await page.addInitScript(() => {
      window.cefQuery = (o) => { setTimeout(() => o.onSuccess && o.onSuccess("{}"), 5); return 1; };
      window.cefQueryCancel = () => {};
    });
    try {
      await page.goto("file://" + path.join(dir, f).replace(/\\/g, "/") + (f === "confirm.html" ? "?osr=1" : ""), { timeout: 8000 });
      await page.waitForTimeout(400);
      await page.mouse.click(20, 20);
      await page.waitForTimeout(600);
    } catch (e) { errors.push("load: " + e.message); }
    const prefs = await page.evaluate(() => !!window.RootedPreferences).catch(() => false);
    if (errors.length || !prefs) { bad++; console.log("FAIL", f, prefs ? "" : "(no RootedPreferences)", errors.slice(0, 3).join(" | ")); }
    await page.close();
  }
  console.log(`ui pages: ${pages.length}, failed: ${bad}`);
  await browser.close();
  process.exit(bad ? 1 : 0);
})().catch((e) => { console.error(e); process.exit(1); });
