// A native response can arrive between two mouse clicks. Never let
// the second click apply the following step, import or skip.
import assert from 'node:assert/strict';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const browser=await chromium.launch({headless:true});
try{
  for(const reducedMotion of ['no-preference','reduce']){
    for(const side of [.2,.75]){
      const p=await browser.newPage({viewport:{width:950,height:690},reducedMotion});
      p.setDefaultTimeout(8000);
      const url=new URL('../preview.html?page=welcome',import.meta.url).href;
      await p.route('**/*',r=>r.request().url()===url?r.continue():r.abort());
      await p.goto(url);
      const f=p.frameLocator('#contentFrame');
      const wizard=f.locator('#welcomeWizard');
      await f.locator('#welcomeNext').waitFor();
      const dbl=async fraction=>{
        const box=await f.locator('#welcomeNext').boundingBox();
        await p.mouse.dblclick(box.x+box.width*fraction,box.y+box.height*.5,{delay:12});
      };
      await dbl(.5);
      await f.locator('#welcomeWizard:not([aria-busy])').waitFor();
      assert.equal(await wizard.getAttribute('data-step'),'theme');
      await dbl(side);
      assert.equal(await p.evaluate(()=>RootedPreview.getState().route),'welcome');
      await f.locator('#welcomeWizard:not([aria-busy])').waitFor();
      assert.equal(await wizard.getAttribute('data-step'),'import');
      await f.locator('#welcomeBack').dblclick({delay:12});
      assert.equal(await wizard.getAttribute('data-step'),'theme');
      await p.close();
      console.log('PASS double click',reducedMotion,side);
    }
  }
}finally{await browser.close()}
