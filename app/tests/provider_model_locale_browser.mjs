// The model editor builds its labels dynamically, after the shared select layer loads.
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
const {chromium} = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const ui = new URL('../ui/', import.meta.url);
const browser = await chromium.launch({headless:true});
try {
  const page = await browser.newPage({
    viewport:{width:950, height:690}, reducedMotion:'reduce', offline:true, serviceWorkers:'block'
  });
  const errors = [], failures = [];
  page.on('pageerror', e => errors.push(e.message));
  page.setDefaultTimeout(4000);
  await page.route('**/*', route => {
    const {origin, pathname} = new URL(route.request().url());
    if (origin !== 'https://ui.invalid' || !/^\/[\w.-]+\.(html|css|js|woff2)$/.test(pathname)) {
      errors.push('Unexpected resource: ' + pathname);
      return route.abort();
    }
    return route.fulfill({path:fileURLToPath(new URL(pathname.slice(1), ui))});
  });
  await page.addInitScript(() => {
    window.__ROOTED_LOCALE__ = 'en-US';
    window.calls = [];
    window.cefQuery = q => {
      const {cmd} = JSON.parse(q.request);
      calls.push(cmd);
      const data = cmd === 'aiConfigGet'
        ? {providers:[{id:'test', name:'API мышления', models:['Reasoning API', 'Моя модель']}]}
        : cmd === 'settingsData' ? {locale:'en-US', motion:'none'} : {};
      queueMicrotask(() => q.onSuccess?.(JSON.stringify(data)));
    };
  });
  await page.goto('https://ui.invalid/providers.html');
  const card = page.locator('.model-card').first();
  const closed = page.locator('.model-card').last();
  const fallback = page.locator('#fallbackChoice');
  const fallbackRadios = page.locator('.fallback-settings [role=radio]');
  await fallbackRadios.nth(1).click();
  const original = await fallback.evaluateHandle(el => [...el.options]);
  await changeLocale('ru-RU');
  if (!await fallbackRadios.nth(1).evaluate(el => el === document.activeElement))
    failures.push(['fallback', 'lost focus']);
  await changeLocale('en-US');
  if (!await fallback.evaluate((el, old) => old.every((n, i) => n === el.options[i]), original))
    failures.push(['fallback', 'options replaced']);
  await card.locator('summary').click();
  const limit = card.getByRole('radiogroup');
  const radio = limit.getByRole('radio', {name:'max_completion_tokens', exact:true});
  const api = card.locator('.rooted-select-trigger');
  const context = card.locator('input[type=number]').first();
  const id = card.locator('input[type=text]').first();
  async function openList() {
    // Let the page's scroll handler settle before opening a list that closes on scroll.
    await api.evaluate(b => {
      b.scrollIntoView({block:'center', behavior:'instant'});
      return new Promise(done => requestAnimationFrame(() => requestAnimationFrame(done)));
    });
    await api.click();
    await page.locator('.rooted-select-pop.open input').waitFor();
  }
  await context.fill('32768');
  await openList();
  await page.locator('.rooted-select-pop.open [data-index="2"]').click();
  await radio.click();
  const initialCalls = await page.evaluate(() => calls.slice());

  async function changeLocale(locale) {
    await page.evaluate(lang => {
      RootedI18n.setLocale(lang);
      return new Promise(done => requestAnimationFrame(() => requestAnimationFrame(done)));
    }, locale);
  }
  async function check(locale, focus, step) {
    await changeLocale(locale);
    const names = locale === 'ru-RU'
      ? ['Поле лимита ответа · Chat Completions', 'API мышления']
      : ['Output limit field · Chat Completions', 'Reasoning API'];
    for (const [i, control] of [limit, api].entries()) {
      const label = await control.evaluate(n => n.closest('label').firstChild.textContent);
      assert.equal(label, names[i]);
      const role = i ? 'button' : 'radiogroup';
      if (await card.getByRole(role, {name:label, exact:true}).count() !== 1)
        failures.push([step, role, label, await control.getAttribute('aria-label')]);
    }
    assert.equal(await closed.evaluate(n => n.open), false);
    const hiddenNames = await closed.locator('[role=radiogroup], .rooted-select-trigger')
      .evaluateAll(nodes => nodes.map(n => n.getAttribute('aria-label')));
    if (hiddenNames.some((name, i) => name !== names[i])) failures.push([step, 'closed card', hiddenNames]);
    assert.equal(hiddenNames.length, 2);
    if (!await focus.evaluate(el => el === document.activeElement)) failures.push([step, 'lost focus']);
    assert.equal(await card.evaluate(n => n.open), true);
    assert.equal(await api.getAttribute('aria-expanded'), 'false');
    assert.equal(await radio.getAttribute('aria-checked'), 'true');
    assert.deepEqual(await card.locator('select').evaluateAll(s => s.map(n => n.value)),
      ['max_completion_tokens', 'toggle']);
    assert.equal(await context.inputValue(), '32768');
    assert.equal(await fallback.inputValue(), JSON.stringify(['test', 'Reasoning API']));
    assert.equal(await fallback.locator('option').first().textContent(), locale === 'ru-RU' ? 'Не выбрана' : 'Not selected');
    assert.equal(await page.locator('#pEnabled').getAttribute('aria-checked'), 'true');
    assert.equal(await page.locator('.provider-label').textContent(), 'API мышления');
    assert.deepEqual(await page.locator('.model-id').allTextContents(), ['Reasoning API', 'Моя модель']);
    assert.equal(await page.locator('#globalSave').isVisible(), true);
  }

  await check('en-US', radio, 'initial');
  await check('ru-RU', radio, 'radio');
  await page.keyboard.press('Tab');
  if (!await api.evaluate(el => el === document.activeElement)) failures.push(['Tab from radio']);
  await page.keyboard.press('Shift+Tab');
  if (!await radio.evaluate(el => el === document.activeElement)) failures.push(['Shift+Tab to radio']);
  await radio.focus();
  await check('en-US', radio, 'radio again');
  await api.focus();
  await check('ru-RU', api, 'trigger');
  await check('en-US', api, 'trigger again');
  await openList();
  await page.locator('.rooted-select-pop.open input').fill('GLM');
  await check('ru-RU', api, 'filter');
  await openList();
  assert.equal(await page.locator('.rooted-select-pop.open input').inputValue(), '');
  await page.keyboard.press('ArrowDown');
  assert.equal(await page.evaluate(() => document.activeElement.getAttribute('role')), 'option');
  await check('en-US', api, 'option');
  await page.locator('#deleteProvider').click();
  await page.locator('#cancelDelete').focus();
  await changeLocale('ru-RU');
  assert.equal(await page.locator('#cancelDelete').evaluate(n => n === document.activeElement), true);
  await page.locator('#cancelDelete').click();
  await closed.locator('summary').click();
  assert.equal(await closed.getByRole('button', {name:'API мышления', exact:true}).count(), 1);
  assert.equal(await closed.getByRole('radiogroup', {name:'Поле лимита ответа · Chat Completions'}).count(), 1);
  await closed.locator('summary').click();
  await id.fill('Несохранённый ID');
  await id.evaluate(el => el.setSelectionRange(2, 6));
  await check('en-US', id, 'draft');
  assert.deepEqual(await id.evaluate(el => [el.value, el.selectionStart, el.selectionEnd]),
    ['Несохранённый ID', 2, 6]);
  assert.deepEqual(await page.evaluate(() => calls), initialCalls);
  // A real edit must still refresh the backup options; no provider changes are saved.
  await page.reload();
  await fallbackRadios.nth(1).click();
  const beforeEdit = await page.evaluate(() => calls.slice());
  const options = () => fallback.locator('option').allTextContents();
  await page.locator('#pName').fill('Мой тест');
  await changeLocale('ru-RU');
  assert.deepEqual(await options(), ['Не выбрана', 'Мой тест · Reasoning API', 'Мой тест · Моя модель']);
  assert.equal(await fallback.inputValue(), JSON.stringify(['test', 'Reasoning API']));
  await page.locator('#addModel').click();
  await changeLocale('en-US');
  assert.equal((await options()).at(-1), 'Мой тест · new-model');
  await page.locator('.model-card[open] .remove-model').click();
  await changeLocale('ru-RU');
  assert.deepEqual(await options(), ['Не выбрана', 'Мой тест · Reasoning API', 'Мой тест · Моя модель']);
  await fallbackRadios.first().click();
  for (let i = 0; i < 2; ++i) {
    await card.locator('summary').click();
    await card.locator('.remove-model').click();
  }
  await changeLocale('en-US');
  assert.deepEqual(await options(), ['Not selected']);
  const empty = await fallback.evaluateHandle(el => el.options[0]);
  await changeLocale('ru-RU');
  assert.deepEqual(await options(), ['Не выбрана']);
  if (!await fallback.evaluate((el, n) => n === el.options[0], empty)) failures.push(['empty option replaced']);
  assert.equal(await fallback.inputValue(), '');
  assert.deepEqual(await page.evaluate(() => calls), beforeEdit);
  assert.deepEqual(errors, []);
  assert.deepEqual(failures, []);
  console.log('PASS model field names, focus, values and draft on live EN/RU changes');
} finally {
  await browser.close();
}
