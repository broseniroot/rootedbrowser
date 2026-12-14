// Built UI in Chromium. Fresh context on each restart; the only cross-session
// state is the synthetic profile captured by the mock CEF bridge.
import assert from 'node:assert/strict';
import {after, test} from 'node:test';
import {readFile} from 'node:fs/promises';
import {fileURLToPath} from 'node:url';
const {chromium} = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const browser = await chromium.launch({headless: true});
after(() => browser.close());
const ui = new URL('../ui/', import.meta.url);
const sample = {t: 'Настройки', u: 'https://example.invalid/ru', at: 1711234567};
const custom = {
  api: 'rooted.design/v1', revision: 17, appearance: {theme: 'light', accent: 'lilac'},
  layout: {tabsPosition: 'left'}, tokens: {accent: '#8767f3'},
  customCSS: '.tab.active { box-shadow: inset 0 -3px #ce74c3; }'
};

async function open(t, path, state = {}) {
  const ctx = await browser.newContext({
    locale: 'ru-RU', viewport: {width: 1120, height: 780},
    reducedMotion: 'reduce', serviceWorkers: 'block'
  });
  const errors = [], calls = [];
  t.after(async () => {await ctx.close(); assert.deepEqual(errors, []);});
  const page = await ctx.newPage();
  page.on('pageerror', e => errors.push(e.message));
  page.setDefaultTimeout(4000);
  await page.route('**/*', async route => {
    const url = new URL(route.request().url());
    if (url.origin !== 'https://rooted.invalid' || !/^\/[\w.-]+$/.test(url.pathname))
      return route.abort();
    const file = new URL(url.pathname.slice(1), ui);
    const content = await readFile(file).catch(() => null);
    if (!content) return route.fulfill({status: 404});
    if (!url.pathname.endsWith('.html')) return route.fulfill({path: fileURLToPath(file)});
    let html = content.toString().replaceAll('rooted://app/', '/');
    if (['ru-RU','en-US'].includes(state.locale)) {
      html = html.replace(/<html\b[^>]*>/, tag =>
        tag.replace(/\sdata-locale="[^"]*"/g, '').replace('<html', '<html data-locale="' + state.locale + '"'));
    }
    return route.fulfill({body: html, contentType: 'text/html; charset=utf-8'});
  });
  await page.exposeFunction('fixtureQuery', d => {
    calls.push(d);
    switch (d.cmd) {
      case 'settingsData': return {displayName: 'Загрузки', motion: 'none', locale: state.locale};
      case 'designGet': return state.design || {};
      case 'setSetting':
        if (state.reject === d.cmd) throw Error('Write refused');
        if (d.k === 'locale' && ['en-US', 'ru-RU'].includes(d.v)) state.locale = d.v;
        return {locale: state.locale};
      case 'welcomeStatus': return {pending: !!state.pending, locale: state.locale || 'en-US'};
      case 'welcomeTheme':
        if (state.reject === d.cmd) throw Error('Write refused');
        if (!state.pending || d.expectedRevision !== state.design.revision) throw Error('Conflict');
        state.design.appearance.theme = d.theme;
        state.design.revision++;
        return state.design;
      case 'welcomeDone':
        if (state.reject === d.cmd) throw Error('Write refused');
        if (!state.pending) throw Error('Already confirmed');
        state.pending = false;
        return {done: true};
      case 'historyList': return {v: [sample]};
      case 'bookmarksList': return {b: []};
      case 'setupHandoff': return state.handoff || {present: false};
      case 'setupHandoffDone': state.handoff = {present: false}; return {};
      case 'importScan': return {browsers: [
        {id: 'first', name: 'Chromium', profile: 'Local A', kind: 'chromium'},
        {id: 'second', name: 'Firefox', profile: 'Local B', kind: 'firefox'}
      ]};
      default: return {};
    }
  });
  await page.addInitScript(() => {
    window.cefQuery = q => {
      window.fixtureQuery(JSON.parse(q.request)).then(
        r => q.onSuccess?.(JSON.stringify(r)), e => q.onFailure?.(-1, e.message));
      return 1;
    };
  });
  const response = await page.goto('https://rooted.invalid/' + path);
  assert.equal(response.status(), 200, path);
  return {page, calls, writes: () => calls.filter(c => /^(setSetting|designSave|appearanceSet|importRun|welcomeTheme|welcomeDone)$/.test(c.cmd))};
}
async function settings(t, state, lang) {
  const f = await open(t, 'settings.html', state);
  const p = f.page;
  await p.waitForFunction(() => document.querySelector('#displayName').value === 'Загрузки');
  assert.equal(await p.evaluate(() => navigator.language), 'ru-RU');
  assert.equal(await p.locator('#pageTitle').innerText(), lang === 'ru-RU' ? 'Настройки' : 'Settings');
  assert.equal(await p.locator('html').getAttribute('data-locale'), lang);
  assert.equal((await p.locator('html').getAttribute('lang')).split('-')[0], lang.slice(0, 2));
  assert.equal(await p.locator('#uiLocale').inputValue(), lang);
  assert.deepEqual((await p.locator('#uiLocale option').evaluateAll(a => a.map(o => o.value))).sort(), ['en-US', 'ru-RU']);
  assert.deepEqual(f.writes(), []);
  return f;
}
test('new profile: English even with Russian system, RU then EN across separate restarts', async t => {
  const state = {};
  for (const [from, to, title] of [['en-US', 'ru-RU', 'Настройки'], ['ru-RU', 'en-US', 'Settings']]) {
    const {page, writes} = await settings(t, state, from);
    await page.selectOption('#uiLocale', to);
    await page.waitForFunction(text => document.querySelector('#pageTitle').innerText === text, title);
    assert.equal(state.locale, to);
    assert.deepEqual(writes(), [{cmd: 'setSetting', k: 'locale', v: to}]);
    assert.equal(await page.locator('#displayName').inputValue(), 'Загрузки');
    await page.close();
  }
  await settings(t, state, 'en-US');
});
test('migrated RU profile: UI language changes do not alter the custom design or display name', async t => {
  const state = {locale: 'ru-RU', design: structuredClone(custom)};
  const {page, writes} = await settings(t, state, 'ru-RU');
  await page.waitForFunction(() => window.RootedDesign?.get().revision === 17);
  const before = await page.evaluate(() => window.RootedDesign.get());
  assert.equal(before.tokens.accent, '#8767f3');
  await page.selectOption('#uiLocale', 'en-US');
  await page.waitForFunction(() => document.querySelector('#pageTitle').innerText === 'Settings');
  assert.deepEqual(await page.evaluate(() => window.RootedDesign.get()), before);
  assert.equal(await page.locator('#displayName').inputValue(), 'Загрузки');
  assert.deepEqual(writes(), [{cmd: 'setSetting', k: 'locale', v: 'en-US'}]);
});
test('native broadcast updates history labels but leaves a title equal to a UI string intact', async t => {
  const state = {locale: 'en-US'};
  const {page, writes} = await open(t, 'data.html?tab=history', state);
  await page.locator('.row-title').waitFor();
  for (const [locale, title] of [['en-US', 'History'], ['ru-RU', 'История'], ['en-US', 'History']]) {
    if (state.locale !== locale) {
      state.locale = locale;
      await page.evaluate(locale => dispatchEvent(new CustomEvent('rooted-native', {detail: {type: 'settingsChanged', locale}})), locale);
    }
    await page.waitForFunction(s => document.querySelector('#pageTitle').innerText === s, title);
    // Locale events change the heading synchronously but rebuild the rows
    // after the new historyList/bookmarksList responses have both arrived.
    await page.locator('#list[aria-busy="false"] .row-title').waitFor({state: 'visible'});
    const row = page.locator('.row-title');
    assert.equal(await row.textContent(), sample.t);
    // .history-item uses content-visibility:auto. Chromium can assign a
    // layout box one paint before the row has rendered text.
    await page.waitForFunction(() => document.querySelector('.row-title')?.innerText.length > 0);
    assert.equal(await row.innerText(), sample.t);
    assert.equal(await page.locator('.row-link').getAttribute('href'), sample.u);
    assert.match(await page.locator('#q').getAttribute('aria-label'), locale === 'ru-RU' ? /истории/i : /history/i);
  }
  assert.deepEqual(writes(), []);
});
for (const locale of ['en-US', 'ru-RU']) {
  test(locale + ': installer selection once, no implicit import on restart or reused profile', async t => {
    const handoff = {present: true, importFrom: 'firefox'};
    const state = {locale, handoff};
    for (const mode of ['fresh', 'restart', 'reused']) {
      if (mode === 'reused') state.handoff = {...handoff, profileReused: true};
      const {page, calls, writes} = await open(t, 'import.html', state);
      await page.waitForSelector('.import-card');
      const selected = page.locator('.import-profile:checked');
      if (mode === 'fresh') {
        await page.locator('.import-setup-note').waitFor();
        assert.match(await page.locator('.import-setup-note').innerText(), locale === 'ru-RU' ? /Установщик/i : /install/i);
      } else {
        assert.equal(await page.locator('.import-setup-note').count(), 0);
      }
      assert.deepEqual(await selected.evaluateAll(a => a.map(o => o.dataset.id)), [mode === 'fresh' ? 'second' : 'first']);
      assert.equal(calls.filter(c => c.cmd === 'setupHandoffDone').length, mode === 'fresh' ? 1 : 0);
      assert.deepEqual(writes(), []);
      await page.close();
    }
  });
}
test('settings storage failure: previous locale stays selected, visible error and retry', async t => {
  const state = {locale: 'ru-RU', reject: 'setSetting'};
  const {page, writes} = await settings(t, state, 'ru-RU');
  await page.selectOption('#uiLocale', 'en-US');
  await page.locator('#uiLocaleError').waitFor();
  assert.ok((await page.innerText('#uiLocaleError')).trim());
  assert.equal(await page.locator('#uiLocale').inputValue(), 'ru-RU');
  assert.equal(await page.locator('#pageTitle').innerText(), 'Настройки');
  state.reject = '';
  await page.selectOption('#uiLocale', 'en-US');
  await page.waitForFunction(() => document.querySelector('#pageTitle').innerText === 'Settings');
  assert.equal(state.locale, 'en-US');
  assert.equal(writes().length, 2);
});
const firstProfile = () => ({
  pending: true,
  design: {api: 'rooted.design/v1', revision: 4, appearance: {theme: 'dark', accent: 'mint'}}
});
const step = (page, value) => page.locator('#welcomeWizard[data-step="' + value + '"]').waitFor();
const choice = (name, value) => 'input[name="' + name + '"][value="' + value + '"]';
async function pick(page, name, value) {
  const opt = page.locator(choice(name, value));
  if (!await opt.isChecked()) await opt.locator('..').click();
  assert.equal(await opt.isChecked(), true);
}
for (const [locale, theme, action] of [
  ['en-US', 'light', 'skip'], ['ru-RU', 'system', 'import'], ['ru-RU', 'dark', 'skip']
]) test('first start: ' + [locale, theme, action].join(', '), async t => {
  const state = firstProfile();
  const {page, writes} = await open(t, 'welcome.html', state);
  await step(page, 'language');
  assert.equal(await page.isChecked(choice('locale', 'en-US')), true);
  assert.deepEqual(writes(), []);
  await pick(page, 'locale', locale);
  await page.click('#welcomeNext');
  await step(page, 'theme');
  assert.equal(state.locale, locale);
  assert.equal(await page.locator('html').getAttribute('data-locale'), locale);
  await pick(page, 'theme', theme);
  await page.click('#welcomeNext');
  await step(page, 'import');
  assert.deepEqual(state.design.appearance, {theme, accent: 'mint'});
  assert.equal(state.pending, true);
  assert.deepEqual(writes(), [
    {cmd: 'setSetting', k: 'locale', v: locale},
    {cmd: 'welcomeTheme', theme, expectedRevision: 4}
  ]);
  await page.click(action === 'import' ? '#welcomeImport' : '#welcomeSkip');
  await page.waitForURL('**/' + (action === 'import' ? 'import' : 'newtab') + '.html');
  assert.equal(state.pending, false);
  assert.deepEqual(writes().slice(2), [{cmd: 'welcomeDone', action}]);
  await page.close();
  const restart = await open(t, 'welcome.html', state);
  await restart.page.waitForFunction(() => document.querySelector('#welcomeWizard')?.dataset.step === 'done');
  assert.deepEqual(restart.writes(), []);
  assert.ok(restart.page.url().endsWith('/welcome.html'));
});
test('each failed onboarding write blocks progression, no import, retry succeeds', async t => {
  const state = firstProfile();
  const {page, writes} = await open(t, 'welcome.html', state);
  await step(page, 'language');
  await pick(page, 'locale', 'ru-RU');
  for (const [current, cmd, next] of [
    ['language', 'setSetting', 'theme'], ['theme', 'welcomeTheme', 'import'], ['import', 'welcomeDone', '']
  ]) {
    if (current === 'theme') await pick(page, 'theme', 'light');
    const control = current === 'import' ? '#welcomeSkip' : '#welcomeNext';
    state.reject = cmd;
    await page.click(control);
    await page.locator('#welcomeError[role="alert"]').waitFor();
    assert.ok((await page.innerText('#welcomeError')).trim());
    await step(page, current);
    assert.equal(state.pending, true);
    assert.equal(writes().at(-1).cmd, cmd);
    state.reject = '';
    await page.click(control);
    if (next) await step(page, next);
  }
  await page.waitForURL('**/newtab.html');
  assert.equal(state.pending, false);
  assert.deepEqual(writes().map(c => c.cmd), ['setSetting','setSetting','welcomeTheme','welcomeTheme','welcomeDone','welcomeDone']);
});
