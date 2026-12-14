// Generated settings and providers, with an inert local bridge and no profile.
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const ui=new URL('../ui/',import.meta.url);
const browser=await chromium.launch({headless:true});
const frame=p=>p.evaluate(()=>new Promise(done=>requestAnimationFrame(()=>requestAnimationFrame(()=>done()))));
async function switchLanguage(p){
  await p.evaluate(()=>RootedI18n.setLocale(RootedI18n.locale==='en-US'?'ru-RU':'en-US'));
  await frame(p); // account for a second render from translated option text
}
async function fixture(p,name,errors){
  await p.route('**/*',route=>{
    const u=new URL(route.request().url());
    if(u.protocol==='rooted:'&&u.pathname==='/current-logo.ico')return route.abort();
    if(u.origin!=='https://ui.invalid'||!/^\/[\w.-]+\.(html|js|css|woff2)$/.test(u.pathname)){
      errors.push('Unexpected resource: '+u.pathname);
      return route.abort();
    }
    return route.fulfill({path:fileURLToPath(new URL(u.pathname.slice(1),ui))});
  });
  await p.addInitScript(()=>{
    window.writes=[];
    window.cefQuery=q=>{
      const {cmd}=JSON.parse(q.request);
      const response={
        designGet:{api:'rooted.design/v1',revision:1,appearance:{theme:'dark',accent:'mint'}},
        settingsData:{locale:'en-US',motion:'none',theme:'dark'},
        aiConfigGet:{providers:[{id:'test',name:'Example',models:['Demo','Other']}]}
      }[cmd];
      if(cmd==='setSetting'||cmd.endsWith('Save'))writes.push(cmd);
      queueMicrotask(()=>q.onSuccess(JSON.stringify(response||{})));
      return 1;
    };
  });
  await p.goto('https://ui.invalid/'+name+'.html'+(name==='settings'?'#s-appearance':''));
  await p.evaluate(()=>document.fonts.ready);
  await frame(p);
}
async function check(p,name){
  const models=name==='providers';
  const card=p.locator('#modelList details').first();
  if(models){
    await card.locator('summary').focus();
    await p.keyboard.press('Enter');
    await card.locator('input[type=number]').first().fill('32768');
  }
  const radio=models?card.locator('[role=radio][aria-checked=true]'):p.locator('#theme ~ [role=radio][aria-checked=true]');
  const trigger=models?card.locator('.rooted-select-trigger'):p.locator('#uiScale + .rooted-select-trigger');
  const focused=async el=>assert.ok(await el.evaluate(n=>document.activeElement===n),'focus: '+el);
  const values=()=>p.evaluate(()=>[...document.querySelectorAll('#theme,#uiScale,.model-card select')].map(s=>[s.value,s.disabled]));
  const before=await values();
  await radio.focus();
  await switchLanguage(p);await focused(radio);
  await p.keyboard.press('Tab');await focused(trigger);
  await p.keyboard.press('Shift+Tab');await focused(radio);
  await switchLanguage(p);await focused(radio);
  await p.keyboard.press('Tab');await switchLanguage(p);await focused(trigger);

  async function open(){
    await trigger.evaluate(n=>n.scrollIntoView({block:'center',behavior:'instant'}));
    await frame(p);
    await trigger.focus();await p.keyboard.press('Enter');
    await p.locator('.rooted-select-pop.open').waitFor();
  }
  for(const search of models?[true,false]:[false]){
    await open();
    if(models&&!search)await p.keyboard.press('ArrowDown');
    await focused(p.locator(search?'.rooted-select-search':'.rooted-select-option:focus'));
    await switchLanguage(p);await focused(trigger);
    assert.equal(await trigger.getAttribute('aria-expanded'),'false');
    assert.equal(await p.locator('.rooted-select-pop.open').count(),0);
    await p.keyboard.press('Shift+Tab');await focused(radio);
  }
  // A list may still be open when another control or a dialog has taken focus.
  await p.evaluate(()=>{
    const draft=document.createElement('input'),dialog=document.createElement('dialog');
    draft.id='outsideDraft';draft.value='unsaved';
    dialog.innerHTML='<button id="dialogFocus">Cancel</button>';
    document.body.append(draft,dialog);
  });
  const draft=p.locator('#outsideDraft'),cancel=p.locator('#dialogFocus');
  await open();
  await draft.evaluate(n=>{n.focus({preventScroll:true});n.setSelectionRange(1,5)});
  assert.equal(await trigger.getAttribute('aria-expanded'),'true');
  await switchLanguage(p);await focused(draft);
  assert.deepEqual(await draft.evaluate(n=>[n.value,n.selectionStart,n.selectionEnd]),['unsaved',1,5]);
  await open();await cancel.evaluate(n=>n.closest('dialog').showModal());
  await switchLanguage(p);await focused(cancel);
  await cancel.evaluate(n=>n.closest('dialog').close());
  assert.deepEqual(await values(),before);
  if(models){
    assert.equal(await card.evaluate(d=>d.open),true);
    assert.equal(await card.locator('input[type=number]').first().inputValue(),'32768');
    assert.equal(await p.locator('#modelList details').last().evaluate(d=>d.open),false);
  }
  assert.deepEqual(await p.evaluate(()=>writes),[]);
}
async function inactiveFrame(p){
  // A language update in another document must not pull focus out of the draft.
  await p.evaluate(()=>{
    const frame=document.createElement('iframe');
    frame.id='otherPage';frame.src='/settings.html#s-appearance';
    document.body.append(frame);
  });
  const inside=p.frameLocator('#otherPage').locator('#theme ~ [role=radio][aria-checked=true]');
  await inside.evaluate(()=>document.fonts.ready);await frame(p);
  await inside.focus();
  assert.ok(await inside.evaluate(n=>document.hasFocus()&&document.activeElement===n));
  const draft=p.locator('#outsideDraft');
  await draft.focus();
  await inside.evaluate(()=>{
    if(document.hasFocus())throw Error('expected inactive document');
    RootedI18n.setLocale('ru-RU');
  });
  await frame(p);
  assert.ok(await draft.evaluate(n=>document.activeElement===n));
  assert.equal(await inside.evaluate(()=>document.hasFocus()),false);
}
async function identity(p){
  // Do not choose a lookalike by option value, text or index.
  const states=await p.evaluate(async()=>{
    const s=document.createElement('select');
    s.dataset.uiChoice='segment';s.append(new Option('Same','x'),new Option('Same','x'));
    document.body.append(s);RootedSelect.upgrade(s);
    const group=s.parentElement,first=s.options[0],radio=i=>group.querySelector('button[data-index="'+i+'"]');
    radio(0).focus();
    s.append(first);await Promise.resolve();
    const moved=document.activeElement===radio(1);
    const draft=document.getElementById('outsideDraft');
    radio(1).addEventListener('blur',()=>draft.focus(),{once:true});
    RootedSelect.refresh(s);
    const redirected=document.activeElement===draft;
    radio(1).focus();
    first.replaceWith(first.cloneNode(true));await Promise.resolve();
    const removed=!group.contains(document.activeElement);
    radio(0).focus();s.options[0].disabled=true;await Promise.resolve();
    return {moved,redirected,removed,disabled:radio(0).disabled&&!group.contains(document.activeElement)};
  });
  assert.deepEqual(states,{moved:true,redirected:true,removed:true,disabled:true});
}
try{
  for(const width of [460,930])for(const name of ['settings','providers']){
    const p=await browser.newPage({viewport:{width,height:720},offline:true,reducedMotion:'reduce',serviceWorkers:'block'});
    const errors=[];
    p.on('pageerror',e=>errors.push(e.message));p.setDefaultTimeout(5000);
    try{
      await fixture(p,name,errors);
      await check(p,name);
      if(name==='settings')await identity(p);
      if(name==='settings'&&width===930)await inactiveFrame(p);
      assert.deepEqual(errors,[]);
      console.log('PASS select focus',name,width);
    }finally{await p.close()}
  }
}finally{await browser.close()}
