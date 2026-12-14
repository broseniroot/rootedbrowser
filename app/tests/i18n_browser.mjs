// Generated resources in an isolated origin. No external connections, native data or profiles.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {test, after} from 'node:test';
const {chromium} = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const browser = await chromium.launch({headless: true});
after(() => browser.close());

async function open(t, page, options = {}) {
  const p = await browser.newPage({reducedMotion:'reduce'});
  p.setDefaultTimeout(5000);
  const errors = [];
  p.on('pageerror', e => errors.push(e.message));
  t.after(async () => { await p.close(); assert.deepEqual(errors, []); });
  await p.route('**/*', async route => {
    const url = new URL(route.request().url());
    if (url.origin !== 'https://ui.test' || !/^\/[\w.-]+$/.test(url.pathname)) return route.abort();
    const name = url.pathname.slice(1);
    const path = new URL('../ui/' + name, import.meta.url);
    let body = await readFile(path).catch(() => null);
    if (!body) return route.abort();
    if (options.native && name.endsWith('.html'))
      body = body.toString().replace('<html', '<html data-locale="' + options.native + '"');
    const contentType = name.endsWith('.html') ? 'text/html' : name.endsWith('.js') ?
      'text/javascript' : name.endsWith('.css') ? 'text/css' : 'application/octet-stream';
    return route.fulfill({body, contentType});
  });
  await p.addInitScript(opts => {
    window.__ROOTED_LOCALE__ = opts.mock;
    if (opts.stored) localStorage.setItem('rooted.locale.v1', opts.stored);
    const sample = {u:'https://example.invalid/name', t:'Настройки', at:1701000000};
    const data = {
      settingsData:{theme:'dark', accent:'mint'},
      defaultBrowserState:{state:'default'},
      aiVoiceStatus:{helper:true, models:{small:{present:true,size:1048576}}},
      historyList:{v:[sample]}, bookmarksList:{b:[sample]},
      hotkeysList:{bindings:[
        {id:'new_tab', action:'new_tab', label:'Новая вкладка', keys:'Ctrl+T', enabled:true},
        {id:'my_tab', action:'new_tab', label:'Новая вкладка', keys:'Ctrl+J', custom:true, enabled:true}
      ]}
    };
    if (!opts.web) window.cefQuery = q => {
      const cmd = JSON.parse(q.request).cmd;
      queueMicrotask(() => q.onSuccess?.(JSON.stringify(data[cmd] || {})));
      return 1;
    };
    window.atReady = new Promise(resolve => addEventListener('DOMContentLoaded', () =>
      requestAnimationFrame(() => resolve([document.documentElement.lang,
        window.RootedI18n?.locale, document.getElementById('newtab')?.getAttribute('aria-label')]))));
  }, options);
  await p.goto('https://ui.test/' + page);
  return p;
}

const change = (p, locale) => p.evaluate(locale => {
  dispatchEvent(new CustomEvent('rooted-native', {detail:{type:'settingsChanged', locale}}));
}, locale);

for (const [name, opts, expected] of [
  ['new profile', {}, 'en-US'],
  ['ignore storage in native shell', {stored:'ru-RU'}, 'en-US'],
  ['native attribute overrides mock', {native:'ru-RU', mock:'en-US'}, 'ru-RU'],
  ['mock overrides storage', {mock:'ru-RU', web:true, stored:'en-US'}, 'ru-RU'],
  ['preview storage', {web:true, stored:'ru-RU'}, 'ru-RU'],
  ['invalid values', {web:true, stored:'ru', mock:'en'}, 'en-US']
]) test('early language: ' + name, async t => {
  const p = await open(t, 'index.html', opts);
  assert.deepEqual(await p.evaluate(() => window.atReady), [expected, expected,
    expected === 'en-US' ? 'New tab (Ctrl+T)' : 'Новая вкладка (Ctrl+T)']);
});

