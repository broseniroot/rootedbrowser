// Use installed Edge on Windows, an explicit ROOTED_TEST_BROWSER, or Playwright Chromium in Linux CI.
// Native IPC is a fixture: this does NOT certify Win32 resize or live provider calls.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import os from 'node:os';
import http from 'node:http';
import {spawn} from 'node:child_process';
import {fileURLToPath} from 'node:url';
const app=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const exe=process.env.ROOTED_TEST_BROWSER||(process.platform==='win32'
 ? path.join(process.env['ProgramFiles(x86)']||'C:/Program Files (x86)','Microsoft/Edge/Application/msedge.exe')
 : null);
if(exe)await fs.access(exe);
const profile=exe?await fs.mkdtemp(path.join(os.tmpdir(),'rooted-workspace-test-')):null;
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
const design={api:'rooted.design/v1',revision:42,appearance:{theme:'dark',accent:'lilac'},tokens:{bg:'#241a33',surface:'#30253f',text:'#f4eefc',accent:'#c9a7ff'},background:{type:'color',color:'#241a33'},scopes:{internal:{background:{type:'color',color:'#332244'}},ai:{background:{type:'color',color:'#252035'}}}};
const bootstrap=`window.calls=[];window.pageErrors=[];addEventListener('error',e=>pageErrors.push(e.message));addEventListener('unhandledrejection',e=>pageErrors.push(String(e.reason)));window.cefQuery=q=>{const d=JSON.parse(q.request);calls.push(d);let r={};if(d.cmd==='settingsData')r={theme:'dark',accent:'lilac',motion:'macos',logoMode:'theme',errorPages:'custom'};if(d.cmd==='designGet')r=${JSON.stringify(design)};if(d.cmd==='modulesList')r={modules:[]};if(d.cmd==='notificationsGet')r={};if(d.cmd==='sidebarState')r={scroll:175};if(d.cmd==='sessionInfo')r={sites:[{host:'example.test',fav:'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+aX1sAAAAASUVORK5CYII='},{host:'missing.test',fav:''},{host:'bad.test',fav:'data:image/png;base64,broken'}]};if(d.cmd==='shieldsState')r={host:window.testHost??'',site:{shields:true},counters:{blocked:2,ads:2},session:{blocked:3},lifetime:{blocked:4}};queueMicrotask(()=>q.onSuccess?.(JSON.stringify(r)));return calls.length;};`;
const fixture=`<!doctype html><html><head><link rel="stylesheet" href="/app.css"><link rel="stylesheet" href="/ai.css"><script src="/common.js"></script></head><body class="ai-shell"><main style="flex:1">Test conversation</main><form style="padding:16px"><select id="model" hidden><option value='["p","m"]'>M</option></select><select id="reasoning" hidden><option value="default">Default</option></select><button type="button" id="modelButton">Model</button><button type="button" id="effortButton">Effort</button></form><script src="/model-picker.js"></script><script>window.RootedModels={meta:()=>({name:'Test model',context:128000,vision:true})};window.picker=new RootedModelPicker({model:document.getElementById('model'),reasoning:document.getElementById('reasoning'),modelButton:document.getElementById('modelButton'),effortButton:document.getElementById('effortButton'),getConfig:()=>({providers:[{id:'p',name:'Local fixture',models:['m','m2']}]}),onManage:()=>{}});</script></body></html>`;
const server=http.createServer(async(req,res)=>{
 try{
  const url=new URL(req.url,'http://localhost'),name=url.pathname.slice(1)||'settings.html';
  if(name==='favicon.ico'){res.writeHead(204);res.end();return;}
  // scheme.cc resolves only this fixed URL dynamically. Use the fixture icon,
  // independent of revision query parameters and the generated ui/ directory.
  if(name==='current-logo.ico'){
   const icon=await fs.readFile(path.join(app,'rooted.ico'));
   res.writeHead(200,{'Content-Type':'image/x-icon'});res.end(icon);return;
  }
  if(name.includes('..'))throw Error('invalid path');
  const concept=name.startsWith('concepts/');
  let body=name==='picker.html'?fixture:await fs.readFile(concept?path.join(app,'ui-source/newtab-concepts',name.slice(9)):path.join(app,'ui',name));
  const ext=path.extname(name);res.setHeader('Content-Type',ext==='.js'?'text/javascript':ext==='.css'?'text/css':ext==='.html'?'text/html':'application/octet-stream');
  if(ext==='.html'&&concept){body=String(body).replace('<head>','<head><script>window.pageErrors=[];addEventListener("error",e=>pageErrors.push(e.message));</script>');}
  if(ext==='.html'&&!concept){
   body=String(body).replaceAll('rooted://app/','/');
   const scope=({'picker.html':'ai','data.html':'history','downloads-popup.html':'downloadsPopup','shields-popup.html':'shieldsPopup'})[name]||name.replace('.html','');
   body=body.replace('<html',`<html data-locale="ru-RU" data-rooted-scope="${scope}"`).replace('<head>',`<head><script>${bootstrap}</script><style id="rooted-boot">html{background:#241a33}</style><script id="rooted-design-boot" type="application/json">${JSON.stringify(design)}</script>`);
   body=body.replace(/(<\/head>\s*<body[^>]*>)/,'$1<script>window.earlyTheme={bg:getComputedStyle(document.documentElement).backgroundColor,hidden:document.documentElement.style.visibility}</script>');
  }
  res.end(body);
 }catch(e){console.error('Fixture serving failed:',req.url,e.message);res.writeHead(404);res.end('not found');}
});
await new Promise(r=>server.listen(0,'127.0.0.1',r));
const origin=`http://127.0.0.1:${server.address().port}`;
let browser,ws,pwBrowser,cdp,id=0;const pending=new Map();
function command(method,params={}){
 if(cdp)return cdp.send(method,params);
 return new Promise((resolve,reject)=>{const n=++id,t=setTimeout(()=>{pending.delete(n);reject(Error('CDP timeout: '+method));},15000);pending.set(n,{resolve:v=>{clearTimeout(t);resolve(v);},reject:e=>{clearTimeout(t);reject(e);}});ws.send(JSON.stringify({id:n,method,params}));});}
