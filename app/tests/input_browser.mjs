// Generated pages in Chromium, mocked CEF and persistence. No live sites, Windows or real profiles.
import assert from 'node:assert/strict';
import {after, test} from 'node:test';
import {readFile} from 'node:fs/promises';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const browser=await chromium.launch();
after(()=>browser.close());

async function fixture(t,name,scale=1){
  const p=await browser.newPage({viewport:{width:1050,height:700},deviceScaleFactor:scale,reducedMotion:'reduce'});
  const errors=[];
  t.after(async()=>{await p.close();assert.deepEqual(errors,[]);});
  p.on('pageerror',e=>errors.push(e.message));
  p.setDefaultTimeout(5000);
  await p.route('**/*',async route=>{
    const url=new URL(route.request().url());
    if(url.hostname!=='ui.test'||!/^\/[\w.-]+$/.test(url.pathname))return route.abort();
    const body=await readFile(new URL('../ui'+url.pathname,import.meta.url)).catch(()=>null);
    if(!body)return route.fulfill({status:404,body:''});
    const contentType=url.pathname.endsWith('.js')?'text/javascript':url.pathname.endsWith('.css')?'text/css':'text/html';
    return route.fulfill({body,contentType});
  });
  if(name==='hotkeys')await p.addInitScript(()=>{window.__ROOTED_LOCALE__='ru-RU';});
  await p.addInitScript(()=>{
    window.calls=[];
    window.emit=detail=>dispatchEvent(new CustomEvent('rooted-native',{detail}));
    const bindings=JSON.parse(sessionStorage.bindings||'null')||[
      {id:'new_tab',action:'new_tab',label:'Новая вкладка',keys:'Ctrl+T',enabled:true},
      {id:'reload',action:'reload',label:'Обновить',keys:'Ctrl+R',enabled:true}
    ];
    window.cefQuery=q=>{
      const d=JSON.parse(q.request);calls.push(d);
      if(['hotkeysRebind','hotkeysAdd'].includes(d.cmd)){
        const target=d.cmd==='hotkeysRebind'?bindings.find(b=>b.id===d.action):null;
        if(bindings.some(b=>b!==target&&b.keys===d.keys)){
          q.onFailure(-2,'Комбинация уже используется');return;
        }
        if(target)target.keys=d.keys;
        else bindings.push({id:'custom-'+bindings.length,action:d.action,label:'Доп.',custom:true,enabled:true,keys:d.keys});
        sessionStorage.bindings=JSON.stringify(bindings);
      }
      const r={
        settingsData:{motion:'none',theme:'dark',accent:'mint'},
        omniboxSources:{engine:'ddg',online:false,history:Array.from({length:6},(_,n)=>({t:'Example '+n,u:'https://example'+n+'.test/'}))},
        omniboxPresent:{shown:true},
        hotkeysList:{bindings},hotkeysRebind:{bindings},hotkeysAdd:{bindings}
      }[d.cmd]||{};
      queueMicrotask(()=>q.onSuccess?.(JSON.stringify(r)));
      return 1;
    };
  });
  await p.goto('https://ui.test/'+name+'.html');
  return p;
}

const frames=p=>p.evaluate(()=>new Promise(done=>requestAnimationFrame(()=>requestAnimationFrame(()=>done()))));
const present=(p,data)=>p.evaluate(d=>emit({...d,type:'omniboxModel'}),data);
const model=(selected,change={})=>({model:7,query:'ex',selected,status:'local',online:false,
  rows:Array.from({length:5},(_,n)=>({title:'Example '+n,kind:'history',detail:''})),...change});
const selection=p=>p.locator('#suggestions [aria-selected=true]').evaluateAll(els=>els.map(el=>el.id));
const hovers=p=>p.evaluate(()=>calls.filter(d=>d.cmd==='omniboxHover').map(d=>d.index));
const hover=(p,i)=>p.hover('#visual-option-'+i);
async function moveWithin(p,i){
  const b=await p.locator('#visual-option-'+i).boundingBox();
  await p.mouse.move(b.x+20,b.y+b.height/2,{steps:5});
}