test('locale changes preserve URLs, user input, external tab titles and parameter text', async t => {
  const p = await open(t, 'index.html');
  await p.evaluate(() => window.__rootedEvent({type:'tabs', active:1, tabs:[
    {id:1,title:'Настройки', url:'https://example.invalid/'}]}));
  await p.locator('.tab .title').waitFor();
  await p.locator('#omnibox').focus();
  await p.locator('#omnibox').evaluate(input => {input.value = 'Настройки';});
  for (const locale of ['ru-RU', 'en-US']) {
    await change(p, locale);
    const result = await p.evaluate(() => {
      const i = window.RootedI18n;
      return [i.locale, i.t('omnibox.searchEngine', {name:'$& {count} Настройки'}),
        [1,2,5,21].map(count => i.t('omnibox.count', {count}).split('.')[0])];
    });
    assert.equal(result[0], locale);
    assert.ok(result[1].endsWith('$& {count} Настройки'));
    assert.deepEqual(result[2], locale === 'en-US' ?
      ['1 suggestion','2 suggestions','5 suggestions','21 suggestions'] :
      ['1 подсказка','2 подсказки','5 подсказок','21 подсказка']);
    assert.equal(await p.locator('#omnibox').inputValue(), 'Настройки');
    assert.equal(await p.locator('.tab .title').textContent(), 'Настройки');
  }
  assert.equal(await p.evaluate(() => localStorage.getItem('rooted.locale.v1')), null);
});

for (const [section, en, ru] of [['history','Search history','Поиск по истории'],
                                 ['bookmarks','Search bookmarks','Поиск по закладкам']])
  test('search and source data are preserved: ' + section, async t => {
    const p = await open(t, 'data.html?tab=' + section);
    await p.locator('#q').fill('Настройки');
    for (const locale of ['ru-RU','en-US']) {
      await change(p, locale);
      const text = locale === 'en-US' ? en : ru;
      assert.equal(await p.locator('#q').getAttribute('aria-label'), text);
      assert.equal(await p.locator('#q').getAttribute('placeholder'), text);
      assert.equal(await p.locator('#q').inputValue(), 'Настройки');
      assert.equal(await p.locator('.row-title').textContent(), 'Настройки');
      assert.equal(await p.locator('.row-link').getAttribute('href'), 'https://example.invalid/name');
    }
  });

test('built-in action names translate; user-defined names do not', async t => {
  const p = await open(t, 'hotkeys.html');
  await p.locator('.hotkey-row strong').first().waitFor();
  assert.deepEqual(await p.locator('.hotkey-row strong').allTextContents(), ['New tab','Новая вкладка']);
  await change(p, 'ru-RU');
  assert.deepEqual(await p.locator('.hotkey-row strong').allTextContents(), ['Новая вкладка','Новая вкладка']);
});

test('Ctrl+K uses localized index, preserving an active query and edited profile name', async t => {
  const p = await open(t, 'settings.html');
  await p.locator('#displayName').evaluate(input => {input.value = 'Настройки';});
  await p.keyboard.press('Control+k');
  const search = p.locator('.rp-input');
  await search.fill('Zoom in');
  assert.match(await p.locator('.rp-list').textContent(), /Zoom in/);
  await change(p, 'ru-RU');
  assert.equal(await search.inputValue(), 'Zoom in');
  assert.equal(await p.locator('.rp-list').getAttribute('aria-label'), 'Результаты');
  await search.fill('Увеличить масштаб');
  assert.match(await p.locator('.rp-list').textContent(), /Увеличить масштаб/);
  await change(p, 'en-US');
  assert.equal(await p.locator('#displayName').inputValue(), 'Настройки');
  assert.equal(await p.locator('.rp-list').getAttribute('aria-label'), 'Results');
});

