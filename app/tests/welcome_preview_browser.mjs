// Only the explicit initial setup route starts without the sample side panel.
import assert from 'node:assert/strict';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const browser=await chromium.launch({headless:true});
try{
  for(const route of ['welcome','newtab','settings','shields']){
    const page=await browser.newPage({viewport:{width:950,height:690},reducedMotion:'reduce'});
    page.setDefaultTimeout(6500);
    const errors=[],network=[];
    page.on('pageerror',e=>errors.push(e.message));
    const url=new URL('../preview.html?page='+route,import.meta.url).href;
    await page.route('**/*',r=>{
      if (r.request().url()===url) return r.continue();
      if (/^https?:/.test(r.request().url())) network.push(r.request().url());
      return r.abort();
    });
    await page.goto(url);
    const panel=page.locator('#aiFrame');
    assert.equal(await panel.isVisible(),route!=='welcome');
    if(route==='welcome'){
      await page.frameLocator('#contentFrame').locator('#welcomeNext').waitFor();
      assert.equal(await page.locator('#contentFrame').evaluate(n=>n.clientWidth),950);
      await page.evaluate(()=>RootedPreview.request({cmd:'aiToggle'}));
      assert.equal(await panel.isVisible(),true);
      await page.evaluate(()=>RootedPreview.request({cmd:'aiToggle'}));
      assert.equal(await panel.isVisible(),false);
    }
    if(route==='shields'){
      for(const [locale,name] of [['en-US','Shields'],['ru-RU','Блокировщик']]){
        await page.evaluate(locale=>RootedPreview.request({cmd:'setSetting',k:'locale',v:locale}),locale);
        assert.equal(await page.evaluate(()=>RootedPreview.getState().tabs[0].title),name);
      }
    }
    assert.deepEqual(errors,[]);
    assert.deepEqual(network,[]);
    console.log('PASS preview',route);
    await page.close();
  }
}finally{await browser.close()}