test('O2: keyboard wins until actual motion, one hover per change',async t=>{
  const p=await fixture(t,'omnibox-popup');
  await present(p,model(0));await frames(p);
  await hover(p,1);await hover(p,2);
  await present(p,model(2));await present(p,model(3));await frames(p);
  assert.deepEqual(await selection(p),['visual-option-3']);
  await moveWithin(p,2);
  assert.deepEqual(await selection(p),['visual-option-2']);
  assert.deepEqual(await hovers(p),[1,2,2]);
  for(const opts of [{},{button:'middle'},{modifiers:['Control']}]){
    await p.locator('#visual-option-2').click(opts);
  }
  assert.deepEqual(await p.evaluate(()=>calls.filter(c=>c.cmd==='omniboxChoose').map(c=>[c.index,c.newTab])),[[2,false],[2,true],[2,true]]);
});

test('O1: late and out-of-order replies never move highlight or scroll, including older payloads',async t=>{
  const p=await fixture(t,'omnibox-popup');
  for(const reverse of [false,true]){
    await present(p,model(0));await frames(p);
    await hover(p,1);await hover(p,2);
    for(const i of reverse?[2,1]:[1,2]){
      await present(p,model(i));await frames(p);
      assert.deepEqual(await selection(p),['visual-option-2']);
    }
    await p.evaluate(()=>emit({type:'omniboxHidden'}));
  }
  await p.setViewportSize({width:500,height:240});
  const rows=Array.from({length:10},(_,n)=>({title:'Example '+n,kind:'history'}));
  for(const delay of [0,16,80,250]){
    await present(p,model(0,{rows}));await frames(p);
    for(let i=1;i<10;i++)await hover(p,i);
    const changes=await p.evaluate(async ({delay,data})=>{
      const list=document.querySelector('#suggestions'),scroll=list.scrollTop;
      const mutated=[];
      const observer=new MutationObserver(ms=>mutated.push(...ms.map(m=>m.target.id)));
      observer.observe(list,{subtree:true,attributeFilter:['aria-selected']});
      await new Promise(r=>setTimeout(r,delay));
      for(const selected of [1,2,3,4,9,8,7,6,5]){
        emit({...data,selected,type:'omniboxModel'});
        await new Promise(requestAnimationFrame);
        if(list.scrollTop!==scroll)mutated.push('scroll');
      }
      observer.disconnect();
      return {scroll,mutated};
    },{delay,data:model(0,{rows})});
    assert.ok(changes.scroll>0);
    assert.deepEqual(changes.mutated,[]);
    assert.deepEqual(await selection(p),['visual-option-9']);
    await p.evaluate(()=>emit({type:'omniboxHidden'}));
  }
});

