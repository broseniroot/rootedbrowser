// The real generated preview, including its controls and browser toolbar.
// All measurements are in CSS pixels. Never connect to a profile or website.
import assert from 'node:assert/strict';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const browser=await chromium.launch({headless:true});
const url=new URL('../preview.html?page=welcome',import.meta.url).href;
try {
  for(const [width,height,locale] of [[950,690,'ru-RU'],[950,690,'en-US'],[1366,768,'en-US'],[320,690,'ru-RU']]) {
    const page=await browser.newPage({viewport:{width,height},colorScheme:'light',reducedMotion:'reduce'});
    page.setDefaultTimeout(5000);
    const issues=[];
    page.on('pageerror',e=>issues.push(e.message));
    await page.route('**/*',r=>{
      if (r.request().url()===url) return r.continue();
      if (/^https?:/.test(r.request().url())) issues.push(r.request().url());
      return r.abort();
    });
    await page.goto(url);
    const frame=page.frameLocator('#contentFrame');
    const preview=frame.locator('#welcomePreview');
    const state=()=>page.evaluate(()=>[RootedPreview.getState().settings.locale,
      localStorage.getItem('rooted.locale.v1'),document.documentElement.dataset.theme]);
    async function at(step) {
      await frame.locator('#welcomeWizard[data-step="'+step+'"]:not([aria-busy])').waitFor();
      assert.equal(await frame.locator('#welcomeProgress [aria-current=step]').getAttribute('data-stage'),step);
      assert.equal(await frame.locator('html').evaluate(n=>n.ownerDocument.activeElement.id),'welcomeTitle');
      const box=await frame.locator('html').evaluate(n=>({
        width:n.clientWidth, height:n.clientHeight, horizontal:n.scrollWidth-n.clientWidth,
        vertical:n.scrollHeight-n.clientHeight, clipped:Array.from(n.querySelectorAll('.w-actions button'))
          .filter(b=>b.clientWidth && (b.scrollWidth>b.clientWidth+1 || b.scrollHeight>b.clientHeight+1)).map(b=>b.id)
      }));
      assert.equal(box.width,width);
      assert.equal(box.horizontal,0);
      assert.deepEqual(box.clipped,[]);
      if(width>=950) assert.equal(box.vertical,0,JSON.stringify({width,height,locale,step,box}));
      assert.equal(await preview.isVisible(),width>=950);
      assert.equal(await page.locator('#aiFrame').isVisible(),false);
      console.log('PASS',locale,step,JSON.stringify(box));
    }
    await at('language');
    assert.equal(await frame.locator('#welcomeWizard .brand-word').textContent(),'Rooted');
    assert.equal(await frame.locator('#welcomeWizard img').count(),0);
    assert.equal(await preview.evaluate(n=>n.inert && n.getAttribute('aria-hidden')==='true'),true);
    assert.equal(await preview.locator('input, button, a, iframe').count(),0);
    assert.equal(await frame.locator('.w-choice').first().evaluate(n=>getComputedStyle(n).transitionDuration),'0s');
    assert.equal(await frame.locator('input[name=locale]:checked').inputValue(),'en-US');
    const initial=await state();
    const english=frame.locator('input[value="en-US"]');
    await english.focus();
    await english.press('ArrowDown');
    assert.equal(await preview.getAttribute('lang'),'ru-RU');
    assert.equal(await preview.locator('[data-sample=tab]').textContent(),'Новая вкладка');
    assert.equal(await frame.locator('html').getAttribute('lang'),'en-US');
    assert.deepEqual(await state(),initial);
    if (locale==='en-US') {
      await frame.locator('input[value="ru-RU"]').press('ArrowUp');
      assert.equal(await preview.locator('[data-sample=tab]').textContent(),'New tab');
    }
    await frame.locator('#welcomeNext').press('Enter');
    await at('theme');
    assert.equal(await frame.locator('html').getAttribute('lang'),locale);
    assert.equal(await preview.getAttribute('lang'),locale);
    const committed=await state();
    assert.equal(committed[0],locale);
    const color=()=>preview.locator('.w-window').evaluate(n=>getComputedStyle(n).backgroundColor);
    const dark=await color();
    await frame.locator('input[value=light]').check();
    assert.equal(await frame.locator('html').getAttribute('data-theme'),'light');
    const light=await color();
    assert.notEqual(light,dark);
    await frame.locator('input[value=system]').check();
    assert.equal(await color(),light);
    await page.emulateMedia({colorScheme:'dark'});
    await frame.locator('html[data-theme=dark]').waitFor();
    assert.equal(await color(),dark);
    assert.deepEqual(await state(),committed);
    await frame.locator('#welcomeBack').click();
    await at('language');
    assert.equal(await frame.locator('input[name=locale]:checked').inputValue(),locale);
    await frame.locator('#welcomeNext').click();
    await at('theme');
    await frame.locator('input[value=light]').check();
    await frame.locator('#welcomeNext').click();
    await at('import');
    assert.equal((await state())[2],'light');
    assert.equal(await page.evaluate(()=>RootedPreview.getState().route),'welcome');
    assert.deepEqual(issues,[]);
    await page.close();
  }
} finally {await browser.close()}
