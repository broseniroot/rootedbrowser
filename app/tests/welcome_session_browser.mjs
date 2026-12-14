// Same generated welcome.html in both modes. This is an IPC fixture,
// not proof of the native Linux pilot or the Windows installer.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const html=readFileSync(new URL('../ui/welcome.html',import.meta.url),'utf8');
const browser=await chromium.launch({headless:true});
async function page({mode=true,preview=false,fail=false}={}){
  const p=await browser.newPage({viewport:{width:950,height:552},reducedMotion:'reduce'});
  p.setDefaultTimeout(6500);
  const errors=[];
  p.on('pageerror',e=>errors.push(e.message));
  await p.route('**/*',r=>r.request().url()==='https://ui.invalid/welcome.html'
    ? r.fulfill({contentType:'text/html; charset=utf-8',body:html}) : r.abort());
  await p.addInitScript(({mode,preview,fail})=>{
    window.calls=[];
    let locale='en-US',revision=0,theme='dark';
    const design=()=>({api:'rooted.design/v1',revision,appearance:{theme,accent:'mint'}});
    const reply=d=>{
      calls.push(d);
      switch(d.cmd){
      case 'designGet':return design();
      case 'welcomeStatus':return {locale,pending:true,sessionOnly:mode};
      case 'setSetting':locale=d.v;return {locale};
      case 'welcomeTheme':
        if(d.expectedRevision!==revision)throw Error('revision-conflict');
        revision++;theme=d.theme;
        return design();
      case 'welcomeDone':
        if(fail){fail=false;throw Error('busy')}
        return {done:true};
      case 'navigate':if(preview)return {};
      }
      throw Error('Unsupported in session');
    };
    if(preview)window.__ROOTED_PREVIEW_RPC__=async d=>reply(d);
    else window.cefQuery=q=>queueMicrotask(()=>{
      try{q.onSuccess(JSON.stringify(reply(JSON.parse(q.request))))}catch(e){q.onFailure(-1,e.message)}
    });
  },{mode,preview,fail});
  await p.goto('https://ui.invalid/welcome.html');
  await p.locator('#welcomeWizard[data-step=language]:not([aria-busy])').waitFor();
  return {p,errors};
}
const commands=p=>p.evaluate(()=>calls.filter(d=>['setSetting','welcomeTheme','welcomeDone','navigate'].includes(d.cmd)));
const at=async(p,step,total)=>{
  await p.locator('#welcomeWizard[data-step='+step+']:not([aria-busy])').waitFor();
  assert.equal(await p.locator('#welcomeProgress li').count(),total);
  assert.equal(await p.locator('#welcomeProgress [aria-current=step]').evaluate(n=>getComputedStyle(n,'::after').content),'" / '+total+'"');
  if(total===2)assert.equal(await p.locator('#welcomeImport,#welcomeSkip,#welcomeLater').count(),0);
};
try{
  for(const locale of ['en-US','ru-RU'])for(const theme of ['dark','light','system']){
    const {p,errors}=await page();
    assert.equal(await p.locator('meta[name=rooted-setup]').getAttribute('content'),'session-only-v1');
    await at(p,'language',2);
    assert.match(await p.locator('#welcomeHint').innerText(),/session/);
    await p.check('input[value="'+locale+'"]');
    await p.click('#welcomeNext');
    await at(p,'theme',2);
    assert.equal(await p.locator('html').getAttribute('lang'),locale);
    assert.equal(await p.locator('#welcomeNext').innerText(),locale==='ru-RU'?'Открыть новую вкладку':'Open a new tab');
    await p.check('input[value='+theme+']');
    await p.click('#welcomeNext');
    await p.waitForFunction(()=>calls.some(c=>c.cmd==='welcomeDone'));
    assert.deepEqual(await commands(p),[
      {cmd:'setSetting',k:'locale',v:locale},{cmd:'welcomeTheme',theme,expectedRevision:0},{cmd:'welcomeDone',action:'skip'}
    ]);
    assert.equal(await p.evaluate(()=>calls.some(c=>/^(import|setupHandoff|designSave|designPatch)/.test(c.cmd))),false);
    assert.equal(await p.evaluate(()=>localStorage.getItem('rooted.locale.v1')),null);
    assert.equal(await p.evaluate(()=>localStorage.getItem('rooted.design.cache.v1')),null);
    assert.deepEqual(errors,[]);
    console.log('PASS synthetic native session',locale,theme);
    await p.close();
  }
  for(const back of [false,true]){
    const {p,errors}=await page({preview:true,fail:true});
    await p.click('#welcomeNext');
    await p.check('input[value=light]');
    await p.click('#welcomeNext');
    await p.locator('#welcomeError').waitFor();
    await at(p,'theme',2);
    assert.equal((await commands(p)).some(x=>x.cmd==='navigate'),false);
    if(back){
      await p.click('#welcomeBack');
      await at(p,'language',2);
      await p.check('input[value="ru-RU"]');
      await p.click('#welcomeNext');
      await at(p,'theme',2);
    }
    assert.equal(await p.locator('input[name=theme]:checked').inputValue(),'light');
    await p.click('#welcomeNext');
    await p.waitForFunction(()=>calls.some(c=>c.cmd==='navigate'));
    const log=await commands(p);
    assert.deepEqual(log.filter(c=>c.cmd==='welcomeTheme').map(c=>c.expectedRevision),[0,1]);
    assert.deepEqual(log.filter(c=>c.cmd==='welcomeDone').map(c=>c.action),['skip','skip']);
    assert.deepEqual(log.at(-1),{cmd:'navigate',url:'rooted://app/newtab.html'});
    assert.equal(log.filter(c=>c.cmd==='setSetting').length,back?2:1);
    assert.deepEqual(errors,[]);
    console.log('PASS preview route and retry after completion failure, Back:',back);
    await p.close();
  }
  for(const mode of [false,'true']){
    const {p,errors}=await page({mode});
    await at(p,'language',3);
    await p.click('#welcomeNext');
    await p.click('#welcomeNext');
    await at(p,'import',3);
    assert.equal((await commands(p)).some(d=>d.cmd==='welcomeDone'),false);
    assert.deepEqual(errors,[]);
    console.log('PASS regular three-step flow for',JSON.stringify(mode));
    await p.close();
  }
}finally{await browser.close()}