test('O1/O2: real controller ↔ popup; arrows, ARIA, Enter, Escape, IME and a new model',async t=>{
  const bar=await fixture(t,'index'),popup=await fixture(t,'omnibox-popup');
  const latest=()=>bar.evaluate(()=>calls.findLast(c=>c.cmd==='omniboxPresent'));
  const reflect=async i=>{
    const d=await popup.evaluate(()=>calls.findLast(c=>c.cmd==='omniboxHover'));
    assert.equal(d.index,i);
    await bar.evaluate(({model,index})=>RootedOmnibox.nativeEvent({type:'omniboxHover',model,index}),d);
    await bar.waitForFunction(i=>calls.findLast(c=>c.cmd==='omniboxPresent')?.selected===i,i);
    return latest();
  };
  await bar.fill('#omnibox','example');
  await bar.waitForFunction(()=>calls.findLast(c=>c.cmd==='omniboxPresent')?.rows.length>=5);
  const first=await latest();
  await present(popup,first);await frames(popup);
  await hover(popup,1);const a=await reflect(1);
  await hover(popup,2);const b=await reflect(2);
  assert.equal(a.model,b.model);
  for(const state of [a,b,a,first]){
    await present(popup,state);
    assert.deepEqual(await selection(popup),['visual-option-2']);
  }
  await bar.press('#omnibox','ArrowUp');await frames(bar);
  const up=await latest();
  assert.equal(up.selected,1);
  await present(popup,up);await present(popup,b);
  assert.deepEqual(await selection(popup),['visual-option-1']);
  await moveWithin(popup,2);
  const back=await reflect(2);await present(popup,back);
  assert.deepEqual(await hovers(popup),[1,2,2]);
  assert.equal(await bar.getAttribute('#omnibox','aria-activedescendant'),'omnibox-option-2');
  assert.equal(await bar.getAttribute('#omnibox-options [aria-selected=true]','id'),'omnibox-option-2');
  await bar.press('#omnibox','Enter');
  assert.deepEqual(await bar.evaluate(()=>calls.filter(d=>d.cmd==='navigate').map(d=>d.url)),[back.rows[2].url]);
  await popup.evaluate(()=>emit({type:'omniboxHidden'}));
  await present(popup,back);
  assert.deepEqual(await selection(popup),[]);
  await bar.fill('#omnibox','another query');await frames(bar);
  const next=await latest();assert.notEqual(next.model,first.model);
  await present(popup,next);await present(popup,back);
  assert.deepEqual(await selection(popup),['visual-option-0']);
  await bar.press('#omnibox','Escape');
  assert.equal(await bar.getAttribute('#omnibox','aria-expanded'),'false');
  await bar.evaluate(()=>{
    const field=document.getElementById('omnibox');
    field.dispatchEvent(new CompositionEvent('compositionstart'));
    field.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',isComposing:true,bubbles:true}));
  });
  assert.equal(await bar.evaluate(()=>calls.filter(c=>c.cmd==='navigate').length),1);
});

test('O1: 1→2→1, replaced rows, close/reopen, controller restart and delayed old frame',async t=>{
  const p=await fixture(t,'omnibox-popup');
  const send=(selected,frame,change={})=>present(p,model(selected,{cursor:{owner:1,key:0,frame},...change}));
  await send(0,1);await frames(p);
  for(const i of [1,2,1])await hover(p,i);
  for(const [i,frame] of [[1,2],[2,3],[1,4],[2,3]]){
    await send(i,frame);
    assert.deepEqual(await selection(p),['visual-option-1']);
  }
  await send(0,5,{rows:model(0).rows.slice(0,3)});
  assert.deepEqual(await selection(p),['visual-option-0']);
  await p.evaluate(()=>emit({type:'omniboxClosing',duration:100}));
  await send(2,6);
  assert.equal(await p.locator('#suggestion-card.folding').count(),1);
  await send(3,7,{model:8});
  assert.deepEqual(await selection(p),['visual-option-3']);
  await send(0,1,{model:1,cursor:{owner:2,key:0,frame:1}});
  await send(2,8,{model:8});
  assert.deepEqual(await selection(p),['visual-option-0']);
});

