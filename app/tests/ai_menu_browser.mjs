// Full delivered AI UI in Chromium. Native/model RPCs are deterministic mocks.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const app=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const output=process.env.ROOTED_TEST_OUTPUT||'/tmp/rooted-ai-menu';await fs.mkdir(output,{recursive:true});
const browser=await chromium.launch({headless:true,args:['--no-sandbox']});const results=[];
async function test(name,run){try{await run();results.push({name,ok:true});console.log('PASS',name)}catch(e){results.push({name,ok:false,error:e.stack});console.log('FAIL',name,e.message)}}
async function fixture({width=420,reduced=false,populated=false,russian=false}={}){
 const context=await browser.newContext({viewport:{width,height:800},reducedMotion:reduced?'reduce':'no-preference'});
 await context.route('**/*',async route=>{const filename=new URL(route.request().url()).pathname.slice(1);try{await route.fulfill({body:await fs.readFile(path.join(app,'ui',filename)),contentType:filename.endsWith('.js')?'text/javascript':filename.endsWith('.css')?'text/css':'text/html'})}catch{await route.fulfill({status:404,body:''})}});
 if(russian)await context.addInitScript(()=>{window.__ROOTED_LOCALE__='ru-RU';});
 await context.addInitScript(({populated})=>{
  window.calls=[];const reply=d=>{calls.push(d);if(d.cmd==='aiConfigGet')return {providers:populated?[{id:'one',name:'Provider One',kind:'openai',models:['small','large']},{id:'two',name:'Provider Two',kind:'openai',models:['vision']}]:[]};if(d.cmd==='aiChatList')return {chats:[]};if(d.cmd==='skillsList')return {skills:[]};if(d.cmd==='settingsData')return {motion:'macos',theme:'dark',accent:'mint'};return {}};
  window.__ROOTED_AI_TEST__=reply;window.cefQuery=q=>queueMicrotask(()=>q.onSuccess(JSON.stringify(reply(JSON.parse(q.request)))));
 },{populated});
 const page=await context.newPage(),errors=[];page.on('pageerror',e=>errors.push(e.message));await page.goto('https://ai.test/ai.html');await page.waitForFunction(()=>calls.some(c=>c.cmd==='aiReady'));
 return {page,errors,close:()=>context.close()};
}
await test('Only menu and close remain in header; five named actions fit narrow viewport',async()=>{
 const f=await fixture({width:320});try{
  assert.equal(await f.page.locator('.ai-head button:visible').count(),2);await f.page.locator('#aiMenuToggle').click();
  assert.equal(await f.page.locator('#aiMenu [role=menuitem]:visible').count(),5);
  const bounds=await f.page.locator('#aiMenu').boundingBox();assert.ok(bounds.x>=0&&bounds.x+bounds.width<=320);
  assert.equal(await f.page.locator('#configOpen .external-link').count(),1);assert.deepEqual(f.errors,[]);
  await f.page.waitForTimeout(180);await f.page.screenshot({path:path.join(output,'ai-menu-320.png')});
 }finally{await f.close()}
});
await test('Keyboard arrows/Home/End/Escape, inert closed menu and rapid reopen',async()=>{
 const f=await fixture();try{
  await f.page.locator('#aiMenuToggle').focus();await f.page.keyboard.press('ArrowDown');assert.equal(await f.page.evaluate(()=>document.activeElement.id),'newChat');
  await f.page.keyboard.press('End');assert.equal(await f.page.evaluate(()=>document.activeElement.id),'configOpen');await f.page.keyboard.press('ArrowDown');assert.equal(await f.page.evaluate(()=>document.activeElement.id),'newChat');await f.page.keyboard.press('Home');
  await f.page.keyboard.press('Escape');assert.equal(await f.page.evaluate(()=>document.activeElement.id),'aiMenuToggle');assert.equal(await f.page.locator('#aiMenu').evaluate(n=>n.inert),true);
  await f.page.evaluate(()=>{const b=document.getElementById('aiMenuToggle');for(let i=0;i<15;i++)b.click()});await f.page.waitForTimeout(260);
  assert.equal(await f.page.locator('#aiMenuToggle').getAttribute('aria-expanded'),'true');assert.equal(await f.page.locator('#aiMenu').evaluate(n=>n.inert),false);
  await f.page.locator('#prompt').click();assert.equal(await f.page.locator('#aiMenuToggle').getAttribute('aria-expanded'),'false');assert.deepEqual(f.errors,[]);
 }finally{await f.close()}
});
await test('All five actions retain original behavior and connections open the right page',async()=>{
 const f=await fixture({russian:true});try{
  const action=async id=>{await f.page.locator('#aiMenuToggle').click();await f.page.locator('#'+id).click()};
  await action('newChat');await f.page.waitForFunction(()=>document.getElementById('contextNote').textContent==='Новый диалог');
  await action('historyOpen');await f.page.locator('#chatDrawer').waitFor({state:'visible'});await f.page.locator('#historyClose').click();
  assert.equal(await f.page.locator('#modelOptions').count(),0,'duplicate model menu item removed');
  await action('chatDataOpen');await f.page.waitForFunction(()=>calls.some(c=>c.cmd==='aiChatsOpenFolder'));
  await action('agentOptions');assert.equal(await f.page.locator('#agentSettings').evaluate(n=>n.open),true);await f.page.locator('#agentSettingsClose').click();
  await action('configOpen');assert.ok(await f.page.evaluate(()=>calls.some(c=>c.cmd==='newTab'&&c.url==='rooted://app/providers.html')));
  assert.equal(await f.page.locator('#aiMenuToggle').getAttribute('aria-expanded'),'false');assert.deepEqual(f.errors,[]);
 }finally{await f.close()}
});
await test('Context ring is 12px but hit target remains 28px; reduced motion is honored',async()=>{
 const f=await fixture({reduced:true});try{
  const sizes=await f.page.locator('#contextMeter').evaluate(n=>{const ring=getComputedStyle(n,'::before');return {button:n.getBoundingClientRect().width,ring:parseFloat(ring.width)}});assert.equal(sizes.button,28);assert.equal(sizes.ring,12);
  await f.page.locator('#contextMeter').click();assert.equal(await f.page.locator('#contextMeter').getAttribute('aria-expanded'),'true');
  await f.page.locator('#aiMenuToggle').click();assert.equal(await f.page.locator('#aiMenu').evaluate(n=>getComputedStyle(n).transitionDuration),'0s');assert.deepEqual(f.errors,[]);
 }finally{await f.close()}
});
await test('Native close dismisses transient menus with no body shadow or extra animation',async()=>{
 const f=await fixture();try{
  await f.page.locator('#aiMenuToggle').click();await f.page.evaluate(()=>dispatchEvent(new CustomEvent('rooted-native',{detail:{type:'panelMotion',owner:'native',serial:4,show:false,active:true}})));
  assert.equal(await f.page.locator('#aiMenu').evaluate(n=>n.inert),true);assert.equal(await f.page.locator('body').evaluate(n=>getComputedStyle(n).boxShadow),'none');
  assert.equal(await f.page.locator('body').evaluate(n=>getComputedStyle(n).transform),'none');
  await f.page.evaluate(()=>dispatchEvent(new CustomEvent('rooted-native',{detail:{type:'panelMotion',owner:'native',serial:5,show:true,active:false}})));
  await f.page.locator('#closeAI').click();assert.ok(await f.page.evaluate(()=>calls.some(c=>c.cmd==='aiToggle')));assert.deepEqual(f.errors,[]);
 }finally{await f.close()}
});
await test('Composer access label stays visible at 320/420/600px; ring is exactly centered',async()=>{
 for(const width of [320,420,600]){
  const f=await fixture({width});try{
   const state=await f.page.evaluate(()=>{
    // Since r8948 the visible access control is the rooted-select trigger; the native #mode select is its value holder.
    const select=document.getElementById('mode').closest('.rooted-select').querySelector('.rooted-select-trigger'),r=select.getBoundingClientRect();
    const n=document.getElementById('contextMeter'),b=n.getBoundingClientRect(),ring=getComputedStyle(n,'::before');
    return {label:select.querySelector('.rooted-select-label').textContent.trim(),width:r.width,x:r.x,right:r.right,opacity:getComputedStyle(select).opacity,
      ringX:parseFloat(ring.left),ringY:parseFloat(ring.top),buttonW:n.clientWidth,buttonH:n.clientHeight,
      scroll:document.documentElement.scrollWidth,viewport:innerWidth};
   });
   assert.equal(state.label,'Full access');assert.ok(state.width>60,'access chip too narrow: '+state.width);assert.ok(state.x>=0&&state.right<=width);
   assert.equal(state.opacity,'1');assert.equal(state.ringX,state.buttonW/2);assert.equal(state.ringY,state.buttonH/2);
   assert.equal(state.scroll,state.viewport);assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
 }
});
await test('Status pill stop icon is centered in its button (pixel check)',async()=>{
 // r8955 owner screenshot: the square sat 4.5px above centre. Measure what is painted.
 for(const width of [320,420]){
  const f=await fixture({width});try{
   await f.page.evaluate(()=>{document.documentElement.dataset.motion='none';document.getElementById('activity').hidden=false;document.getElementById('activityText').textContent='Готовлю ответ';});
   await f.page.waitForTimeout(120);
   const shot=(await f.page.locator('#stop').screenshot()).toString('base64');
   const box=await f.page.evaluate(async b64=>{
    const img=new Image();img.src='data:image/png;base64,'+b64;await img.decode();
    const c=document.createElement('canvas');c.width=img.width;c.height=img.height;const x=c.getContext('2d');x.drawImage(img,0,0);
    const d=x.getImageData(0,0,c.width,c.height).data;let l=1e9,r=-1,t=1e9,b=-1;
    for(let y=0;y<c.height;y++)for(let i=0;i<c.width;i++){const k=(y*c.width+i)*4;if(d[k]+d[k+1]+d[k+2]>600){l=Math.min(l,i);r=Math.max(r,i);t=Math.min(t,y);b=Math.max(b,y);}}
    return {w:c.width,h:c.height,cx:(l+r)/2,cy:(t+b)/2,size:r-l+1};
   },shot);
   assert.ok(box.size>=6,'stop icon not painted');
   assert.ok(Math.abs(box.cx-(box.w-1)/2)<=1,`stop icon off-centre horizontally: ${JSON.stringify(box)}`);
   assert.ok(Math.abs(box.cy-(box.h-1)/2)<=1,`stop icon off-centre vertically: ${JSON.stringify(box)}`);
   assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
 }
});
await test('Populated model picker supports hover, keyboard, search and viewport changes',async()=>{
 const f=await fixture({width:420,populated:true});try{
  await f.page.locator('#modelChip').click();await f.page.locator('[data-provider="two"]').hover();
  await f.page.locator('.picker-model').getByText('vision',{exact:true}).click();
  assert.equal(await f.page.locator('#model').inputValue(),JSON.stringify(['two','vision']));
  await f.page.locator('#modelChip').click();await f.page.locator('.model-search').fill('large');
  assert.equal(await f.page.locator('.picker-model').count(),1);await f.page.locator('.picker-model').click();
  assert.equal(await f.page.locator('#model').inputValue(),JSON.stringify(['one','large']));
  await f.page.locator('#modelChip').click();await f.page.locator('.model-search').fill('');
  await f.page.locator('[data-provider="one"]').click();await f.page.keyboard.press('ArrowRight');
  assert.equal(await f.page.locator('.picker-auto:focus').count(),1);
  await f.page.keyboard.press('ArrowDown');
  assert.equal(await f.page.locator('.picker-model:focus .picker-model-name').textContent(),'small');
  for(const width of [320,600]){
   await f.page.setViewportSize({width,height:800});await f.page.waitForTimeout(80);
   const b=await f.page.locator('.model-popover').boundingBox();assert.ok(b.x>=0&&b.y>=0&&b.x+b.width<=width&&b.y+b.height<=800);
  }
  await f.page.screenshot({path:path.join(output,'ai-model-picker.png')});await f.page.keyboard.press('Escape');assert.deepEqual(f.errors,[]);
 }finally{await f.close()}
});
await browser.close();await fs.writeFile(path.join(output,'ai-menu-results.json'),JSON.stringify(results,null,2));console.log(`${results.filter(r=>r.ok).length}/${results.length} AI menu checks passed; native CEF animation not executed.`);if(results.some(r=>!r.ok))process.exitCode=1;
