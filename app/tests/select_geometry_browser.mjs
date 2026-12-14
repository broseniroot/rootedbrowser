// Expanded content can outgrow the trigger at the viewport edge, including in translated dialogs.
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const browser=await chromium.launch({headless:true});
try {
  const page=await browser.newPage({viewport:{width:460,height:560},reducedMotion:'reduce'});
  const errors=[];
  page.on('pageerror',error=>errors.push(error.message));
  page.setDefaultTimeout(5000);
  await page.route('**/*',route=>{
    const {origin,pathname}=new URL(route.request().url());
    if(origin!=='https://select.invalid')return route.abort();
    if(pathname==='/')return route.fulfill({contentType:'text/html',body:`<!doctype html>
      <link rel="stylesheet" href="app.css"><script defer src="common.js"></script>
      <style>
        #box {position:fixed;inset:0;margin:0;width:100%;height:100%;max-width:none;max-height:none;
              padding:0;border:0;overflow:visible;transform:translate(-12px,10px)}
        #host {position:fixed;right:18px;width:90px}
        #host .rooted-select-trigger {min-width:0!important}
        body:has(#host [aria-expanded=true]) .rooted-select-pop:before {
          content:"Access";display:block;min-width:216px;height:30px
        }
      </style><body><dialog id="box"></dialog><div id="host">
        <select aria-label="Access"><option>Ask</option><option>Read only</option></select>
      </div>`});
    if(!['/common.js','/app.css'].includes(pathname))return route.abort();
    return route.fulfill({path:fileURLToPath(new URL('../ui'+pathname,import.meta.url))});
  });
  await page.goto('https://select.invalid/');
  const trigger=page.locator('#host .rooted-select-trigger');
  for(const dialog of [false,true]){
    if(dialog)await page.evaluate(()=>{
      const box=document.getElementById('box');
      box.append(document.getElementById('host'));
      box.showModal();
    });
    for(const up of [true,false]){
      await page.locator('#host').evaluate((n,up)=>{n.style.top=up?'465px':'30px'},up);
      await trigger.press('Enter');
      const data=await trigger.evaluate(n=>{
        const pop=document.querySelector('.rooted-select-pop.open');
        const rect=pop.getBoundingClientRect(),anchor=n.getBoundingClientRect();
        return {dialog:!!pop.closest('dialog'),dir:pop.dataset.dir,width:rect.width,
          margin:innerWidth-rect.right,top:rect.top,bottom:rect.bottom,
          gap:pop.dataset.dir==='up'?anchor.top-rect.bottom:rect.top-anchor.bottom,
          focus:pop.contains(document.activeElement)};
      });
      console.log(data);
      assert.equal(data.dialog,dialog);
      assert.equal(data.dir,up?'up':'down');
      assert.ok(data.width>=216 && data.margin===8 && data.top>0 && data.bottom<560);
      assert.ok(data.gap>=5.5 && data.gap<=6.5);
      assert.ok(data.focus);
      await page.keyboard.press('Escape');
      assert.equal(await trigger.getAttribute('aria-expanded'),'false');
      assert.ok(await trigger.evaluate(n=>n===document.activeElement));
    }
  }
  assert.deepEqual(errors,[]);
} finally {await browser.close()}
