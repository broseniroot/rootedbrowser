// Local generated UI only. No Windows/CEF profile, provider or import source.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
const { chromium } = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const browser = await chromium.launch({ headless: true });
const app = new URL('../', import.meta.url);
const errors = [];
const get = (name) => readFileSync(new URL(name, app), 'utf8');
const shot = async (page, name) => {
  if (process.env.WELCOME_SHOTS) await page.screenshot({ path: process.env.WELCOME_SHOTS + '/' + name + '.png', fullPage: true });
};
async function fixture({locale = 'en-US', pending = true, width = 1060, pageName = 'welcome'} = {}) {
  const p = await browser.newPage({ viewport: { width, height: 660 }, reducedMotion: 'reduce' });
  p.setDefaultTimeout(4000);
  p.on('pageerror', error => errors.push(error.message));
  await p.route('**/*', route => {
    const u = new URL(route.request().url());
    if (u.origin !== 'https://rooted.invalid' || u.pathname !== '/' + pageName + '.html') return route.abort();
    const html = get('ui/' + pageName + '.html');
    const design = {api:'rooted.design/v1',revision:7,appearance:{ theme:'dark',accent:'lilac' },density:'spacious'};
    const body = html.replace('<html ', '<html data-locale="' + locale + '" ')
      .replace('<head>', '<head><script type="application/json" id="rooted-design-boot">' + JSON.stringify(design) + '</script>');
    return route.fulfill({ body, contentType: 'text/html; charset=utf-8' });
  });
  await p.addInitScript(({locale,pending}) => {
    // Native early boot must beat a stale mock or per-origin store.
    window.__ROOTED_LOCALE__ = locale === 'en-US' ? 'ru-RU' : 'en-US';
    localStorage.setItem('rooted.locale.v1', window.__ROOTED_LOCALE__);
    window.setupCalls = [];
    window.rejectOnce = '';
    window.cefQuery = q => {
      const d = JSON.parse(q.request);
      setupCalls.push(d);
      const ok = data => queueMicrotask(() => q.onSuccess?.(JSON.stringify(data)));
      if (d.cmd === rejectOnce) {
        window.rejectOnce = '';
        queueMicrotask(() => q.onFailure?.(-2,'fixture failure'));
      } else if (d.cmd === 'welcomeStatus') ok({ pending, locale });
      else if (d.cmd === 'setSetting' && d.k === 'locale') {
        locale = d.v;
        ok({locale});
      } else if (d.cmd === 'welcomeTheme') {
        ok({api:'rooted.design/v1',revision:d.expectedRevision + 1,appearance:{theme:d.theme,accent:'lilac'},density:'spacious'});
      } else if (d.cmd === 'welcomeDone') {
        pending = false;
        ok({done:true});
      } else if (d.cmd === 'settingsData') ok({locale,theme:'dark',accent:'lilac'});
      else ok({});
      return setupCalls.length;
    };
  }, { locale, pending });
  await p.goto('https://rooted.invalid/' + pageName + '.html');
  assert.equal(await p.evaluate(() => RootedI18n.locale), locale);
  return p;
}
async function at(p, step) {
  await p.locator('#welcomeWizard[data-step="' + step + '"]:not([aria-busy])').waitFor();
  assert.equal(await p.evaluate(() => document.documentElement.scrollWidth > innerWidth), false);
  assert.equal(await p.locator('#welcomeTitle').innerText().then(s => !s || s.includes('[welcome.')), false);
}
async function fail(p, cmd, button, step) {
  await p.evaluate(cmd => window.rejectOnce = cmd, cmd);
  await p.click(button);
  await p.locator('#welcomeError').waitFor();
  await at(p,step);
  assert.equal(await p.locator('#welcomeError').getAttribute('role'), 'alert');
}
try {
  for (const locale of ['en-US','ru-RU']) {
    const p = await browser.newPage({viewport:{width:1280,height:780}});
    p.setDefaultTimeout(6000);
    p.on('pageerror',error => errors.push(error.message));
    await p.addInitScript(locale => localStorage.setItem('rooted.locale.v1',locale),locale);
    const url = new URL('preview.html?page=settings',app).href;
    await p.route('**/*',r => r.request().url() === url ? r.continue() : r.abort());
    await p.goto(url);
    const frame = p.frameLocator('#contentFrame');
    await frame.locator('#mcpList .mcp-empty').waitFor({state:'attached'});
    assert.equal(await frame.locator('#uiLocale').inputValue(),locale);
    assert.equal(await frame.locator('#mcpList .mcp-row').count(),0);
    assert.equal(await p.locator('#previewNote').textContent(),'');
    assert.deepEqual(await p.evaluate(()=>RootedPreview.request({cmd:'mcpList'})),{servers:[],presets:[]});
    console.log('PASS preview settings',locale,'empty server list, no background notice');
    await p.close();
  }
  for (const width of [1060,320]) {
    const p = await fixture({width});
    await at(p,'language');
    assert.equal(await p.locator('#welcomeTitle').innerText(), 'Choose your language');
    assert.equal(await p.locator('input[name=locale]:checked').inputValue(), 'en-US');
    await shot(p, 'language-' + width);
    await p.keyboard.press('Tab');
    assert.equal(await p.evaluate(() => document.activeElement.name), 'locale');
    await p.keyboard.press('ArrowRight');
    assert.equal(await p.locator('input[name=locale]:checked').inputValue(), 'ru-RU');
    await fail(p,'setSetting','#welcomeNext','language');
    assert.equal(await p.evaluate(() => RootedI18n.locale), 'en-US');
    await p.keyboard.press('Enter');
    await at(p,'theme');
    assert.equal(await p.locator('#welcomeTitle').innerText(), 'Выберите тему');
    assert.equal(await p.evaluate(() => RootedI18n.locale), 'ru-RU');
    await p.check('input[value=light]');
    assert.equal(await p.getAttribute('html','data-theme'), 'light');
    assert.equal(await p.evaluate(() => setupCalls.some(c => c.cmd === 'welcomeTheme')), false);
    await shot(p, 'theme-' + width);
    await p.click('#welcomeBack');
    await at(p,'language');
    assert.equal(await p.getAttribute('html','data-theme'), 'dark');
    await p.click('#welcomeNext');
    await at(p,'theme');
    await p.evaluate(() => dispatchEvent(new CustomEvent('rooted-native', {
      detail:{type:'settingsChanged',design:{
        api:'rooted.design/v1',revision:8,appearance:{theme:'light',accent:'lilac'},density:'spacious',
      }},
    })));
    assert.equal(await p.locator('input[name=theme]:checked').inputValue(),'light');
    await p.check('input[value=system]');
    await fail(p,'welcomeTheme','#welcomeNext','theme');
    await p.click('#welcomeNext');
    await at(p,'import');
    const state = await p.evaluate(() => RootedDesign.get());
    assert.equal(state.appearance.theme,'system');
    assert.equal(state.appearance.accent,'lilac');
    assert.equal(state.density,'spacious');
    await shot(p,'import-' + width);
    const choice = width === 320 ? 'skip' : 'import';
    const button = choice === 'skip' ? '#welcomeSkip' : '#welcomeImport';
    await fail(p,'welcomeDone',button,'import');
    await p.click(button);
    const calls = await p.evaluate(() => setupCalls);
    assert.equal(calls.filter(c => c.cmd === 'welcomeDone').length, 2);
    assert.ok(calls.filter(c => c.cmd === 'welcomeDone').every(c => c.action === choice));
    assert.ok(calls.filter(c => c.cmd === 'welcomeTheme').every(c => c.expectedRevision === 8));
    assert.ok(!calls.some(c => /^import|^setupHandoff/.test(c.cmd)));
    console.log('PASS wizard',width,choice,'keyboard, preview, rollback, failure/retry, explicit choice');
    await p.close();
  }
  {
    const p = await fixture({locale:'ru-RU',pending:false});
    await at(p,'done');
    assert.equal(await p.locator('#welcomeNext').isVisible(),false);
    assert.equal(await p.evaluate(() => setupCalls.some(c => /^(welcomeTheme|welcomeDone|setSetting)$/.test(c.cmd))),false);
    await p.close();
    console.log('PASS completed/private profile: no write, prompt or navigation');
  }
  for (const width of [640, 320]) {
    const p = await fixture({ locale:'ru-RU',width });
    // Renderer text simulation, not a Windows system-DPI measurement.
    await p.addStyleTag({content:'html{font-size:200%!important} #welcomeWizard :is(button,.w-choice){font-size:1rem!important}'});
    await at(p,'language');
    await p.click('#welcomeNext');
    await at(p,'theme');
    await p.check('input[value=light]');
    assert.equal(await p.getAttribute('html','data-theme'),'light');
    await at(p,'theme');
    await shot(p,'theme-text-200-' + width);
    await p.click('#welcomeNext');
    await at(p,'import');
    for (const id of ['welcomeBack','welcomeSkip','welcomeImport']) {
      const fits = await p.locator('#' + id).evaluate(n => n.scrollWidth <= n.clientWidth + 1 && n.scrollHeight <= n.clientHeight + 1);
      assert.ok(fits, id + ' clipped at ' + width);
    }
    await shot(p,'import-text-200-' + width);
    await p.close();
    console.log('PASS light theme, 200% renderer text,' + width + ' CSS px');
  }
  for (const locale of ['en-US','ru-RU']) {
    const p = await fixture({locale,pageName:'settings',width:1400});
    const other = locale === 'en-US' ? 'ru-RU' : 'en-US';
    assert.equal(await p.locator('#uiLocale').inputValue(),locale);
    await p.evaluate(() => { localStorage.removeItem('rooted.locale.v1'); window.rejectOnce = 'setSetting'; });
    await p.selectOption('#uiLocale',other,{force:true});
    await p.locator('#uiLocaleError').waitFor({state:'attached'});
    assert.equal(await p.locator('#uiLocaleError').evaluate(e => e.hidden),false);
    assert.equal(await p.locator('#uiLocale').inputValue(),locale);
    await p.selectOption('#uiLocale',other,{force:true});
    await p.waitForFunction(other => RootedI18n.locale === other,other);
    assert.equal(await p.locator('#uiLocaleLabel').textContent(), other === 'ru-RU' ? 'Язык интерфейса' : 'Interface language');
    assert.equal(await p.evaluate(() => localStorage.getItem('rooted.locale.v1')),null);
    await p.evaluate(locale => dispatchEvent(new CustomEvent('rooted-native',{detail:{type:'settingsChanged', locale, design:RootedDesign.get()}})),locale);
    assert.equal(await p.locator('#uiLocale').inputValue(),locale);
    console.log('PASS settings',locale,'native boot, failure, save, remote change');
    await p.close();
  }
  for (const target of ['newtab','import']) {
    const p = await browser.newPage({viewport:{width:1280,height:780}});
    p.setDefaultTimeout(6000);
    p.on('pageerror',error => errors.push(error.message));
    await p.route('**/*',route => route.request().url() === 'https://rooted.invalid/preview.html?page=welcome'
      ? route.fulfill({body:get('preview.html'),contentType:'text/html; charset=utf-8'}) : route.abort());
    await p.goto('https://rooted.invalid/preview.html?page=welcome');
    assert.equal(await p.locator('html').getAttribute('lang'),'en-US');
    assert.equal(await p.locator('#demoMenu').textContent(), 'Menu');
    const frame = p.frameLocator('#contentFrame');
    await frame.locator('#welcomeWizard[data-step=language]').waitFor();
    assert.equal(await frame.locator('input[name=locale]:checked').inputValue(),'en-US');
    await frame.locator('input[value="ru-RU"]').check();
    await frame.locator('#welcomeNext').click();
    await frame.locator('input[value=light]').check();
    await frame.locator('#welcomeNext').click();
    await frame.locator(target === 'newtab' ? '#welcomeSkip' : '#welcomeImport').click();
    await p.waitForFunction(target => RootedPreview.getState().route === target,target);
    assert.equal(await p.evaluate(() => localStorage.getItem('rooted.locale.v1')),'ru-RU');
    assert.equal(await p.evaluate(() => document.documentElement.dataset.theme),'light');
    assert.equal(await p.locator('#demoMenu').textContent(), 'Меню');
    assert.equal(await p.evaluate(() => document.getElementById('chromeFrame').contentWindow.RootedI18n.locale),'ru-RU');
    console.log('PASS preview default EN → RU, theme persisted, route',target);
    await p.close();
  }
  assert.deepEqual(errors,[]);
} finally { await browser.close(); }
