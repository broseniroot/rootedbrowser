// Real Chromium layout; native window movement and IPC are mocked, not certified.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const app=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const output=process.env.ROOTED_TEST_OUTPUT||'/tmp/rooted-ui-motion';await fs.mkdir(output,{recursive:true});
const browser=await chromium.launch({headless:true,args:['--no-sandbox'],ignoreDefaultArgs:['--hide-scrollbars']});
const results=[];
async function test(name,run){try{await run();results.push({name,ok:true});console.log('PASS',name)}catch(e){results.push({name,ok:false,error:e.stack});console.log('FAIL',name,e.message)}}
async function fixture(name,{tabsPosition='top',reduced=false,ai=false}={}){
  const context=await browser.newContext({viewport:{width:ai?420:980,height:ai?800:600},reducedMotion:reduced?'reduce':'no-preference'});
  await context.route('**/*',async route=>{
    const filename=new URL(route.request().url()).pathname.slice(1)||name;
    try{const body=ai&&filename==='ai-fixture.html'?Buffer.from(`<!doctype html><html><head><link rel="stylesheet" href="/app.css"><link rel="stylesheet" href="/ai.css"></head><body class="ai-shell"><div class="ai-head">AI</div><main id="conversation">${'<p>Long test conversation</p>'.repeat(100)}</main><div id="composer">Composer</div><script src="/common.js"></script></body></html>`):await fs.readFile(path.join(app,'ui',filename));await route.fulfill({body,contentType:filename.endsWith('.js')?'text/javascript':filename.endsWith('.css')?'text/css':'text/html'})}catch{await route.fulfill({status:404,body:''})}
  });
  await context.addInitScript(({tabsPosition})=>{
    window.calls=[];window.cefQuery=q=>{const d=JSON.parse(q.request);calls.push(d);let r={};
      if(d.cmd==='beginTabDrag')r={native:true};
      if(d.cmd==='settingsData')r={motion:'macos',theme:'dark',accent:'mint',showBar:'1'};
      if(d.cmd==='designGet')r={api:'rooted.design/v1',revision:1,appearance:{theme:'dark',accent:'mint'},layout:{tabsPosition},tokens:{accent:'#c7afff'}};
      queueMicrotask(()=>q.onSuccess?.(JSON.stringify(r)));
    };
  },{tabsPosition});
  const page=await context.newPage();const errors=[];page.on('pageerror',e=>errors.push(e.message));await page.goto('https://ui.test/'+name);await page.waitForFunction(()=>!!window.RootedUI);return {page,errors,close:()=>context.close()};
}
for(const tabsPosition of ['top','left','right'])await test(`Rapid open/close: ${tabsPosition} tabs stay scrollable without visible scrollbars`,async()=>{
  const f=await fixture('index.html',{tabsPosition});try{
    await f.page.waitForFunction(pos=>document.documentElement.dataset.rootedTabs===pos,tabsPosition);
    const observations=await f.page.evaluate(async()=>{
      const frame=()=>new Promise(requestAnimationFrame),rows=[];
      for(let i=0;i<42;i++){
        const count=i<24?i+2:44-i;
        window.__rootedEvent({type:'tabs',active:count,tabs:Array.from({length:count},(_,j)=>({id:j+1,title:'Test tab '+(j+1),url:'https://example.test/'+j})),bookmarks:[],showBar:true});await frame();await frame();
        const el=document.getElementById('tabs'),s=getComputedStyle(el),pseudo=getComputedStyle(el,'::-webkit-scrollbar');
        rows.push({scrollbar:s.scrollbarWidth,pseudo:pseudo.display,documentOverflow:getComputedStyle(document.documentElement).overflowX});
      }
      return rows;
    });
    assert.ok(observations.every(x=>x.scrollbar==='none'&&x.pseudo==='none'&&x.documentOverflow==='hidden'));
    await f.page.waitForTimeout(300);assert.equal(await f.page.locator('.tab-exit-ghost').count(),0);
    assert.deepEqual(f.errors,[]);await f.page.screenshot({path:path.join(output,`tabs-${tabsPosition}.png`)});
  }finally{await f.close()}
});
await test('Native AI events never start a second body/detail animation; stale completion is ignored',async()=>{
  const f=await fixture('ai-fixture.html',{ai:true});try{
    const result=await f.page.evaluate(async()=>{
      const emit=e=>window.dispatchEvent(new CustomEvent('rooted-native',{detail:{type:'panelMotion',owner:'native',...e}}));
      emit({serial:1,show:true,active:true});emit({serial:2,show:false,active:true});emit({serial:1,show:true,active:false});
      const closing=document.body.classList.contains('panel-closing');
      emit({serial:3,show:true,active:true});emit({serial:2,show:false,active:false});
      const opening=document.body.classList.contains('panel-opening');
      emit({serial:3,show:true,active:false});emit({serial:3,show:true,active:true});
      const content=document.getElementById('conversation');content.scrollTop=100;
      return {closing,opening,moving:document.body.classList.contains('panel-moving'),animations:document.body.getAnimations({subtree:true}).length,transform:getComputedStyle(document.body).transform,opacity:getComputedStyle(document.body).opacity,scrollbar:getComputedStyle(content).scrollbarWidth,scrollTop:content.scrollTop};
    });
    assert.equal(result.closing,true);assert.equal(result.opening,true);assert.equal(result.moving,false);assert.equal(result.animations,0);assert.equal(result.transform,'none');assert.equal(result.opacity,'1');assert.equal(result.scrollbar,'none');assert.equal(result.scrollTop,100);assert.deepEqual(f.errors,[]);
    await f.page.screenshot({path:path.join(output,'ai-single-surface.png')});
  }finally{await f.close()}
});
for(const tabsPosition of ['top','left','right'])for(const reduced of [false,true])await test(`40% overlap, hysteresis and reverse: ${tabsPosition}, reduced=${reduced}`,async()=>{
  const f=await fixture('index.html',{tabsPosition,reduced});try{
    await f.page.waitForFunction(pos=>document.documentElement.dataset.rootedTabs===pos,tabsPosition);
    await f.page.evaluate(()=>window.__rootedEvent({type:'tabs',active:1,tabs:Array.from({length:4},(_,j)=>({id:j+1,title:'Tab '+(j+1),url:'https://example.test/'+j})),bookmarks:[],showBar:false}));
    await f.page.waitForTimeout(220);
    assert.equal(await f.page.evaluate(()=>getComputedStyle(document.getElementById('tabstrip'),'::before').display),'none');
    const rects=await f.page.locator('#tabs .tab').evaluateAll(nodes=>nodes.map(n=>{const r=n.getBoundingClientRect();return {x:r.x,y:r.y,width:r.width,height:r.height}}));
    const vertical=tabsPosition!=='top',r=rects[0],next=rects[1];
    const x=r.x+Math.min(24,r.width/2),y=r.y+r.height/2;
    await f.page.mouse.move(x,y);await f.page.mouse.down();await f.page.mouse.move(x+(vertical?0:6),y+(vertical?6:0));
    await f.page.waitForFunction(()=>window.calls.some(x=>x.cmd==='beginTabDrag'));
    const ids=()=>f.page.locator('#tabs .tab').evaluateAll(nodes=>nodes.map(n=>+n.dataset.id));
    const move=async fraction=>{
      const p=vertical?{x,y:next.y+fraction*next.height-r.height+(y-r.y)}:{x:next.x+fraction*next.width-r.width+(x-r.x),y};
      await f.page.evaluate(async p=>{window.__rootedEvent({type:'tabDragMove',id:1,...p});for(let i=0;i<4;i++)await new Promise(requestAnimationFrame)},p);
    };
    await move(.39);assert.deepEqual(await ids(),[1,2,3,4]);
    await move(.41);assert.deepEqual(await ids(),[2,1,3,4]);
    await move(.40);await f.page.waitForTimeout(220);assert.deepEqual(await ids(),[2,1,3,4],'No oscillation on stationary/jittering pointer');
    await move(.05);assert.deepEqual(await ids(),[1,2,3,4],'Deliberate reverse restores order');
    await move(2.6);assert.deepEqual(await ids(),[2,3,4,1],'Fast motion skips several slots');
    await f.page.evaluate(()=>window.__rootedEvent({type:'tabDragEnd',id:1}));await f.page.mouse.up();await f.page.waitForTimeout(240);
    assert.deepEqual(await f.page.evaluate(()=>window.calls.filter(x=>x.cmd==='reorderTabs').at(-1).order),[2,3,4,1]);assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
});
await browser.close();await fs.writeFile(path.join(output,'ui-motion-results.json'),JSON.stringify(results,null,2));
console.log(`${results.filter(x=>x.ok).length}/${results.length} Chromium UI checks passed; Win32 movement not executed.`);if(results.some(x=>!x.ok))process.exitCode=1;
