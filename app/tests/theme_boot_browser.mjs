// r8955: a system page served the way scheme.cc serves it (inline design JSON,
// scope label, render-blocking marker) is themed before <body> is parsed,
// never hidden and never waits for designGet. Native IPC is mocked.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const app=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const design={api:'rooted.design/v1',revision:42,tokens:{bg:'#241a33',surface:'#2e2340',text:'#f4eefc',accent:'#c9a7ff'},appearance:{theme:'dark',accent:'lilac'},background:{type:'gradient',gradient:'linear-gradient(135deg,#241a33,#3a2552)'}};
// Mirrors InjectThemeBoot (C++ behaviour is covered by theme_boot_r8955_offline.py).
function served(html,scope){
  const json=JSON.stringify(design).replace(/</g,'\\u003c').replace(/>/g,'\\u003e').replace(/&/g,'\\u0026');
  html=html.replace(/<html([^>]*)>/,(m,a)=>'<html'+a.replace(/\sdata-(theme|accent)="[^"]*"/g,'')+' data-theme="dark" data-accent="lilac" data-rooted-scope="'+scope+'">');
  const i=html.lastIndexOf('</body>');html=html.slice(0,i)+'<i id="rooted-ready" hidden></i>'+html.slice(i);
  return html.replace('<head>','<head>\n<style id="rooted-boot">html{background-color:#241a33}</style><script type="application/json" id="rooted-design-boot">'+json+'</script><link rel="expect" href="#rooted-ready" blocking="render">');
}
const browser=await chromium.launch({headless:true,args:['--no-sandbox']});const results=[];
async function test(name,fn){try{await fn();results.push({name,ok:true});console.log('PASS',name)}catch(e){results.push({name,ok:false,error:e.stack});console.log('FAIL',name,e.message)}}
for(const [file,scope] of [['settings.html','settings'],['data.html','history'],['session.html','session']])await test(`${file}: themed in the first frame, no hidden wait, no designGet`,async()=>{
  const context=await browser.newContext({viewport:{width:1100,height:700}});
  const body=served(await fs.readFile(path.join(app,'ui',file),'utf8'),scope)
    .replace(/(<\/head>\s*<body[^>]*>)/,'$1<script>window.__early={hidden:document.documentElement.style.visibility,bg:getComputedStyle(document.documentElement).getPropertyValue("--bg").trim(),layer:!!document.getElementById("rooted-design-background"),scope:document.documentElement.dataset.rootedScope}</script>');
  await context.route('**/*',async route=>{const u=new URL(route.request().url());if(u.pathname==='/'+file)return route.fulfill({body,contentType:'text/html'});try{await route.fulfill({body:await fs.readFile(path.join(app,'ui',u.pathname.slice(1)))})}catch{await route.fulfill({status:404,body:''})}});
  await context.addInitScript(()=>{window.calls=[];window.cefQuery=q=>{const d=JSON.parse(q.request);calls.push(d.cmd);setTimeout(()=>q.onSuccess(JSON.stringify(d.cmd==='designGet'?{}:{})),0);return 1};});
  const page=await context.newPage();const errors=[];page.on('pageerror',e=>errors.push(e.message));
  await page.goto('https://ui.test/'+file);await page.waitForTimeout(300);
  const early=await page.evaluate(()=>window.__early);if(process.env.DEBUG)console.log(JSON.stringify(early),await page.evaluate(()=>({late:getComputedStyle(document.documentElement).getPropertyValue('--bg'),d:document.documentElement.dataset.rootedDesign,styles:[...document.querySelectorAll('style')].map(s=>s.id||s.textContent.slice(0,40)),rev:window.RootedDesign?.get().revision})));
  assert.notEqual(early.hidden,'hidden','document hidden while parsing <body>');
  assert.equal(early.bg,'#241a33','--bg not themed before <body>');
  assert.ok(early.layer,'background layer missing before <body>');
  assert.equal(early.scope,scope);
  const late=await page.evaluate(()=>({calls:window.calls,hidden:document.documentElement.style.visibility,inBody:document.getElementById('rooted-design-background')?.parentNode===document.body,boot:!!document.getElementById('rooted-design-boot'),revision:window.RootedDesign?.get().revision}));
  assert.ok(!late.calls.includes('designGet'),'designGet round-trip on a booted fresh load: '+late.calls.join(','));
  assert.notEqual(late.hidden,'hidden');assert.ok(late.inBody,'background layer was not adopted into <body>');
  assert.equal(late.boot,false,'inline JSON left in the DOM');assert.equal(late.revision,42);
  assert.deepEqual(errors,[]);
  await context.close();
});
await test('without inline design the page keeps the old hidden-until-designGet fallback',async()=>{
  const context=await browser.newContext();
  await context.route('**/*',async route=>{try{await route.fulfill({body:await fs.readFile(path.join(app,'ui',new URL(route.request().url()).pathname.slice(1))),contentType:'text/html'})}catch{await route.fulfill({status:404,body:''})}});
  await context.addInitScript(()=>{window.calls=[];window.cefQuery=q=>{const d=JSON.parse(q.request);calls.push(d.cmd);if(d.cmd!=='designGet')setTimeout(()=>q.onSuccess('{}'),0);return 1};});
  const page=await context.newPage();await page.goto('https://ui.test/settings.html');await page.waitForTimeout(200);
  const state=await page.evaluate(()=>({calls:window.calls,hidden:document.documentElement.style.visibility}));
  assert.ok(state.calls.includes('designGet'));assert.equal(state.hidden,'hidden');
  await context.close();
});
await test('error overlay keeps its kind-specific scope when the theme is re-applied',async()=>{
  const context=await browser.newContext();
  const body=served(await fs.readFile(path.join(app,'ui','error.html'),'utf8'),'error');
  await context.route('**/*',async route=>{const u=new URL(route.request().url());if(u.pathname==='/error.html')return route.fulfill({body,contentType:'text/html'});await route.fulfill({status:404,body:''})});
  await context.addInitScript(()=>{window.cefQuery=q=>{setTimeout(()=>q.onSuccess('{}'),0);return 1};});
  const page=await context.newPage();await page.goto('https://ui.test/error.html');await page.waitForTimeout(150);
  const scopes=await page.evaluate(()=>{const seen=[document.documentElement.dataset.rootedScope];
    document.documentElement.dataset.rootedScope='errorDns';RootedDesign.apply(RootedDesign.get());seen.push(document.documentElement.dataset.rootedScope);
    RootedDesign.apply(RootedDesign.get());seen.push(document.documentElement.dataset.rootedScope);return seen;});
  assert.deepEqual(scopes,['error','errorDns','errorDns']);
  await context.close();
});
await test('a section switch that never replaces the page restores the highlighted section',async()=>{
  const context=await browser.newContext({viewport:{width:1100,height:700}});
  const body=served(await fs.readFile(path.join(app,'ui','settings.html'),'utf8'),'settings');
  await context.route('**/*',async route=>{const u=new URL(route.request().url());if(u.pathname==='/settings.html')return route.fulfill({body,contentType:'text/html'});await route.fulfill({status:404,body:''})});
  // Native bridge that acknowledges "navigate" but never navigates (refused URL).
  await context.addInitScript(()=>{window.cefQuery=q=>{setTimeout(()=>q.onSuccess('{}'),0);return 1};});
  const page=await context.newPage();await page.goto('https://ui.test/settings.html');await page.waitForTimeout(200);
  const current=()=>page.evaluate(()=>({go:document.querySelector('.nav-list [aria-current="page"]')?.dataset.go,leaving:document.body.classList.contains('is-leaving')}));
  assert.deepEqual(await current(),{go:'settings',leaving:false});
  await page.click('.nav-list [data-go="history"]');
  assert.deepEqual(await current(),{go:'history',leaving:true});
  await page.waitForTimeout(1800);
  assert.deepEqual(await current(),{go:'settings',leaving:false});
  await context.close();
});
const output=process.env.ROOTED_TEST_OUTPUT;if(output){await fs.mkdir(output,{recursive:true});await fs.writeFile(path.join(output,'theme-boot-results.json'),JSON.stringify(results,null,2));}
await browser.close();if(results.some(r=>!r.ok))process.exitCode=1;