test('settings locale updates breadcrumbs and accessible names without resetting navigation', async t => {
  const p = await open(t, 'settings.html');
  await p.setViewportSize({width:1280,height:520});
  await p.locator('.settings-subnav [data-snav="s-appearance"]').evaluate(a => a.click());
  await p.locator('#uiScale').evaluate(el => {
    el.value = el.options[1].value;
    document.documentElement.style.scrollBehavior = 'auto';
    window.scrollTo({top:60,behavior:'instant'});
  });
  const snapshot = () => p.evaluate(async () => {
    await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
    const q = selector => document.querySelector(selector);
    const active = q('.settings-subnav [aria-current="true"]');
    const field = q('#uiScale');
    return {
      id:active.dataset.snav, active:active.textContent.trim(),
      crumb:q('#settingsCrumb').textContent.trim(),
      selected:field.value, scroll:window.scrollY,
      accessible:field.parentElement.querySelector('.rooted-select-trigger')?.getAttribute('aria-label'),
      scale:q('label[for="uiScale"] strong').textContent.trim(),
      theme:q('label[for="theme"] strong').textContent.trim(),
      group:q('#theme').closest('[role="radiogroup"]')?.getAttribute('aria-label')
    };
  });
  const initial = await snapshot();
  assert.ok(initial.scroll > 0);
  for (const locale of ['ru-RU','en-US']) {
    await change(p, locale);
    const view = await snapshot();
    assert.equal(view.id, 's-appearance');
    assert.equal(view.active, locale === 'ru-RU' ? 'Внешний вид' : 'Appearance');
    assert.equal(view.crumb, view.active);
    assert.equal(view.accessible, view.scale);
    assert.equal(view.group, view.theme);
    assert.equal(view.selected, initial.selected);
    assert.equal(view.scroll, initial.scroll);
  }
});

test('wrapped select names exclude the entire options list in both control styles', async t => {
  const p = await open(t, 'settings.html');
  await p.evaluate(() => {
    const row = document.createElement('div');
    row.className = 'setting-row';
    for (const count of [2,8]) {
      const owner = document.createElement('label');
      const select = document.createElement('select');
      select.id = 'fixture' + count;
      for (let i = 0; i < count; i++) select.add(new Option('Name ' + i, 'item' + i));
      owner.append('Backup model', select);
      row.append(owner);
    }
    document.body.append(row);
    window.RootedSelect.upgradeAll(row);
    addEventListener('rooted-locale', () => {
      for (const owner of row.children) owner.firstChild.data = 'Запасная модель';
      row.querySelectorAll('select').forEach(s => window.RootedSelect.refresh(s));
    }, {once:true});
  });
  for (const value of ['Backup model','Запасная модель']) {
    if (value === 'Запасная модель') await change(p, 'ru-RU');
    assert.equal(await p.locator('[role="radiogroup"]:has(#fixture2)').getAttribute('aria-label'), value);
    assert.equal(await p.locator('#fixture8 + .rooted-select-trigger').getAttribute('aria-label'), value);
    assert.equal(await p.locator('#fixture2').inputValue(), 'item0');
    assert.equal(await p.locator('#fixture8').inputValue(), 'item0');
  }
});

test('status text follows language changes without translating model identifiers', async t => {
  const p = await open(t, 'settings.html');
  for (const locale of ['en-US','ru-RU','en-US']) {
    await change(p, locale);
    const text = await p.locator('#aiVoiceStatus').textContent();
    assert.match(text, locale === 'en-US' ? /Model small downloaded \(1 MB\)/ : /Модель small скачана \(1 МБ\)/);
    assert.equal(await p.locator('#aiVoiceModel').inputValue(), 'small');
    assert.match(await p.locator('#defaultBrowserText').textContent(), locale === 'en-US' ?
      /ROOTED is your default browser/ : /ROOTED — браузер по умолчанию/);
  }
});

test('import status templates format counts without rewriting data', async t => {
  const p = await open(t, 'import.html');
  for (const locale of ['en-US','ru-RU']) {
    await change(p, locale);
    const [count, message] = await p.evaluate(() => [
      window.RootedI18n.t('import.entryCount', {count:21}),
      window.RootedI18n.t('import.notConfirmed', {error:'Original $& {error} ошибка'})
    ]);
    assert.equal(count, locale === 'en-US' ? '21 entries' : '21 запись');
    assert.ok(message.includes('Original $& {error} ошибка'));
    assert.ok(!message.startsWith('['));
  }
});
