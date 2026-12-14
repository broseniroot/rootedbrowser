// Full generated production UI + parser/runtime, with deterministic native IPC only.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const app=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const output=process.env.ROOTED_TEST_OUTPUT||'/tmp/rooted-ai-recovery';await fs.mkdir(output,{recursive:true});
const browser=await chromium.launch({headless:true,args:['--no-sandbox']});const results=[];
async function test(name,fn){try{await fn();results.push({name,ok:true});console.log('PASS',name)}catch(e){results.push({name,ok:false,error:e.stack});console.log('FAIL',name,e.message)}}
async function fixture({withTool=false,toolName="openTab",toolsEnabled=true}={}){
 const context=await browser.newContext({viewport:{width:480,height:850}});
 await context.route('**/*',async route=>{try{const f=new URL(route.request().url()).pathname.slice(1);await route.fulfill({body:await fs.readFile(path.join(app,'ui',f)),contentType:f.endsWith('.js')?'text/javascript':f.endsWith('.css')?'text/css':'text/html'})}catch{await route.fulfill({status:404,body:''})}});
 await context.addInitScript(({withTool,toolName,toolsEnabled})=>{
  window.__ROOTED_LOCALE__='ru-RU';
  window.calls=[];window.saves=[];let revision=1,count=0;
  window.__ROOTED_AI_TEST__=async d=>{
   calls.push(structuredClone(d));
   if(d.cmd==='aiConfigGet')return {revision:1,providers:[{id:'p',name:'Old',kind:'openai',baseURL:'https://old.invalid',models:['first','second'],modelOptions:Object.fromEntries(['first','second'].map(id=>[id,{_manual:true,tools:toolsEnabled}])),enabled:true},{id:'q',name:'New',kind:'openai',baseURL:'https://new.invalid',models:['third'],modelOptions:{third:{_manual:true,tools:toolsEnabled}},enabled:true}],fallback:{providerId:'q',model:'third'}};
   if(d.cmd==='settingsData')return {theme:'dark',motion:'macos'};
   if(d.cmd==='aiChatList')return {chats:[]};if(d.cmd==='skillsList')return {skills:[]};
   if(d.cmd==='aiChatPut'){saves.push(structuredClone(d.document));return {revision:++revision}}
   if(d.cmd==='aiTool'&&d.op==='tabs')return {active:null,tabs:[]};
   if(d.cmd==='aiTool'&&d.op==='openTab')return {tabId:7,opened:true};
   if(d.cmd==='aiTool'&&d.op==='telegramSendFile')return {ok:true,delivery:'confirmed',messageId:23,name:'backup.zip',bytes:123,kind:'document'};
   if(d.cmd==='aiRequest'){
    const n=++count;
    setTimeout(()=>{
     if(n===(withTool?2:1)){window.__rootedEvent({type:'aiError',requestId:d.requestId,data:{message:'HTTP 400 — credit insufficient balance: balance=0 required=16508',status:400}});return}
     const tool=withTool&&n===1;
     const answer={choices:[{message:tool?{role:'assistant',content:null,tool_calls:[{id:'once-only',type:'function',function:{name:toolName,arguments:toolName==='telegramSendFile'?'{"kind":"document","caption":"Requested backup"}':'{"url":"https://example.com","background":true}'}}]}:{role:'assistant',content:'Fresh request succeeded'},finish_reason:tool?'tool_calls':'stop'}],usage:{prompt_tokens:10,completion_tokens:6}};
     window.__rootedEvent({type:'aiChunk',requestId:d.requestId,data:btoa(JSON.stringify(answer))});
     window.__rootedEvent({type:'aiDone',requestId:d.requestId});
    },15);return {};
   }
   return {};
  };
  window.cefQuery=q=>Promise.resolve(window.__ROOTED_AI_TEST__(JSON.parse(q.request))).then(x=>q.onSuccess(JSON.stringify(x)));
 },{withTool,toolName,toolsEnabled});
 const page=await context.newPage(),errors=[];page.setDefaultTimeout(7000);page.on('pageerror',e=>errors.push(e.message));await page.goto('https://ai.test/ai.html');await page.waitForFunction(()=>calls.some(c=>c.cmd==='aiReady'));
 await page.selectOption('#model',JSON.stringify(['p','first']),{force:true});await page.fill('#prompt','Please continue the task');await page.click('#send');await page.locator('#recovery').waitFor({state:'visible'});
 return {page,errors,close:()=>context.close()};
}
for(const [name,selection] of [['same provider, another model',['p','second']],['another provider',['q','third']]])await test('HTTP 400 + '+name+' sends a fresh request to the selected model',async()=>{
 const f=await fixture();try{
  await f.page.waitForTimeout(250);assert.equal(await f.page.evaluate(()=>calls.filter(c=>c.cmd==='aiRequest').length),1);
  await f.page.selectOption('#model',JSON.stringify(selection),{force:true});assert.equal(await f.page.evaluate(()=>calls.filter(c=>c.cmd==='aiRequest').length),1,'selection alone must not send');
  await f.page.click('#retryModel');await f.page.waitForFunction(()=>calls.filter(c=>c.cmd==='aiRequest').length===2&&document.querySelector('#activity').hidden);
  const requests=await f.page.evaluate(()=>calls.filter(c=>c.cmd==='aiRequest'));assert.notEqual(requests[0].requestId,requests[1].requestId);assert.equal(requests[1].providerId,selection[0]);assert.equal(requests[1].body.model,selection[1]);
  assert.ok(!JSON.stringify(requests[1].body.messages).includes('credit insufficient'));assert.equal(await f.page.locator('#recovery').isVisible(),false);
  const saved=await f.page.evaluate(()=>saves.at(-1));assert.equal(saved.messages.filter(m=>m.role==='user').length,1);assert.ok(saved.messages.some(m=>m.text==='Fresh request succeeded'));
  await f.page.evaluate(id=>window.__rootedEvent({type:'aiError',requestId:id,data:'HTTP 400 old late event'}),requests[0].requestId);
  assert.equal(await f.page.locator('#recovery').isVisible(),false);assert.deepEqual(f.errors,[]);
 }finally{await f.close()}
});
await test('Recovery retains completed side-effect tool result without executing it twice',async()=>{
 const f=await fixture({withTool:true});try{
  assert.equal(await f.page.evaluate(()=>calls.filter(c=>c.cmd==='aiTool'&&c.op==='openTab').length),1);
  await f.page.selectOption('#model',JSON.stringify(['q','third']),{force:true});await f.page.click('#retryModel');
  await f.page.waitForFunction(()=>calls.filter(c=>c.cmd==='aiRequest').length===3&&document.querySelector('#activity').hidden);
  assert.equal(await f.page.evaluate(()=>calls.filter(c=>c.cmd==='aiTool'&&c.op==='openTab').length),1);
  const request=await f.page.evaluate(()=>calls.filter(c=>c.cmd==='aiRequest').at(-1));assert.equal(request.providerId,'q');
  assert.ok(request.body.messages.some(m=>m.role==='tool'&&m.tool_call_id==='once-only'&&m.content.includes('opened')));
  assert.equal(await f.page.locator('#recovery').isVisible(),false);assert.deepEqual(f.errors,[]);
 }finally{await f.close()}
});
await test('Error objects normalize HTTP status; billing errors do not auto-retry even as 429',async()=>{
 const f=await fixture();try{
  const values=await f.page.evaluate(async()=>{
   const R=RootedAIRuntime;let attempts=0,waits=0;
   try{await R.retry(()=>{attempts++;throw new Error('HTTP 400 — credit insufficient balance')},{wait:async()=>{waits++}})}catch{}
   return {status:R.error(new Error('HTTP 400 bad request')).status,billing:R.retryable(R.error({status:429,code:'insufficient_quota',message:'quota'})),network:R.retryable(R.error({status:503,message:'unavailable'})),attempts,waits};
  });assert.deepEqual(values,{status:400,billing:false,network:true,attempts:1,waits:0});
 }finally{await f.close()}
});
await test('Telegram media tool dispatches through AI once and receipt survives recovery',async()=>{
 const f=await fixture({withTool:true,toolName:'telegramSendFile'});try{
  const sent=await f.page.evaluate(()=>calls.filter(c=>c.cmd==='aiTool'&&c.op==='telegramSendFile'));
  assert.equal(sent.length,1);assert.equal(sent[0].args.kind,'document');
  const request=await f.page.evaluate(()=>calls.filter(c=>c.cmd==='aiRequest').at(-1));
  assert.ok(request.body.tools.some(t=>t.function.name==='telegramSendFile'));
  await f.page.click('#retryModel');await f.page.waitForFunction(()=>calls.filter(c=>c.cmd==='aiRequest').length===3&&document.querySelector('#activity').hidden);
  assert.equal(await f.page.evaluate(()=>calls.filter(c=>c.cmd==='aiTool'&&c.op==='telegramSendFile').length),1);
  const after=await f.page.evaluate(()=>calls.filter(c=>c.cmd==='aiRequest').at(-1));
  assert.ok(after.body.messages.some(m=>m.role==='tool'&&m.content.includes('confirmed')&&m.content.includes('backup.zip')));assert.deepEqual(f.errors,[]);
 }finally{await f.close()}
});
await test('Unadvertised side-effect tool is rejected before native dispatch and recovery keeps the error',async()=>{
 const f=await fixture({withTool:true,toolName:'telegramSendFile',toolsEnabled:false});try{
  const calls=await f.page.evaluate(()=>window.calls);
  assert.equal(calls.filter(c=>c.cmd==='aiTool'&&c.op==='telegramSendFile').length,0);
  assert.equal(calls.filter(c=>c.cmd==='aiRequest')[0].body.tools,undefined);
  await f.page.click('#retryModel');
  await f.page.waitForFunction(()=>calls.filter(c=>c.cmd==='aiRequest').length===3&&document.querySelector('#activity').hidden);
  const latest=await f.page.evaluate(()=>calls.filter(c=>c.cmd==='aiRequest').at(-1));
  assert.ok(latest.body.messages.some(m=>m.role==='tool'&&m.content.includes('Инструмент недоступен')));
  assert.equal(await f.page.evaluate(()=>calls.filter(c=>c.cmd==='aiTool'&&c.op==='telegramSendFile').length),0);
  assert.deepEqual(f.errors,[]);
 }finally{await f.close()}
});
await browser.close();await fs.writeFile(path.join(output,'results.json'),JSON.stringify(results,null,2));console.log(`${results.filter(x=>x.ok).length}/${results.length} recovery checks passed; no real provider contacted.`);if(results.some(x=>!x.ok))process.exitCode=1;
