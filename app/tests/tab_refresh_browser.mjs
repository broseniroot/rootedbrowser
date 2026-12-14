// Generated chrome page, no native shell or external requests.
import assert from 'node:assert/strict';
import { fileURLToPath } from 'node:url';
const { chromium } = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const ui = new URL('../ui/', import.meta.url);
const browser = await chromium.launch({ headless: true });
try {
  const page = await browser.newPage({ reducedMotion: 'reduce', viewport: { width: 1160, height: 660 } });
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  await page.route('**/*', route => {
    const url = new URL(route.request().url());
    if (url.origin !== 'https://rooted.invalid' || !/^\/(index\.html|app\.(js|css)|omnibox(-core)?\.js)$/.test(url.pathname))
      return route.abort();
    return route.fulfill({ path: fileURLToPath(new URL(url.pathname.slice(1), ui)) });
  });
  await page.addInitScript(() => {
    window.commands = [];
    window.cefQuery = q => {
      const d = JSON.parse(q.request);
      commands.push(d);
      const data = {
        designGet: { api: 'rooted.design/v1', revision: 1, appearance: { theme: 'dark', accent: 'mint' } },
        settingsData: { theme: 'dark', motion: 'none' },
        beginTabDrag: { native: true },
      }[d.cmd] || {};
      queueMicrotask(() => q.onSuccess?.(JSON.stringify(data)));
      return commands.length;
    };
  });
  const frame = () => page.evaluate(() => new Promise(done =>
    requestAnimationFrame(() => requestAnimationFrame(() => requestAnimationFrame(() => done())))));
  await page.goto('https://rooted.invalid/index.html');
  await page.evaluate(() => {
    window.snapshot = { type: 'tabs', active: 1, tabs: Array.from({ length: 12 }, (_, i) => ({
      id: i + 1, title: 'Tab ' + (i + 1), url: 'https://tab' + i + '.invalid/',
    })) };
    __rootedEvent(snapshot);
  });
  await frame();
  const strip = page.locator('#tabs');
  const tab = id => strip.locator('[data-id="' + id + '"]');
  for (const position of ['top', 'bottom', 'left', 'right']) {
    const horizontal = position === 'top' || position === 'bottom';
    await page.evaluate(pos => RootedDesign.patch({ layout: { tabsPosition: pos } }), position);
    for (const width of [1520, 740, 1520]) {
      await page.setViewportSize({ width, height: 660 });
      await frame();
      assert.equal(await strip.locator('.compact').count(), horizontal && width === 740 ? 12 : 0, position + ' at ' + width);
    }
    await tab(1).locator('.x').focus();
    const changed = await page.evaluate(async () => {
      const first = document.querySelector('#tabs .tab');
      const updates = [];
      const observer = new MutationObserver(rows => updates.push(...rows.map(r => r.attributeName || r.type)));
      observer.observe(first, { subtree: true, childList: true, attributes: true });
      snapshot.tabs[1].title += '!';
      __rootedEvent(snapshot);
      await new Promise(done => requestAnimationFrame(() => requestAnimationFrame(() => done())));
      observer.disconnect();
      return updates;
    });
    assert.deepEqual(changed, [], 'refreshing a sibling must not rewrite an unchanged tab');
    assert.match(await tab(2).locator('.title').innerText(), /!$/);
    assert.ok(await tab(1).locator('.x').evaluate(n => n === document.activeElement));
    await tab(1).focus();
    await page.keyboard.press(horizontal ? 'ArrowRight' : 'ArrowDown');
    assert.equal(await page.evaluate(() => commands.filter(c => c.cmd === 'activateTab').at(-1).id), 2);
  }
  await page.evaluate(() => {
    snapshot.active = 2;
    Object.assign(snapshot.tabs[1], { title: 'Audio', audible: true, loading: true });
    __rootedEvent(snapshot);
  });
  await frame();
  assert.equal(await tab(2).getAttribute('aria-selected'), 'true');
  assert.equal(await tab(2).locator('.spin').count(), 1);
  await page.evaluate(() => {
    Object.assign(snapshot.tabs[1], { muted: true, loading: false, url: 'rooted://app/settings.html' });
    __rootedEvent(snapshot);
  });
  await frame();
  assert.equal(await tab(2).locator('.fav-system svg').count(), 1);
  assert.equal(await tab(2).locator('.tab-audio').getAttribute('aria-pressed'), 'true');
  await tab(2).locator('.tab-audio').click();
  assert.equal(await page.evaluate(() => commands.filter(c => c.cmd === 'tabAudioToggle').at(-1).id), 2);
  const saved = await page.evaluate(() => {
    RootedDesign.patch({
      appearance: { theme: 'light', accent: 'lilac' }, layout: { tabsPosition: 'top' },
      density: 'spacious', customCSS: '.tab.active { outline: 1px solid purple; }',
    });
    const json = RootedDesign.export();
    RootedDesign.replace(RootedDesign.defaults());
    RootedDesign.replace(RootedDesign.import(json).value);
    return json;
  });
  await frame();
  assert.equal(await page.evaluate(() => RootedDesign.export()), saved);
  assert.equal(await page.evaluate(() => document.documentElement.dataset.theme), 'light');
  // While dragging, a native snapshot can arrive before the final native drop.
  const from = await tab(1).boundingBox(), to = await tab(3).boundingBox();
  const x = from.x + 12, y = from.y + from.height / 2;
  await page.mouse.move(x, y);
  await page.mouse.down();
  await page.mouse.move(x + 10, y);
  await page.evaluate(() => {
    snapshot.tabs[0].title = 'While dragging';
    __rootedEvent(snapshot);
  });
  await frame();
  await page.evaluate(point => __rootedEvent({ type: 'tabDragEnd', id: 1, ...point }), { x: to.x + 12, y });
  await page.mouse.up();
  await frame();
  assert.equal(await page.evaluate(() => commands.filter(c => c.cmd === 'beginTabDrag').length), 1);
  assert.deepEqual(await page.evaluate(() => commands.filter(c => c.cmd === 'reorderTabs').at(-1).order.slice(0, 3)), [2, 3, 1]);
  assert.equal(await tab(1).locator('.title').textContent(), 'While dragging');
  assert.equal(await tab(2).getAttribute('aria-selected'), 'true');
  assert.equal(await strip.locator('.drag-source').count(), 0);
  assert.deepEqual(errors, []);
  console.log('PASS tab refresh: unchanged siblings, widths, four positions, focus, title, icon, audio, theme round-trip and drag');
} finally {
  await browser.close();
}
