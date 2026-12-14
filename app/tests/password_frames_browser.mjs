// Real Chromium frame DOM/focus/navigation; private callback exposed ONLY by this
// test harness. Not a CEF/Windows IPC, certificate or native popup integration test.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const app=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const agent=await fs.readFile(path.join(app,'ui-source/password-page-agent.js'),'utf8');
const output=process.env.ROOTED_TEST_OUTPUT||'/tmp/rooted-frame-results';await fs.mkdir(output,{recursive:true});
const browser=await chromium.launch({headless:true,args:['--no-sandbox']}),results=[];
async function test(name,run){try{await run();results.push({name,ok:true});console.log('PASS',name);}catch(e){results.push({name,ok:false,error:e.stack});console.log('FAIL',name,e.message);}}
const form='<form onsubmit="event.preventDefault()"><input id="user" autocomplete="username"><input id="pass" type="password" autocomplete="current-password"><button id="login">Sign in</button></form>';
async function fixture(){
 const context=await browser.newContext({viewport:{width:1200,height:900}});
 await context.route('**/*',r=>{const u=new URL(r.request().url());r.fulfill({contentType:'text/html',body:'<!doctype html><style>input,button{display:block;margin:10px;padding:8px}iframe{width:350px;height:300px}</style>'+form+(u.pathname==='/top'?'<iframe name="same" src="https://page.test/frame"></iframe><iframe name="cross" src="https://sso.test/frame"></iframe><iframe name="opaque" sandbox="allow-scripts" src="https://sso.test/sandbox"></iframe>':'')});});
 await context.addInitScript({content:`window.__signals=[];
    window.__rnmNativeSave=(...args)=>{window.__signals.push(args);return true;};
    try { window.__verify=(${agent}); }
    finally { delete window.__rnmNativeSave; }`});
 const page=await context.newPage();page.setDefaultTimeout(4000);await page.goto('https://page.test/top');await page.bringToFront();
 return {page,context,same:page.frame('same'),cross:page.frame('cross'),opaque:page.frame('opaque'),close:()=>context.close()};
}
const signals=f=>f.evaluate(()=>__signals);
async function choose(f){await f.click('#pass');const id=(await signals(f)).filter(x=>x[0]==='suggest').at(-1)?.[1];assert.ok(id,'frame offers an account');return id;}
const fill=(f,id)=>f.evaluate(id=>__verify('fill',id,'frame-user','TEST_ONLY_frame_secret'),id);
for(const name of ['same','cross'])await test(name+'-origin iframe offers and fills only its own fields',async()=>{const f=await fixture();try{const frame=f[name],id=await choose(frame);assert.equal(await fill(frame,id),true);assert.equal(await frame.inputValue('#pass'),'TEST_ONLY_frame_secret');assert.equal(await f.page.inputValue('#pass'),'');assert.equal(await f[name==='same'?'cross':'same'].inputValue('#pass'),'');}finally{await f.close();}});
for(const name of ['same','cross'])await test(name+'-origin iframe captures its own submitted origin',async()=>{const f=await fixture();try{await f[name].fill('#user','iframe-user');await f[name].fill('#pass','TEST_ONLY_attempt');await f[name].click('#login');const rows=(await signals(f[name])).filter(x=>x[0]==='candidate');assert.equal(rows.length,1);assert.equal(rows[0][2],'TEST_ONLY_attempt');assert.equal(new URL(rows[0][3]).origin,name==='same'?'https://page.test':'https://sso.test');assert.equal((await signals(f.page)).filter(x=>x[0]==='candidate').length,0);}finally{await f.close();}});
await test('two iframe selections do not overwrite the parent closure',async()=>{const f=await fixture();try{const a=await choose(f.same);await choose(f.cross);assert.equal(await fill(f.same,a),false,'inactive source must reject');assert.equal(await f.page.inputValue('#pass'),'');await f.same.click('#pass');const id=(await signals(f.same)).filter(x=>x[0]==='suggest').at(-1)[1];assert.equal(await fill(f.same,id),true);}finally{await f.close();}});
await test('cross-origin iframe context menu uses the selected field',async()=>{const f=await fixture();try{await f.cross.click('#pass',{button:'right'});await f.cross.evaluate(()=>__verify('offer'));const id=(await signals(f.cross)).filter(x=>x[0]==='suggest').at(-1)?.[1];assert.ok(id);assert.equal(await fill(f.cross,id),true);}finally{await f.close();}});
await test('iframe History API change invalidates an old field offer',async()=>{const f=await fixture();try{const id=await choose(f.cross);await f.cross.evaluate(()=>history.pushState({},'', '/changed'));assert.equal(await fill(f.cross,id),false);assert.equal(await f.cross.inputValue('#pass'),'');}finally{await f.close();}});
await test('iframe replacement receives a new unselected closure',async()=>{const f=await fixture();try{const id=await choose(f.cross);await f.cross.goto('https://sso.test/replacement');assert.equal(await fill(f.cross,id),false);assert.equal(await f.cross.inputValue('#pass'),'');assert.equal(await f.same.inputValue('#pass'),'');}finally{await f.close();}});
await test('removed iframe cannot redirect selection to its sibling',async()=>{const f=await fixture();try{await choose(f.cross);await f.page.evaluate(()=>document.querySelector('iframe[name=cross]').remove());assert.equal(f.cross.isDetached(),true);assert.equal(await f.same.inputValue('#pass'),'');assert.equal(await f.page.inputValue('#pass'),'');}finally{await f.close();}});
await test('opaque sandbox document cannot activate as its URL origin',async()=>{const f=await fixture();try{assert.equal(await f.opaque.evaluate(()=>origin),'null');assert.equal(await f.opaque.evaluate(()=>__verify('activate','https://sso.test')),false);await f.opaque.click('#pass');assert.equal((await signals(f.opaque)).filter(x=>x[0]==='suggest').length,0);await f.opaque.fill('#pass','TEST_ONLY_opaque');await f.opaque.click('#login');assert.equal((await signals(f.opaque)).filter(x=>x[0]==='candidate').length,0);}finally{await f.close();}});
await test('iframe cross-origin form action still fails closed',async()=>{const f=await fixture();try{await f.cross.evaluate(()=>document.querySelector('form').action='https://receiver.test/submit');await f.cross.click('#pass');assert.equal((await signals(f.cross)).filter(x=>x[0]==='suggest').length,0);}finally{await f.close();}});
await browser.close();await fs.writeFile(path.join(output,'results.json'),JSON.stringify(results,null,2));console.log(`${results.filter(x=>x.ok).length}/${results.length} frame Chromium scenarios passed; native IPC/Windows not tested.`);if(results.some(x=>!x.ok))process.exitCode=1;
