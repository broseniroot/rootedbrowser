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
async function fixture(popup,{delayed=false,manualIcons=false,saved=[],live=[start],removeResult={removed:true}}={}){
 const context=await browser.newContext({viewport:{width:popup?460:1100,height:760}});
 await context.route('**/*',async route=>{const file=new URL(route.request().url()).pathname.slice(1)||'downloads.html';try{let body=await fs.readFile(path.join(app,'ui',file));if(file.endsWith('.html'))body=Buffer.from(body.toString().replaceAll('rooted://app/downloads.js','/downloads.js'));await route.fulfill({body,contentType:file.endsWith('.js')?'text/javascript':file.endsWith('.css')?'text/css':'text/html'})}catch{await route.fulfill({status:404,body:''})}});
 await context.addInitScript(({delayed,manualIcons,saved,live,removeResult})=>{
  window.__ROOTED_LOCALE__='ru-RU';
  window.calls=[];window.downloadRequests=[];window.iconRequests=[];
  window.finishIcon=(index,tag='ok')=>{
   const q=iconRequests[index];
   if(tag==='error')q.onFailure(-1,'fixture');
   else q.onSuccess(JSON.stringify({icon:tag?'data:image/gif;base64,R0lGODlhAQABAIAAAP///wAAACH5BAEAAAAALAAAAAABAAEAAAICRAEAOw==#'+tag:''}));
  };window.snapshot={d:saved,live};
  window.cefQuery=q=>{const d=JSON.parse(q.request);calls.push(d);if(d.cmd==='downloadsList'&&delayed){downloadRequests.push(q);return}
   if(d.cmd==='downloadIcon'&&manualIcons){iconRequests.push(q);return}
   let result=d.cmd==='downloadsList'?snapshot:d.cmd==='downloadRemove'?removeResult:{};
   if(d.cmd==='settingsData')result={motion:'none',theme:'dark',accent:'mint'};
   queueMicrotask(()=>q.onSuccess?.(JSON.stringify(result)));
  };
 },{delayed,manualIcons,saved,live,removeResult});
 const page=await context.newPage(),errors=[];page.on('pageerror',e=>errors.push(e.message));await page.goto('https://downloads.test/'+(popup?'downloads-popup.html':'downloads.html'));
 await page.waitForFunction(()=>calls.some(d=>d.cmd==='downloadsList'));
 const emit=async d=>{await page.evaluate(d=>dispatchEvent(new CustomEvent('rooted-native',{detail:{type:'download',...d}})),d);await page.evaluate(()=>new Promise(r=>requestAnimationFrame(()=>requestAnimationFrame(r))))};
 return {page,errors,emit,close:()=>context.close()};
}
await test('Page: empty search, first download and clear under a filter',async()=>{
 const f=await fixture(false,{live:[]});
 try{
  const p=f.page,q=p.locator('#q'),empty=p.locator('#downloadsEmpty');
  const filter=async value=>{
   await q.fill(value);
   await p.evaluate(()=>new Promise(r=>requestAnimationFrame(()=>requestAnimationFrame(r))));
   return empty.textContent();
  };
  assert.equal(await empty.textContent(),'Загрузок пока нет');
  assert.equal(await filter('xxx'),'Ничего не найдено');
  assert.equal(await filter(''),'Загрузок пока нет');
  await f.emit({...start,state:'completed'});
  assert.equal(await empty.count(),0);
  assert.equal(await filter('xxx'),'Ничего не найдено');
  await q.fill('fixture');await p.waitForSelector('[data-download-id="1"]');
  await p.getByRole('button',{name:'Очистить завершённые',exact:true}).click();
  await p.getByRole('button',{name:'Очистить',exact:true}).click();
  assert.equal(await empty.textContent(),'Ничего не найдено');
  assert.deepEqual(await p.evaluate(()=>calls.filter(c=>c.cmd==='downloadsClear')),[{cmd:'downloadsClear',deleteFiles:false}]);
  assert.equal(await filter(''),'Загрузок пока нет');
  assert.deepEqual(f.errors,[]);
 }finally{await f.close()}
});
for(const popup of [false,true]){
 const prefix=popup?'Popup: ':'Page: ';
 await test(prefix+'a cold ZIP batch shares one request; progress, focus and cache survive',async()=>{
  const live=Array.from({length:30},(_,i)=>({...start,id:i+1,name:i+'.'+(i%2?'ZIP':'zip')}));
  const f=await fixture(popup,{manualIcons:true,live});try{
   const p=f.page;await p.waitForFunction(()=>document.querySelectorAll('progress').length===30);
   assert.equal(await p.evaluate(()=>iconRequests.length),1);
   const pause=p.locator('[data-download-id="1"] button[aria-label="Пауза"]');
   await pause.focus();await f.emit({...live[0],percent:61});
   assert.equal(await p.evaluate(()=>iconRequests.length),1);
   await p.evaluate(()=>finishIcon(0));
   assert.equal(await p.locator('.file img').count(),30);
   assert.equal(await pause.evaluate(b=>b===document.activeElement),true);
   await f.emit({...live[0],id:31,name:'warm.zip'});
   assert.equal(await p.locator('.file img').count(),31);
   assert.equal(await p.evaluate(()=>iconRequests.length),1);
   await pause.click();
   assert.equal(await p.evaluate(()=>calls.filter(d=>d.cmd==='downloadControl'&&d.action==='pause'&&d.id===1).length),1);
   assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
 });
 await test(prefix+'per-file icons are independent, including rename and late reply',async()=>{
  const live=['a.exe','b.exe','a.ICO','b.ico','a.lnk','b.lnk'].map((name,i)=>({id:i+1,name,path:'C:\\Test\\'+name,state:'completed'}));
  const f=await fixture(popup,{manualIcons:true,live});try{
   const p=f.page;await p.waitForSelector('[data-download-id]');
   assert.equal(await p.evaluate(()=>iconRequests.length),6);
   const row=p.locator('[data-download-id="1"]'),img=row.locator('.file img');
   await f.emit({...live[0],path:'C:\\New\\a.exe'});
   assert.equal(await p.evaluate(()=>iconRequests.length),7);
   await p.evaluate(()=>{finishIcon(6,'new');for(let i=0;i<6;i++)finishIcon(i,String(6-i))});
   assert.match(await img.getAttribute('src'),/#new$/);
   for(let id=2;id<=6;id++)assert.ok((await p.locator('[data-download-id="'+id+'"] .file img').getAttribute('src')).endsWith('#'+id));
   await f.emit({id:1,name:'a.txt',path:'C:\\New\\a.txt',state:'completed'});
   assert.equal(await img.count(),0);
   await p.evaluate(()=>finishIcon(7,'txt'));assert.match(await img.getAttribute('src'),/#txt$/);
   assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
 });
 await test(prefix+'a removed row ignores the reply without dropping its peers',async()=>{
  const live=[1,2].map(id=>({id,name:id+'.zip',state:'completed'}));
  const f=await fixture(popup,{manualIcons:true,live});try{
   const p=f.page;await p.waitForSelector('[data-download-id="2"]');
   await p.evaluate(()=>window.removedRow=document.querySelector('[data-download-id="2"]'));
   await p.locator('[data-download-id="2"] button[aria-label="Убрать"]').click();
   await p.waitForFunction(()=>!removedRow.isConnected);
   await p.evaluate(()=>finishIcon(0));assert.equal(await p.evaluate(()=>!!removedRow.querySelector('.file img')),false);
   assert.equal(await p.locator('[data-download-id="1"] .file img').count(),1);
   assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
 });
 await test(prefix+'failed and empty icon responses can retry without flooding the bridge',async()=>{
  const f=await fixture(popup,{manualIcons:true});try{
   const p=f.page;await p.waitForSelector('progress');
   await p.evaluate(()=>{window.iconClock=Date.now();Date.now=()=>iconClock});
   for(const [index,tag] of ['error',''].entries()){
    await p.evaluate(([i,t])=>finishIcon(i,t),[index,tag]);
    await f.emit(start);assert.equal(await p.evaluate(()=>iconRequests.length),index+1);
    await p.evaluate(()=>{iconClock+=2000});
    await f.emit(start);assert.equal(await p.evaluate(()=>iconRequests.length),index+2);
   }
   await p.evaluate(()=>finishIcon(2));assert.equal(await p.locator('.file img').count(),1);
   assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
 });
 await test(prefix+'the icon cache evicts its oldest entry past 256 keys',async()=>{
  const live=Array.from({length:257},(_,i)=>({id:i+1,name:i+'.ico',state:'progress'}));
  const f=await fixture(popup,{manualIcons:true,live});try{
   const p=f.page;await p.waitForSelector('progress');assert.equal(await p.evaluate(()=>iconRequests.length),257);
   await p.evaluate(()=>{for(let i=0;i<257;i++)finishIcon(i);snapshot.live=[]});
   await f.emit({});await p.waitForSelector('[data-empty]');
   await f.emit(live[0]);assert.equal(await p.evaluate(()=>iconRequests.length),257); // newest cached
   await f.emit(live.at(-1));assert.equal(await p.evaluate(()=>iconRequests.length),258);
   assert.equal(await p.evaluate(()=>calls.filter(c=>c.cmd==='downloadIcon').at(-1).id),257);
   await p.evaluate(()=>finishIcon(257));assert.equal(await p.locator('.file img').count(),2);
   assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
 });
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
 // DOWNLOADS-STALL-ANALYSIS: interrupted is not final, reasons, watchdog, removal by live registry.
 await test(prefix+'interrupted item shows the reason and «Повторить» resumes the same job',async()=>{
  const f=await fixture(popup,{live:[{...start,state:'interrupted',reason:'network',resumable:true,speed:0}]});try{
   const retry=f.page.getByRole('button',{name:'Повторить'});await retry.waitFor();
   assert.ok((await f.page.textContent('body')).includes('Прервано: проблема с сетью'));
   await retry.click();assert.ok((await f.page.evaluate(()=>calls)).some(d=>d.cmd==='downloadControl'&&d.id===1&&d.action==='retry'));
   await f.emit({...start,percent:40,received:400});
   assert.equal(await f.page.getByRole('button',{name:'Повторить'}).count(),0);assert.equal(await f.page.getByRole('button',{name:'Пауза',exact:true}).count(),1);
   assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
 });
 await test(prefix+'expired signed link offers no retry and can be removed',async()=>{
  const f=await fixture(popup,{live:[{...start,state:'interrupted',reason:'expired',resumable:false}]});try{
   const remove=f.page.getByRole('button',{name:'Убрать',exact:true});await remove.waitFor();
   assert.ok((await f.page.textContent('body')).includes('Ссылка истекла — скачайте заново'));assert.equal(await f.page.getByRole('button',{name:'Повторить'}).count(),0);
   await remove.click();await f.page.waitForFunction(()=>!document.querySelector('[data-download-id]'));assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
 });
 await test(prefix+'stored expired row with its address offers restart',async()=>{
  const f=await fixture(popup,{live:[],saved:[{id:7,name:'artifact.zip',path:'C:\\Downloads\\artifact.zip',at:1,status:'interrupted',reason:'expired',received:10,total:100,retry:true}]});try{
   const retry=f.page.getByRole('button',{name:'Повторить'});await retry.waitFor();
   const body=await f.page.textContent('body');assert.ok(body.includes('Ссылка истекла'));assert.ok(!body.includes('скачайте заново'));
   await retry.click();assert.ok((await f.page.evaluate(()=>calls)).some(d=>d.cmd==='downloadControl'&&d.id===7&&d.action==='retry'));
   await f.emit({...start,id:7,name:'artifact.zip',state:'start',percent:-1,received:0});
   assert.equal(await f.page.getByRole('button',{name:'Повторить'}).count(),0);assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
 });
 await test(prefix+'watchdog: silent transfer becomes «Нет ответа» with retry and cancel',async()=>{
  const f=await fixture(popup,{live:[{...start,updated:Date.now()-60000}]});try{
   await f.page.getByRole('button',{name:'Повторить'}).waitFor();
   assert.ok((await f.page.textContent('body')).includes('Нет ответа'));assert.equal(await f.page.getByRole('button',{name:'Отменить'}).count(),1);assert.equal(await f.page.getByRole('button',{name:'Пауза',exact:true}).count(),0);
   await f.emit({...start,received:300,updated:Date.now()});
   assert.equal(await f.page.getByRole('button',{name:'Повторить'}).count(),0);assert.equal(await f.page.getByRole('button',{name:'Пауза',exact:true}).count(),1);
   assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
 });
 await test(prefix+'stale stored row is removable; a live refusal is explained',async()=>{
  const f=await fixture(popup,{live:[],saved:[{...start,id:2,state:'progress'}]});try{
   await f.page.getByRole('button',{name:'Убрать',exact:true}).click();await f.page.waitForFunction(()=>!document.querySelector('[data-download-id]'));
  }finally{await f.close()}
  const g=await fixture(popup,{live:[],saved:[{...start,id:2,state:'interrupted',reason:'restart'}],removeResult:{removed:false,active:true}});try{
   assert.ok((await g.page.textContent('body')).includes('Прервано: браузер был закрыт'));
   await g.page.getByRole('button',{name:'Убрать',exact:true}).click();await g.page.waitForFunction(()=>document.body.textContent.includes('Активную загрузку нельзя убрать'));
   assert.equal(await g.page.locator('[data-download-id]').count(),1);
  }finally{await g.close()}
 });
}
await test('Close dialog lists downloads that the last window will cancel',async()=>{
 const context=await browser.newContext({viewport:{width:460,height:268}});
 await context.route('**/*',async route=>{try{await route.fulfill({body:await fs.readFile(path.join(app,'ui','confirm.html')),contentType:'text/html'})}catch{await route.fulfill({status:404,body:''})}});
 await context.addInitScript(()=>{window.cefQuery=q=>queueMicrotask(()=>q.onSuccess?.('{}'))});
 const page=await context.newPage(),errors=[];page.on('pageerror',e=>errors.push(e.message));
 try{
  await page.goto('https://downloads.test/confirm.html?count=1&downloads=2');
  assert.equal(await page.locator('#downloadsNote').isVisible(),true);assert.equal(await page.textContent('#downloads'),'2');
  await page.evaluate(()=>window.__rootedEvent(JSON.stringify({type:'confirmClose',count:3,downloads:0})));
  assert.equal(await page.locator('#downloadsNote').isVisible(),false);assert.equal(await page.textContent('#count'),'3');
  await page.goto('https://downloads.test/confirm.html?count=2');assert.equal(await page.locator('#downloadsNote').isVisible(),false);
  assert.deepEqual(errors,[]);
 }finally{await context.close()}
});
await browser.close();await fs.writeFile(path.join(output,'downloads-results.json'),JSON.stringify(results,null,2));console.log(`${results.filter(r=>r.ok).length}/${results.length} download UI checks passed; Windows/CEF transfer not executed.`);if(results.some(r=>!r.ok))process.exitCode=1;
