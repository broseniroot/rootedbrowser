// Chromium UI with mocked CEF download callbacks, no external downloads.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const app=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const output=process.env.ROOTED_TEST_OUTPUT||'/tmp/rooted-download-tests';await fs.mkdir(output,{recursive:true});
const browser=await chromium.launch({headless:true,args:['--no-sandbox']});const results=[];
async function test(name,run){try{await run();results.push({name,ok:true});console.log('PASS',name)}catch(e){results.push({name,ok:false,error:e.stack});console.log('FAIL',name,e.message)}}
const start={id:1,name:'fixture.zip',path:'C:\\Downloads\\fixture.zip',state:'progress',percent:20,received:200,total:1000,speed:100,remaining:8};
async function fixture(popup,{delayed=false,saved=[],live=[start]}={}){
 const context=await browser.newContext({viewport:{width:popup?460:1100,height:760}});
 await context.route('**/*',async route=>{const file=new URL(route.request().url()).pathname.slice(1)||'downloads.html';try{let body=await fs.readFile(path.join(app,'ui',file));if(file.endsWith('.html'))body=Buffer.from(body.toString().replaceAll('rooted://app/downloads.js','/downloads.js'));await route.fulfill({body,contentType:file.endsWith('.js')?'text/javascript':file.endsWith('.css')?'text/css':'text/html'})}catch{await route.fulfill({status:404,body:''})}});
 await context.addInitScript(({delayed,saved,live})=>{
  window.calls=[];window.downloadRequests=[];window.snapshot={d:saved,live};
  window.cefQuery=q=>{const d=JSON.parse(q.request);calls.push(d);if(d.cmd==='downloadsList'&&delayed){downloadRequests.push(q);return}
   let result=d.cmd==='downloadsList'?snapshot:d.cmd==='downloadRemove'?{removed:true}:{};
   if(d.cmd==='settingsData')result={motion:'none',theme:'dark',accent:'mint'};
   queueMicrotask(()=>q.onSuccess?.(JSON.stringify(result)));
  };
 },{delayed,saved,live});
 const page=await context.newPage(),errors=[];page.on('pageerror',e=>errors.push(e.message));await page.goto('https://downloads.test/'+(popup?'downloads-popup.html':'downloads.html'));
 await page.waitForFunction(()=>calls.some(d=>d.cmd==='downloadsList'));
 const emit=async d=>{await page.evaluate(d=>dispatchEvent(new CustomEvent('rooted-native',{detail:{type:'download',...d}})),d);await page.evaluate(()=>new Promise(r=>requestAnimationFrame(()=>requestAnimationFrame(r))))};
 return {page,errors,emit,close:()=>context.close()};
}
for(const popup of [false,true]){
 const prefix=popup?'Popup: ':'Page: ';
 await test(prefix+'progress retains button identity, focus and working pause',async()=>{
  const f=await fixture(popup);try{
   const pause=f.page.getByRole('button',{name:'Пауза',exact:true});await pause.waitFor();await pause.focus();await f.page.evaluate(()=>window.originalPause=[...document.querySelectorAll('button')].find(b=>(b.getAttribute('aria-label')||b.textContent)==='Пауза'));
   for(let i=21;i<=35;i++)await f.emit({...start,percent:i,received:i*10});
   assert.equal(await f.page.evaluate(()=>originalPause.isConnected&&document.activeElement===originalPause),true);
   assert.equal(await f.page.locator('progress').getAttribute('value'),'35');
   await pause.click();assert.ok((await f.page.evaluate(()=>calls)).some(d=>d.cmd==='downloadControl'&&d.id===1&&d.action==='pause'));
   await f.emit({...start,state:'paused',speed:900,remaining:1});assert.equal(await f.page.getByRole('button',{name:'Продолжить'}).count(),1);assert.equal(await f.page.getByRole('button',{name:'Убрать',exact:true}).count(),0);
   await f.page.getByRole('button',{name:'Продолжить'}).click();assert.ok((await f.page.evaluate(()=>calls)).some(d=>d.action==='resume'));
   assert.deepEqual(f.errors,[]);await f.page.screenshot({path:path.join(output,`downloads-${popup?'popup':'page'}.png`)});
  }finally{await f.close()}
 });
 await test(prefix+'unknown size is indeterminate; terminal event updates immediately',async()=>{
  const f=await fixture(popup,{live:[{...start,total:0,percent:-1}]});try{await f.page.waitForSelector('progress');assert.equal(await f.page.locator('progress').getAttribute('value'),null);
   await f.emit({...start,state:'completed',received:1000,percent:100,speed:900});assert.equal(await f.page.getByRole('button',{name:'Открыть',exact:true}).count(),1);assert.equal(await f.page.locator('progress:visible').count(),0);
   await f.page.getByRole('button',{name:'Убрать',exact:true}).click();await f.page.waitForFunction(()=>!document.querySelector('[data-download-id]'));assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
 });
 await test(prefix+'late snapshot cannot roll back a newer progress event',async()=>{
  const f=await fixture(popup,{delayed:true});try{await f.emit({...start,percent:80,received:800});await f.page.evaluate(s=>downloadRequests[0].onSuccess(JSON.stringify({d:[],live:[s]})),start);await f.page.waitForSelector('progress');assert.equal(await f.page.locator('progress').getAttribute('value'),'80')}finally{await f.close()}
 });
 await test(prefix+'stored active records become interrupted; file paths do not erase distinct jobs',async()=>{
  const f=await fixture(popup,{saved:[{...start,id:2,state:'paused'},{...start,id:3,state:'completed'}]});try{await f.page.waitForFunction(()=>document.querySelectorAll('[data-download-id]').length===3);assert.equal(await f.page.getByRole('button',{name:'Продолжить'}).count(),0);assert.ok((await f.page.textContent('body')).includes('Прервано'));assert.deepEqual(f.errors,[])}finally{await f.close()}
 });
 await test(prefix+'refresh-only event never creates a phantom download',async()=>{
  const f=await fixture(popup,{live:[]});try{await f.emit({});assert.equal(await f.page.locator('[data-download-id]').count(),0);assert.deepEqual(f.errors,[])}finally{await f.close()}
 });
}
await browser.close();await fs.writeFile(path.join(output,'downloads-results.json'),JSON.stringify(results,null,2));console.log(`${results.filter(r=>r.ok).length}/${results.length} download UI checks passed; Windows/CEF transfer not executed.`);if(results.some(r=>!r.ok))process.exitCode=1;
