// Synthetic design snapshots only. Simulate native revision semantics.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const browser=await chromium.launch({headless:true});
const html=readFileSync(new URL('../ui/welcome.html',import.meta.url),'utf8');
try{
  const first={api:'rooted.design/v1',revision:11,appearance:{theme:'dark',accent:'lilac'},density:'compact',
    customCSS:'body.welcome-page { --custom-setup-test: first; }'};
  const p=await browser.newPage({viewport:{width:950,height:552},reducedMotion:'reduce'});
  p.setDefaultTimeout(6500);
  const issues=[];
  p.on('pageerror',e=>issues.push(e.message));
  await p.route('**/*',r=>r.request().url()==='https://ui.invalid/welcome.html'
    ? r.fulfill({contentType:'text/html; charset=utf-8',body:html.replace('<head>','<head><script type="application/json" id="rooted-design-boot">'+JSON.stringify(first)+'</script>')})
    : r.abort());
  await p.addInitScript(first=>{
    window.saved=first;window.calls=[];
    window.cefQuery=q=>{
      const d=JSON.parse(q.request);calls.push(d);
      const success=result=>queueMicrotask(()=>q.onSuccess(JSON.stringify(result)));
      switch(d.cmd){
      case 'welcomeStatus':return success({pending:true,locale:'en-US'});
      case 'setSetting':return success({locale:d.v});
      case 'welcomeTheme':
        if(d.expectedRevision!==saved.revision) return queueMicrotask(()=>q.onFailure(-2,'revision-conflict'));
        saved={...saved,revision:saved.revision+1,appearance:{...saved.appearance,theme:d.theme}};
        return success(saved);
      default:return success({});
      }
    };
  },first);
  const snapshot=()=>p.evaluate(()=>[RootedDesign.get().revision,RootedDesign.get().appearance.theme,
    RootedDesign.get().density,getComputedStyle(document.body).getPropertyValue('--custom-setup-test').trim(),
    saved.appearance.theme,RootedDesign.get().customCSS===saved.customCSS && RootedDesign.get().appearance.accent===saved.appearance.accent]);
  await p.goto('https://ui.invalid/welcome.html');
  await p.click('#welcomeNext');
  await p.check('input[value=light]');
  assert.deepEqual(await snapshot(),[11,'light','compact','first','dark',true]);
  await p.click('#welcomeBack');
  assert.deepEqual(await snapshot(),[11,'dark','compact','first','dark',true]);
  await p.click('#welcomeNext');
  await p.check('input[value=light]');
  await p.evaluate(()=>{
    saved={...saved,revision:12,appearance:{theme:'system',accent:'mint'},
      customCSS:'body.welcome-page { --custom-setup-test: remote; }'};
  });
  await p.click('#welcomeNext');
  await p.locator('#welcomeError').waitFor();
  assert.equal(await p.locator('#welcomeWizard').getAttribute('data-step'),'theme');
  assert.equal(await p.evaluate(()=>saved.revision),12);
  await p.evaluate(()=>dispatchEvent(new CustomEvent('rooted-native',{detail:{type:'settingsChanged',design:saved}})));
  assert.equal(await p.locator('input[name=theme]:checked').inputValue(),'system');
  assert.deepEqual(await snapshot(),[12,'system','compact','remote','system',true]);
  await p.check('input[value=light]');
  await p.click('#welcomeNext');
  await p.locator('#welcomeImport').waitFor();
  assert.deepEqual(await snapshot(),[13,'light','compact','remote','light',true]);
  assert.deepEqual(await p.evaluate(()=>calls.filter(x=>x.cmd==='welcomeTheme')),[
    {cmd:'welcomeTheme',theme:'light',expectedRevision:11},
    {cmd:'welcomeTheme',theme:'light',expectedRevision:12}
  ]);
  assert.deepEqual(issues,[]);
  console.log('PASS local rollback, stale revision blocked, remote customCSS and accent retained, retry saved theme only');
}finally{await browser.close()}
