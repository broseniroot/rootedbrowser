// Real DOM/keyboard regression coverage; native IPC, TLS and popup are mocked.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const app=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const source=await fs.readFile(process.env.PASSWORD_AGENT_SOURCE || path.join(app,'ui-source/password-page-agent.js'),'utf8');
const browser=await chromium.launch({headless:true,args:['--no-sandbox']});
const results=[];
async function test(name,body,run){
 const context=await browser.newContext(); const page=await context.newPage();page.setDefaultTimeout(4000);
 const errors=[];page.on('pageerror',e=>errors.push(e.message));
 await context.route('**/*',r=>r.fulfill({contentType:'text/html',body:'<!doctype html><style>input,button{margin:12px;padding:10px;display:block}</style>'+body}));
 await context.addInitScript({content:`window.signals=[];
    window.__rnmNativeSave=(...args)=>{window.signals.push(args);return true;};
    try { window.verify=(${source}); }
    finally { delete window.__rnmNativeSave; }`});
 try{await page.goto('https://login.fixture.test/');await page.bringToFront();await run(page);assert.deepEqual(errors,[]);results.push({name,ok:true});console.log('PASS',name)}
 catch(e){results.push({name,ok:false,error:e.message});console.log('FAIL',name,e.message)}finally{await context.close()}
}
async function offer(page){const id=await page.evaluate(()=>signals.filter(x=>x[0]==='suggest').at(-1)?.[1]);assert.ok(id,'saved-account offer must appear');return id}
async function fill(page,id){assert.equal(await page.evaluate(id=>verify('fill',id,'fixture-user','TEST_ONLY_SECRET'),id),true)}
await test('First-step username without autocomplete uses semantic field hint','<form><input name="login" id="user"><button>Continue</button></form>',async p=>{await p.click('#user');await fill(p,await offer(p));assert.equal(await p.inputValue('#user'),'fixture-user')});
await test('Email first step without autocomplete and with sign-in control','<form><input type="email" id="field"><button>Sign in</button></form>',async p=>{await p.click('#field');await fill(p,await offer(p));assert.equal(await p.inputValue('#field'),'fixture-user')});
await test('Email newsletter is not a login','<form><input type="email" id="field"><button>Subscribe</button></form>',async p=>{await p.click('#field');assert.equal(await p.evaluate(()=>signals.filter(x=>x[0]==='suggest').length),0)});
await test('Search and OTP are never paired with password','<form><input id="search" name="search"><input id="otp" name="otp"><input type="password"></form>',async p=>{await p.click('#search');await p.click('#otp');assert.equal(await p.evaluate(()=>signals.filter(x=>x[0]==='suggest').length),0)});
await test('Tab opens accounts without Chromium transient activation','<button id="start">Start</button><form><input id="user" autocomplete="username"><input id="pass" type="password"></form>',async p=>{const cdp=await p.context().newCDPSession(p);await cdp.send('Runtime.evaluate',{expression:'document.querySelector("#start").focus()',userGesture:false});await p.keyboard.press('Tab');await fill(p,await offer(p));assert.equal(await p.inputValue('#pass'),'TEST_ONLY_SECRET')});
await test('Section-prefixed username token wins over unrelated later text field','<form><input id="user" autocomplete="section-login username"><input id="other"><input id="pass" type="password"></form>',async p=>{await p.click('#user');await fill(p,await offer(p));assert.equal(await p.inputValue('#user'),'fixture-user');assert.equal(await p.inputValue('#other'),'')});
const shadow='<div id="host"></div><script>document.querySelector("#host").attachShadow({mode:"open"}).innerHTML=\'<section><input id="user" autocomplete="username"><input id="pass" type="password"></section>\'</script>';
await test('Open Shadow DOM username offers and fills paired password',shadow,async p=>{await p.click('#user');await fill(p,await offer(p));assert.equal(await p.inputValue('#pass'),'TEST_ONLY_SECRET')});
await test('Open Shadow DOM password offers accounts',shadow,async p=>{await p.click('#pass');await fill(p,await offer(p));assert.equal(await p.inputValue('#user'),'fixture-user')});
await test('Inert shadow host invalidates an existing account selection',shadow,async p=>{await p.click('#pass');const id=await offer(p);await p.evaluate(()=>document.querySelector('#host').inert=true);assert.equal(await p.evaluate(id=>verify('fill',id,'fixture-user','TEST_ONLY_SECRET'),id),false);assert.equal(await p.inputValue('#pass'),'')});
await test('Native-only fallback offers on the focused first-step field','<form><input id="user" name="username"></form>',async p=>{await p.focus('#user');await p.evaluate(()=>{signals.length=0;verify('offer')});await p.waitForTimeout(120);await fill(p,await offer(p));assert.equal(await p.inputValue('#user'),'fixture-user')});
await test('Native-only fallback still rejects cross-origin form actions','<form action="https://other.test"><input id="user" autocomplete="username"><input type="password"></form>',async p=>{await p.focus('#user');await p.evaluate(()=>verify('offer'));await p.waitForTimeout(120);assert.equal(await p.evaluate(()=>signals.filter(x=>x[0]==='suggest').length),0)});
for (const method of ['pushState','replaceState','hash']) await test('Stale selection rejects '+method+'; a fresh click offers and fills again','<form><input id="user" autocomplete="username"><input id="pass" type="password"></form>',async p=>{
 await p.click('#pass');const old=await offer(p);
 await p.evaluate(method=>{if(method==='hash')location.hash='new';else history[method]({},'', '/account?from=login');},method);
 assert.equal(await p.evaluate(id=>verify('fill',id,'fixture-user','TEST_ONLY_SECRET'),old),false);
 assert.equal(await p.inputValue('#pass'),'');
 await p.click('#pass');const current=await offer(p);assert.notEqual(current,old);
 await fill(p,current);assert.equal(await p.inputValue('#user'),'fixture-user');assert.equal(await p.inputValue('#pass'),'TEST_ONLY_SECRET');
});
await test('Repeated native activation retains a single private field binding','<form><input id="user" autocomplete="username"><input id="pass" type="password"></form>',async p=>{
 await p.click('#pass');const id=await offer(p);
 assert.equal(await p.evaluate(()=>verify('activate','https://other.test')),false);
 assert.deepEqual(await p.evaluate(()=>Array.from({length:5},()=>verify('activate',location.origin))),[true,true,true,true,true]);
 await fill(p,id);assert.equal(await p.inputValue('#pass'),'TEST_ONLY_SECRET');
});
await test('HTTPS root with explicit default port normalizes in the real DOM','<form action="https://login.fixture.test:443"><input id="user" autocomplete="username"><input id="pass" type="password"></form>',async p=>{
 await p.click('#pass');await fill(p,await offer(p));assert.equal(await p.inputValue('#pass'),'TEST_ONLY_SECRET');
});
{
 const context=await browser.newContext();const page=await context.newPage();
 try {
  const state=await page.evaluate(source=>{let signals=[];window.__rnmNativeSave=(...args)=>{signals.push(args);return true;};const verify=eval(source);delete window.__rnmNativeSave;return {installed:typeof verify==='function',activated:verify('activate','https://login.fixture.test'),prepared:verify('prepare'),filled:verify('fill',1,'user','TEST_ONLY_SECRET'),signals};},source);
  assert.deepEqual(state,{installed:true,activated:false,prepared:-1,filled:false,signals:[]});
  results.push({name:'about:blank bootstrap is dormant and cannot authorize HTTPS fill',ok:true});console.log('PASS about:blank bootstrap remains dormant');
 }catch(e){results.push({name:'about:blank bootstrap is dormant and cannot authorize HTTPS fill',ok:false,error:e.stack});console.log('FAIL about:blank bootstrap',e.message)}finally{await context.close()}
}
await browser.close();
if(process.env.ROOTED_TEST_OUTPUT){await fs.mkdir(process.env.ROOTED_TEST_OUTPUT,{recursive:true});await fs.writeFile(path.join(process.env.ROOTED_TEST_OUTPUT,'results.json'),JSON.stringify(results,null,2))}
console.log(`${results.filter(x=>x.ok).length}/${results.length} password robustness scenarios passed; native Windows not covered.`);
if(results.some(x=>!x.ok))process.exitCode=1;
