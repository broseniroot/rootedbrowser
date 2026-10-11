// 8.9.10.17: smoke test of every built rooted://app page (app/ui/*.html) in
// headless Chromium with a stub cefQuery (= the in-browser branch of common.js).
// Fails on any uncaught page error, or when common.js did not publish
// window.RootedPreferences. 8.9.10.16 regression: a bare `native` in the second
// common.js block threw on every page and killed preferences, panel motion and
// popupReady (empty ☰ menu, shields/downloads never opened, no name on newtab).
// Run: node app/tests/ui_pages_browser.mjs   (PLAYWRIGHT_MODULE / CHROMIUM to override)
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
const pw = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const chromium = pw.chromium || pw.default?.chromium;
const ui = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', 'ui');
const browser = await chromium.launch({headless: true, executablePath: process.env.CHROMIUM || undefined, args: ['--no-sandbox']});
const pages = fs.readdirSync(ui).filter((f) => f.endsWith('.html'));
let bad = 0;
for (const f of pages) {
  const page = await browser.newPage(), errors = [];
  page.on('pageerror', (e) => errors.push(e.message));
  await page.addInitScript(() => {
    window.cefQuery = (o) => { setTimeout(() => o.onSuccess && o.onSuccess('{}'), 5); return 1; };
    window.cefQueryCancel = () => {};
  });
  try {
    await page.goto(pathToFileURL(path.join(ui, f)).href + (f === 'confirm.html' ? '?osr=1' : ''), {timeout: 8000});
    await page.waitForTimeout(400);
    await page.mouse.click(20, 20);
    await page.waitForTimeout(600);
  } catch (e) { errors.push('load: ' + e.message); }
  const prefs = await page.evaluate(() => !!window.RootedPreferences).catch(() => false);
  if (errors.length || !prefs) { bad++; console.log('FAIL', f, prefs ? '' : '(no RootedPreferences)', errors.slice(0, 3).join(' | ')); }
  else console.log('PASS', f);
  await page.close();
}
console.log(`ui pages: ${pages.length}, failed: ${bad}`);
await browser.close();
process.exit(bad ? 1 : 0);