async function evaluate(expression){const r=await command('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(r.exceptionDetails)throw Error(r.exceptionDetails.exception?.description||r.exceptionDetails.text);return r.result.value;}
async function until(expression){for(let i=0;i<100;i++){if(await evaluate(expression))return;await sleep(50);}throw Error('Not ready: '+expression+' '+JSON.stringify(await evaluate('({url:location.href,state:document.readyState,errors:window.pageErrors,text:document.body?.innerText.slice(0,180)})')));}
async function page(name,width=1100,height=850){await command('Emulation.setDeviceMetricsOverride',{width,height,deviceScaleFactor:1,mobile:false});await command('Page.navigate',{url:origin+'/'+name});await until('document.readyState==="complete" && !!window.RootedUI');await sleep(250);}
let passed=0;
async function test(name,fn){await fn();passed++;console.log('PASS',name);}
try{
 if(!exe){
  const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
  pwBrowser=await chromium.launch({headless:true});
  const tab=await pwBrowser.newPage();
  cdp=await tab.context().newCDPSession(tab);
 }else{
  browser=spawn(exe,['--headless=new','--disable-gpu','--no-first-run','--no-default-browser-check','--disable-background-networking','--remote-debugging-port=0','--user-data-dir='+profile,'about:blank'],{stdio:'ignore'});
  let port;
  for(let n=0;n<150;n++){try{port=Number((await fs.readFile(path.join(profile,'DevToolsActivePort'),'utf8')).split('\n')[0]);break;}catch{}await sleep(100);}
  if(!port)throw Error('Edge DevTools did not start');
  const targets=await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
  ws=new WebSocket(targets.find(t=>t.type==='page').webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{ws.onopen=resolve;ws.onerror=reject;});
  ws.onmessage=e=>{const m=JSON.parse(e.data);const p=pending.get(m.id);if(p){pending.delete(m.id);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
 }
 await command('Page.enable');
 await test('settings: themed canvas before body, one category, search preserves conditional fields',async()=>{
  await page('settings.html');
  assert.ok(await evaluate(`(async()=>{
   const r=await fetch('/current-logo.ico?v=fixture');
   return r.ok && r.headers.get('Content-Type')==='image/x-icon' && (await r.arrayBuffer()).byteLength>0;
  })()`));
  assert.deepEqual(await evaluate('earlyTheme'),{bg:'rgb(51, 34, 68)',hidden:''});
  assert.equal(await evaluate('document.querySelectorAll(".settings-group:not([hidden])").length'),1);
  assert.equal(await evaluate('document.getElementById("logoColorRow").hidden'),true);
  await evaluate(`document.getElementById('settingsSearch').value='загруз';document.getElementById('settingsSearch').dispatchEvent(new Event('input'));`);await sleep(220);
  assert.equal(await evaluate('document.getElementById("s-browser").hidden'),false);
  await evaluate(`document.querySelector('[data-snav="s-browser"]').click()`);await sleep(200);
  assert.equal(await evaluate('document.getElementById("logoColorRow").hidden'),true);
  assert.equal(await evaluate('document.querySelectorAll("[data-search-hidden=true]").length'),0);
  assert.deepEqual(await evaluate('pageErrors'),[]);
 });
 await test('settings: notification deep link opens its category and Discord tab',async()=>{
  await page('settings.html?deep=1#notifications-discord');
  assert.equal(await evaluate('document.getElementById("s-ai").hidden'),false);
  assert.equal(await evaluate('document.getElementById("notify-tab-discord").getAttribute("aria-selected")'),'true');
  assert.deepEqual(await evaluate('pageErrors'),[]);
 });
 await test('design: categories, lazy inspector, inherited preview and live preview edits',async()=>{
  await page('design.html');await until('document.querySelectorAll("#presets button").length>0');
  assert.equal(await evaluate('document.getElementById("elementInspectorFrame").getAttribute("src")'),null);
  await evaluate(`document.querySelector('.design-navigation [data-category="background"]').click()`);
  assert.equal(await evaluate('getComputedStyle(document.querySelector("#surfaceBackgroundPreview .background-preview-layer")).backgroundColor'),'rgb(51, 34, 68)');
  await evaluate(`const mode=document.getElementById('surfaceBackgroundMode');mode.value='color';mode.dispatchEvent(new Event('change'));const c=document.getElementById('surfaceBackgroundColor');c.value='#123456';c.dispatchEvent(new Event('change'));`);
  assert.equal(await evaluate('getComputedStyle(document.querySelector("#surfaceBackgroundPreview .background-preview-layer")).backgroundColor'),'rgb(18, 52, 86)');
  assert.deepEqual(await evaluate('pageErrors'),[]);
 });
 await test('model picker: real entry/exit frames, reverse, fit and Escape focus',async()=>{
  await page('picker.html',410,760);await until('!!window.picker');
  const entry=await evaluate(`document.getElementById('modelButton').click();({count:picker.popup.getAnimations().length,duration:picker.popup.getAnimations()[0]?.effect.getTiming().duration})`);
  assert.equal(entry.count,1);assert.equal(entry.duration,240);
  await sleep(280);
  const rect=await evaluate(`(()=>{const r=picker.popup.getBoundingClientRect();return {x:r.x,right:r.right,top:r.top,bottom:r.bottom}})()`);
  assert.ok(rect.x>=0&&rect.right<=410&&rect.top>=0&&rect.bottom<=760,JSON.stringify(rect));
  assert.equal(await evaluate(`picker.close();picker.popup.getAnimations().length`),1);
  await sleep(35);await evaluate(`picker.reveal(picker.popup)`);await sleep(300);
  assert.equal(await evaluate('picker.popup.hidden'),false);
  await evaluate(`document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}))`);await sleep(200);
  assert.equal(await evaluate('picker.popup.hidden'),true);
  assert.equal(await evaluate('document.activeElement.id'),'modelButton');
  await command('Emulation.setEmulatedMedia',{features:[{name:'prefers-reduced-motion',value:'reduce'}]});
  assert.equal(await evaluate(`picker.reveal(picker.popup);picker.popup.getAnimations().length`),0);
  await evaluate('picker.close()');assert.equal(await evaluate('picker.popup.hidden'),true);
  await command('Emulation.setEmulatedMedia',{features:[]});
  assert.deepEqual(await evaluate('pageErrors'),[]);
 });
 await test('shields: internal/newtab unavailable, no controls; web state returns on reopen',async()=>{
  await page('shields-popup.html',360,470);
  assert.equal(await evaluate('document.getElementById("unavailable").hidden'),false);
  assert.equal(await evaluate('document.getElementById("siteControls").hidden'),true);
  assert.equal(await evaluate('document.querySelectorAll("#advRows button").length'),0);
  assert.equal(await evaluate('document.getElementById("resetCounters").hidden'),true);
  assert.equal(await evaluate('getComputedStyle(document.querySelector("body>header")).backgroundImage'),'none');
  assert.ok(await evaluate('document.body.innerText.includes("На этой странице блокировщик недоступен")'));
  await evaluate('window.testHost="example.test";window.__rootedEvent({type:"shieldsRefresh"})');
  await until('!document.getElementById("siteControls").hidden');
  assert.equal(await evaluate('document.getElementById("unavailable").hidden'),true);
  assert.equal(await evaluate('document.querySelectorAll("#advRows button").length'),6);
  await evaluate('document.getElementById("adv").open=true;window.testHost="";window.__rootedEvent({type:"shieldsRefresh"})');
  await until('document.getElementById("siteControls").hidden');
  assert.equal(await evaluate('document.getElementById("adv").open'),false);
  assert.equal(await evaluate('document.getElementById("reload").hidden'),true);
  assert.deepEqual(await evaluate('pageErrors'),[]);
 });
 await test('sidebar: passwords active; restore scroll and carry it in native navigation',async()=>{
  await page('password-manager.html',1100,480);
  assert.equal(await evaluate('document.querySelector(".nav-list [aria-current=page]")?.dataset.go'),'passwords');
  assert.equal(await evaluate('document.querySelector(".nav-list [aria-current=page]").getBoundingClientRect().top>=document.querySelector(".nav-list").getBoundingClientRect().top-1'),true);
  await evaluate('document.querySelector(".nav-list").scrollTop=175');
  const scroll=await evaluate('Math.round(document.querySelector(".nav-list").scrollTop)');
  assert.ok(scroll>0);
  await evaluate('RootedUI.go("shields")');
  assert.equal(await evaluate('calls.filter(c=>c.cmd==="sidebarState"&&"scroll" in c).at(-1).scroll'),scroll);
  await page('shields.html',1100,480);
  assert.ok(await evaluate('document.querySelector(".nav-list").scrollTop>0'));
  assert.equal(await evaluate('document.querySelector(".nav-list [aria-current=page]")?.dataset.go'),'shields');
 });
 await test('session: no default focus/Enter action; local favicons and safe fallback',async()=>{
  await page('session.html?count=3&hosts=example.test,missing.test,bad.test',1100,68);
  assert.notEqual(await evaluate('document.activeElement.id'),'yes');
  await evaluate('document.body.dispatchEvent(new KeyboardEvent("keydown",{key:"Enter",bubbles:true}))');
  assert.equal(await evaluate('calls.some(c=>c.cmd==="restoreSession")'),false);
  await until('document.querySelectorAll(".session-site img").length===1');
  assert.equal(await evaluate('document.querySelectorAll(".session-site svg").length'),2);
  assert.equal(await evaluate('document.querySelector(".session-site img").naturalWidth'),1);
  assert.equal(await evaluate('document.querySelector(".session-bar").getAttribute("role")'),'region');
  await command('Page.bringToFront');
  await evaluate('document.getElementById("yes").focus()');
  assert.equal(await evaluate('document.activeElement.id'),'yes');
  await command('Input.dispatchKeyEvent',{type:'keyDown',key:'Enter',code:'Enter',windowsVirtualKeyCode:13,text:'\r',unmodifiedText:'\r'});
  await command('Input.dispatchKeyEvent',{type:'keyUp',key:'Enter',code:'Enter',windowsVirtualKeyCode:13});
  assert.equal(await evaluate('calls.filter(c=>c.cmd==="restoreSession").length'),1);
  assert.deepEqual(await evaluate('pageErrors'),[]);
 });
 for(const name of ['downloads-popup.html','shields-popup.html'])await test(name+': readiness, exit acknowledgment, rapid reopen',async()=>{
  await page(name,400,540);
  assert.ok(await evaluate('calls.some(c=>c.cmd==="popupReady")'));
  const send=(show,serial,owner)=>evaluate(`(()=>{
   dispatchEvent(new CustomEvent('rooted-native',{detail:${JSON.stringify({type:'toolbarMotion',show,serial,owner})}}));
   return document.body.getAnimations({subtree:true}).filter(a=>a.playState==='running' &&
     a.effect.target.parentElement===document.body && a.effect.getKeyframes().some(f=>f.transform)).length;
  })()`);
  const done=()=>evaluate('calls.filter(c=>c.cmd==="toolbarMotionDone").map(c=>c.serial)');
  // Preview fallback animates direct children on open. Closing hides immediately.
  assert.ok(await send(true,1)>0);
  await until('!document.body.getAnimations({subtree:true}).some(a=>a.playState==="running" && a.effect.target.parentElement===document.body)');
  assert.deepEqual(await done(),[]);
  await send(false,2);
  await until('document.body.classList.contains("toolbar-popup-hidden")');
  assert.deepEqual(await done(),[2]);
  // Production ToolbarMotion (OSR or HWND) owns motion outside the DOM.
  // A quick reversal may neither queue another web animation nor lose the ACK.
  for(const [show,serial] of [[true,3],[false,4],[true,5],[true,6]]){
   assert.equal(await send(show,serial,'native'),0);
   assert.equal(await evaluate('document.body.classList.contains("toolbar-popup-hidden")'),false);
  }
  assert.deepEqual(await done(),[2,4]);
  assert.equal(await evaluate('getComputedStyle(document.body).opacity'),'1');
  assert.deepEqual(await evaluate('pageErrors'),[]);
 });
 for(const name of ['menu.html','session.html'])await test(name+': themed initial frame, entry/exit and reduced motion',async()=>{
  await page(name,name==='menu.html'?340:1100,name==='menu.html'?480:160);
  // workspace.css paints html:has(>body.session-banner) with --surface,
  // while the menu inherits the fixture's internal canvas.
  assert.equal((await evaluate('earlyTheme')).bg,name==='session.html'?'rgb(48, 37, 63)':'rgb(51, 34, 68)');
  await evaluate('RootedUI.panelMotion(true)');
  await evaluate('RootedUI.panelMotion(false)');
  await command('Emulation.setEmulatedMedia',{features:[{name:'prefers-reduced-motion',value:'reduce'}]});
  await evaluate('RootedUI.panelMotion(true)');
  assert.equal(await evaluate('document.body.getAnimations().filter(a=>a.playState==="running").length'),0);
  await command('Emulation.setEmulatedMedia',{features:[]});
  assert.deepEqual(await evaluate('pageErrors'),[]);
 });
 for(const name of ['01-orbit','02-paper','03-bento','04-terminal','05-horizon'])await test(name+': standalone desktop/mobile layout and keyboard search',async()=>{
  for(const width of [1365,390]){
   await command('Emulation.setDeviceMetricsOverride',{width,height:850,deviceScaleFactor:1,mobile:false});
   await command('Page.navigate',{url:origin+'/concepts/'+name+'.html'});
   await until('document.readyState==="complete" && !!document.querySelector("[data-clock]")?.textContent');
   await sleep(100);
   assert.ok(await evaluate('document.documentElement.scrollWidth<=innerWidth+1'),'horizontal overflow at '+width);
   assert.ok(await evaluate('!!document.querySelector("h1")'));
   await evaluate('document.dispatchEvent(new KeyboardEvent("keydown",{key:"/",bubbles:true}))');
   assert.equal(await evaluate('document.activeElement.type'),'search');
   assert.deepEqual(await evaluate('pageErrors'),[]);
  }
 });
 console.log(`${passed}/${passed} Chromium workspace checks passed (native IPC mocked; Win32/CEF runtime unverified).`);
}finally{
 if(pwBrowser)await pwBrowser.close();
 if(ws&&ws.readyState===WebSocket.OPEN){try{await command('Browser.close');}catch{}ws.close();}
 if(browser&&browser.exitCode===null){await Promise.race([new Promise(r=>browser.once('exit',r)),sleep(3000)]);if(browser.exitCode===null)browser.kill();}
 server.closeAllConnections();await new Promise(r=>server.close(r));
 if(profile)await fs.rm(profile,{recursive:true,force:true,maxRetries:10,retryDelay:150}).catch(e=>console.warn('Temporary profile cleanup:',e.message));
}