const add='#hotkeyAddCapture',rows='#hotkeyTable .hotkey-capture';
test('K1: one capture owner, blur/cancel/filter/re-render restore labels; conflict stays visible',async t=>{
  const p=await fixture(t,'hotkeys'),buttons=p.locator(rows);
  await p.click(add);await p.click('#hotkeySearch');await buttons.first().click();
  assert.equal(await p.locator('.recording').count(),1);
  assert.equal(await p.textContent(add),'Нажать комбинацию');
  await buttons.nth(1).click();
  assert.equal(await buttons.first().textContent(),'Ctrl+T');
  await p.keyboard.press('Escape');
  await p.click(add);await p.keyboard.press('Escape');
  assert.equal(await p.locator('.recording').count(),0);
  assert.equal(await p.evaluate(()=>calls.filter(d=>['hotkeysAdd','hotkeysRebind'].includes(d.cmd)).length),0);
  await p.click(add);
  await p.evaluate(()=>{
    const q=document.getElementById('hotkeySearch');q.value='вкладка';q.dispatchEvent(new Event('input'));
  });
  assert.equal(await buttons.count(),1);
  assert.equal(await p.textContent(add),'Нажать комбинацию');
  await buttons.first().click();await p.keyboard.press('Control+r');
  await p.locator('#hotkeyConflict').waitFor();
  assert.match(await p.textContent('#hotkeyConflict'),/уже используется/);
  assert.equal(await buttons.first().textContent(),'Ctrl+T');
  assert.equal(await p.locator('.recording').count(),0);
});

test('K2: distinct keypad/main keys, rebind and add, EN/RU events, reload simulated storage',async t=>{
  const p=await fixture(t,'hotkeys'),buttons=p.locator(rows);
  await buttons.first().click();await p.keyboard.press('Control+NumpadAdd');
  assert.equal(await p.evaluate(()=>calls.find(d=>d.cmd==='hotkeysRebind').keys),'Ctrl+NumpadPlus');
  const keys=['Ctrl+NumpadPlus','Ctrl+R'];
  for(const [code,key,location,shiftKey,want] of [
    ['NumpadSubtract','-',3,false,'Ctrl+NumpadMinus'],['Equal','+',0,true,'Ctrl+Shift+Plus'],
    ['Equal','=',0,false,'Ctrl+Plus'],['Minus','-',0,false,'Ctrl+Minus'],['KeyQ','й',0,false,'Ctrl+Q'],
    ['Digit3','№',0,true,'Ctrl+Shift+3']
  ]){
    await p.click(add);
    await p.dispatchEvent(add,'keydown',{code,key,location,ctrlKey:true,shiftKey});
    assert.equal(await p.evaluate(()=>calls.findLast(d=>d.cmd==='hotkeysAdd').keys),want);
    keys.push(want);
    assert.deepEqual(await buttons.allTextContents(),keys);
  }
  for(const [key,want] of [['-','Ctrl+NumpadMinus'],['+','Ctrl+NumpadPlus']]){
    const target=buttons.nth(keys.indexOf(want));
    await target.click();
    await target.dispatchEvent('keydown',{key,location:3,ctrlKey:true});
    assert.equal(await p.evaluate(()=>calls.findLast(d=>d.cmd==='hotkeysRebind').keys),want);
  }
  await p.reload();await buttons.first().waitFor();
  assert.deepEqual(await buttons.allTextContents(),keys);
  assert.equal(await p.isVisible('#hotkeyConflict'),false);
});

test('O1: UTF-8 query with a short row still fits the original native Present limit',async t=>{
  const bar=await fixture(t,'index');
  await bar.fill('#omnibox','? Ж');
  await bar.waitForFunction(()=>calls.findLast(c=>c.cmd==='omniboxPresent')?.query==='? Ж');
  const base=await bar.evaluate(()=>calls.findLast(c=>c.cmd==='omniboxPresent'));
  const {cursor,...old}=base;
  assert.ok(cursor);
  assert.equal(old.rows.length,1);
  old.rows[0].key='ai:Ж';
  const query='? Я'+' '.repeat(65520-Buffer.byteLength(JSON.stringify(old)));
  await bar.fill('#omnibox',query);
  await bar.waitForFunction(n=>calls.findLast(c=>c.cmd==='omniboxPresent')?.query.length===n,query.length);
  const size=await bar.evaluate(()=>new TextEncoder().encode(JSON.stringify(calls.findLast(c=>c.cmd==='omniboxPresent'))).length);
  assert.ok(size>65400&&size<=65536,'Present used '+size+' UTF-8 bytes');
});
