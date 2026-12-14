import { registrationScript } from './fixtures/registration.mjs';
// Real Chromium DOM/events; native IPC/Windows UI are explicitly mocked.
// Install: npm install --no-save playwright && npx playwright install chromium
// Or set PLAYWRIGHT_MODULE to the installed playwright index.mjs.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const app=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const agent=await fs.readFile(path.join(app,'ui-source/password-page-agent.js'),'utf8');
const output=process.env.ROOTED_TEST_OUTPUT || '/tmp/rooted-browser-results'; await fs.mkdir(output,{recursive:true});
const browser=await chromium.launch({headless:true,args:['--no-sandbox']});
const results=[];
async function test(name,run) {
  try{await run();results.push({name,ok:true});console.log('PASS',name)}
  catch(error){results.push({name,ok:false,error:error.stack});console.log('FAIL',name,error.message)}
}
async function fixture(body,{url='https://fixture.test/login',install=true}={}) {
  const context=await browser.newContext({viewport:{width:1100,height:760}});
  await context.route('**/*',route=>route.fulfill({contentType:'text/html',body:`<!doctype html><html><head><style>body{font:16px sans-serif;padding:30px}input,button{display:block;margin:12px;padding:8px}form{padding:12px}</style></head><body>${body}</body></html>`}));
  if(install)await context.addInitScript(registrationScript(agent, '__signals', '__verify'));
  const page=await context.newPage();const errors=[];page.on('pageerror',error=>errors.push(error.message));
  await page.goto(url);await page.bringToFront();
  if(install)assert.equal(await page.evaluate(()=>typeof window.__verify),'function','private closure initialized');
  return {context,page,errors,signals:()=>page.evaluate(()=>window.__signals),close:()=>context.close()};
}
await test('HTTP own-origin form offers, fills and captures without HTTPS downgrade',async()=>{
  const f=await fixture('<form onsubmit="event.preventDefault()"><input id="user" autocomplete="username"><input id="pass" type="password"><button id="login">Войти</button></form>',{url:'http://fixture.test/login'});
  try {await f.page.click('#pass');const id=(await f.signals()).filter(x=>x[0]==='suggest').at(-1)?.[1];assert.ok(id);
    assert.equal(await f.page.evaluate(id=>__verify('fill',id,'http-user','TEST_ONLY_http'),id),true);
    await f.page.click('#login');assert.equal((await f.signals()).filter(x=>x[0]==='candidate').at(-1)?.[3],'http://fixture.test/login');
    assert.equal(await f.page.evaluate(()=>__verify('activate','https://fixture.test')),false);
  } finally {await f.close()}
});
const user='<input id="user" autocomplete="username" value="alice@example.test">', secret='<input id="pass" type="password" autocomplete="current-password">';
// Automatic suggestions apply to empty controls. A pre-populated username
// stays untouched on both focus and ArrowDown.
const emptyUser='<input id="user" autocomplete="username">';
const form=`<form onsubmit="event.preventDefault()">${user}${secret}<button id="login">Войти</button></form>`;
await test('SPA form without POST: real click captures before framework clears input',async()=>{
  const f=await fixture(form+'<script>document.querySelector("form").onsubmit=e=>{e.preventDefault();document.querySelector("#pass").value="";history.pushState({},"","/account")}</script>');
  try{await f.page.fill('#pass','TEST_ONLY_secret');await f.page.click('#login');
    const rows=(await f.signals()).filter(x=>x[0]==='candidate');assert.equal(rows.length,1);assert.equal(rows[0][1],'alice@example.test');assert.equal(rows[0][2],'TEST_ONLY_secret');assert.deepEqual(f.errors,[]);
  }finally{await f.close()}
});
await test('Formless password-only sign-in: empty username is allowed',async()=>{
  const f=await fixture(`<section>${secret}<button id="login" type="button">Sign in</button></section>`);
  try{await f.page.fill('#pass','TEST_ONLY_secret');await f.page.click('#login');const rows=(await f.signals()).filter(x=>x[0]==='candidate');assert.equal(rows.length,1);assert.equal(rows[0][1],'');}finally{await f.close()}
});
await test('Enter submits a formless sign-in attempt',async()=>{
  const f=await fixture(`<div>${user}${secret}</div>`);try{await f.page.fill('#pass','TEST_ONLY_enter');await f.page.press('#pass','Enter');assert.equal((await f.signals()).filter(x=>x[0]==='candidate').length,1)}finally{await f.close()}
});
await test('Independent registration form does not block a login form',async()=>{
  const f=await fixture(form+'<form><input type="password" autocomplete="new-password"><input type="password" autocomplete="new-password"></form>');try{await f.page.fill('#pass','TEST_ONLY_secret');await f.page.click('#login');assert.equal((await f.signals()).filter(x=>x[0]==='candidate').length,1)}finally{await f.close()}
});
await test('New-password/change-password fields do not produce a login offer',async()=>{
  const f=await fixture(form.replace('current-password','new-password'));try{await f.page.fill('#pass','TEST_ONLY_new');await f.page.click('#login');assert.equal((await f.signals()).filter(x=>x[0]==='candidate').length,0)}finally{await f.close()}
});
await test('Synthetic clicks/submits cannot create offers',async()=>{
  const f=await fixture(form);try{await f.page.evaluate(()=>{document.querySelector('#pass').value='TEST_ONLY_synthetic';document.querySelector('#login').click();document.querySelector('form').dispatchEvent(new SubmitEvent('submit',{bubbles:true}));});assert.equal((await f.signals()).filter(x=>x[0]==='candidate').length,0)}finally{await f.close()}
});
await test('Cross-origin form action is denied for saving and filling',async()=>{
  const f=await fixture(form.replace('<form ','<form action="https://other.test/steal" '));try{await f.page.fill('#pass','TEST_ONLY_secret');await f.page.click('#login');assert.equal((await f.signals()).filter(x=>x[0]==='candidate'||x[0]==='suggest').length,0)}finally{await f.close()}
});
await test('Dynamic SPA fields are observed without polling or an initial form',async()=>{
  const f=await fixture('<div id="root"></div>');try{await f.page.evaluate(html=>document.querySelector('#root').innerHTML=html,form);await f.page.fill('#pass','TEST_ONLY_dynamic');await f.page.click('#login');assert.equal((await f.signals()).filter(x=>x[0]==='candidate').length,1)}finally{await f.close()}
});
await test('Focused field picker: fill username/password with framework events, no submit',async()=>{
  const f=await fixture(form+'<script>window.events=[];document.addEventListener("input",e=>events.push(e.target.id));window.submits=0;document.querySelector("form").onsubmit=e=>{e.preventDefault();submits++}</script>');
  try{await f.page.click('#pass');const matches=(await f.signals()).filter(x=>x[0]==='suggest');assert.ok(matches.length);const id=matches.at(-1)[1];
    assert.equal(await f.page.evaluate(id=>__verify('probe',id),id),true);
    assert.equal(await f.page.evaluate(id=>__verify('fill',id,'bob@example.test','TEST_ONLY_filled'),id),true);
    assert.equal(await f.page.inputValue('#user'),'bob@example.test');assert.equal(await f.page.inputValue('#pass'),'TEST_ONLY_filled');assert.equal(await f.page.evaluate(()=>submits),0);assert.deepEqual(await f.page.evaluate(()=>events),['user','pass']);
  }finally{await f.close()}
});
await test('Nonempty username stays untouched on click and ArrowDown',async()=>{
  const f=await fixture(form);
  try {
    await f.page.click('#user');
    assert.equal((await f.signals()).some(x=>x[0]==='suggest'),false);
    await f.page.press('#user','ArrowDown');
    assert.equal((await f.signals()).some(x=>x[0]==='suggest'),false);
    assert.equal(await f.page.inputValue('#user'),'alice@example.test');
  } finally {await f.close()}
});
await test('Username focus offers accounts and fills its own login form',async()=>{
  const f=await fixture(form.replace(user,emptyUser));try{await f.page.click('#user');const id=(await f.signals()).filter(x=>x[0]==='suggest').at(-1)?.[1];assert.ok(id);
    assert.equal(await f.page.evaluate(id=>__verify('fill',id,'bob','TEST_ONLY_login'),id),true);
    assert.equal(await f.page.inputValue('#user'),'bob');assert.equal(await f.page.inputValue('#pass'),'TEST_ONLY_login');
  }finally{await f.close()}
});
await test('Formless username in a separate wrapper finds the matching password',async()=>{
  const f=await fixture(`<section><div>${emptyUser}</div><div>${secret}</div></section>`);try{await f.page.click('#user');const id=(await f.signals()).filter(x=>x[0]==='suggest').at(-1)?.[1];assert.ok(id);
    assert.equal(await f.page.evaluate(id=>__verify('fill',id,'bob','TEST_ONLY_wrapped'),id),true);assert.equal(await f.page.inputValue('#pass'),'TEST_ONLY_wrapped');
  }finally{await f.close()}
});
await test('Username-only step never receives the password in a text field',async()=>{
  const f=await fixture(`<form>${emptyUser}<button>Continue</button></form>`);try{await f.page.click('#user');const id=(await f.signals()).filter(x=>x[0]==='suggest').at(-1)?.[1];assert.ok(id);
    assert.equal(await f.page.evaluate(id=>__verify('fill',id,'bob','TEST_ONLY_never_text'),id),true);
    assert.equal(await f.page.inputValue('#user'),'bob');assert.equal(await f.page.locator('input[type=password]').count(),0);
  }finally{await f.close()}
});
await test('Unrelated search field does not offer accounts',async()=>{
  const f=await fixture('<input id="search" type="text"><input id="otp" autocomplete="one-time-code">');try{await f.page.click('#search');await f.page.click('#otp');assert.equal((await f.signals()).filter(x=>x[0]==='suggest').length,0)}finally{await f.close()}
});
await test('Form replacement between picker and fill invalidates the selected pair',async()=>{
  const f=await fixture(form.replace(user,emptyUser));try{await f.page.click('#user');const id=(await f.signals()).filter(x=>x[0]==='suggest').at(-1)?.[1];assert.ok(id);
    await f.page.evaluate(()=>{const p=document.querySelector('#pass');p.replaceWith(p.cloneNode())});
    assert.equal(await f.page.evaluate(id=>__verify('fill',id,'bob','TEST_ONLY_stale'),id),false);assert.equal(await f.page.inputValue('#pass'),'');
  }finally{await f.close()}
});
await test('Ambiguous login/change-password form cannot offer filling either field',async()=>{
  const f=await fixture(form.replace('</form>','<input type="password" autocomplete="new-password"></form>'));try{await f.page.click('#user');await f.page.click('#pass');assert.equal((await f.signals()).filter(x=>x[0]==='suggest').length,0)}finally{await f.close()}
});
await test('Formless fill with no saved username preserves the site username',async()=>{
  const f=await fixture(`<section>${user}${secret}</section>`);try{await f.page.click('#pass');const id=(await f.signals()).filter(x=>x[0]==='suggest').at(-1)[1];assert.equal(await f.page.evaluate(id=>__verify('fill',id,'','TEST_ONLY_empty_user'),id),true);assert.equal(await f.page.inputValue('#user'),'alice@example.test')}finally{await f.close()}
});
await test('Changed focus, disabled fields and changed action invalidate a fill',async()=>{
  const f=await fixture(form);try{
    await f.page.click('#pass');let id=(await f.signals()).filter(x=>x[0]==='suggest').at(-1)[1];await f.page.click('#user');assert.equal(await f.page.evaluate(id=>__verify('fill',id,'x','TEST_ONLY_stale'),id),false);
    await f.page.click('#pass');id=(await f.signals()).filter(x=>x[0]==='suggest').at(-1)[1];await f.page.evaluate(()=>document.querySelector('#pass').disabled=true);assert.equal(await f.page.evaluate(id=>__verify('fill',id,'x','TEST_ONLY_disabled'),id),false);
    await f.page.evaluate(()=>document.querySelector('#pass').disabled=false);await f.page.click('#pass');id=(await f.signals()).filter(x=>x[0]==='suggest').at(-1)[1];await f.page.evaluate(()=>document.querySelector('form').action='https://other.test/');assert.equal(await f.page.evaluate(id=>__verify('fill',id,'x','TEST_ONLY_action'),id),false);assert.equal(await f.page.inputValue('#pass'),'');
  }finally{await f.close()}
});
await test('Reset permits another login attempt in the same SPA document',async()=>{
  const f=await fixture(form);try{await f.page.fill('#pass','TEST_ONLY_first');await f.page.click('#login');await f.page.evaluate(()=>__verify('reset'));await f.page.fill('#pass','TEST_ONLY_second');await f.page.click('#login');const rows=(await f.signals()).filter(x=>x[0]==='candidate');assert.equal(rows.length,2);assert.equal(rows[1][2],'TEST_ONLY_second')}finally{await f.close()}
});
await test('Submit button outside form uses its explicit form owner',async()=>{
  const f=await fixture(`<form id="credentials" onsubmit="event.preventDefault()">${user}${secret}</form><button id="login" form="credentials">Войти</button>`);
  try{await f.page.fill('#pass','TEST_ONLY_external_button');await f.page.click('#login');const rows=(await f.signals()).filter(x=>x[0]==='candidate');assert.equal(rows.length,1);assert.equal(rows[0][2],'TEST_ONLY_external_button')}finally{await f.close()}
});
await test('Externally associated fields save and fill with their actual form',async()=>{
  const f=await fixture(`<form id="credentials" onsubmit="event.preventDefault()"></form>${user.replace('<input','<input form="credentials"')}${secret.replace('<input','<input form="credentials"')}<button id="login" form="credentials">Войти</button>`);
  try{await f.page.click('#pass');const id=(await f.signals()).filter(x=>x[0]==='suggest').at(-1)[1];assert.equal(await f.page.evaluate(id=>__verify('fill',id,'external-user','TEST_ONLY_external'),id),true);assert.equal(await f.page.inputValue('#user'),'external-user');await f.page.click('#login');const rows=(await f.signals()).filter(x=>x[0]==='candidate');assert.equal(rows.length,1);assert.equal(rows[0][1],'external-user')}finally{await f.close()}
});
await test('External submit override cannot bypass origin checks',async()=>{
  const f=await fixture(`<form id="credentials" onsubmit="event.preventDefault()">${user}${secret}</form><button id="login" form="credentials" formaction="https://other.test/steal">Войти</button>`);
  try{await f.page.fill('#pass','TEST_ONLY_no_export');await f.page.click('#login');assert.equal((await f.signals()).filter(x=>x[0]==='candidate'||x[0]==='suggest').length,0)}finally{await f.close()}
});
await test('A reset control never offers to save a login',async()=>{
  const f=await fixture(`<form>${user}${secret}<button id="reset" type="reset">Reset login</button></form>`);
  try{await f.page.fill('#pass','TEST_ONLY_reset');await f.page.click('#reset');assert.equal((await f.signals()).filter(x=>x[0]==='candidate').length,0)}finally{await f.close()}
});
await test('HTTP bootstrap does not expose the browser command bridge',async()=>{
  const f=await fixture(form,{url:'http://fixture.test/login'});try{assert.equal(await f.page.evaluate(()=>typeof __verify),'function');assert.equal(await f.page.evaluate(()=>typeof cefQuery),'undefined');assert.equal(await f.page.evaluate(()=>__verify('activate','https://fixture.test')),false)}finally{await f.close()}
});
// Replace retired stub assumptions with adversarial checks on real browser DOM.
for(const [name,mutation] of [
  ['disabled password',`p.disabled=true`],
  ['readonly password',`p.readOnly=true`],
  ['hidden password',`p.hidden=true`],
  ['inert password',`p.inert=true`],
  ['transparent password',`p.style.opacity='0'`],
  ['detached password',`p.remove()`],
  ['password beyond viewport',`p.style.position='absolute';p.style.top='5000px'`],
  ['NUL password',`p.value='a'+String.fromCharCode(0)+'b'`],
  ['oversized password',`p.value='x'.repeat(4097)`],
  ['oversized username',`document.querySelector('#user').value='x'.repeat(1025)`],
  ['different action port',`f.action='https://fixture.test:444/login'`],
  ['HTTP action',`f.action='http://fixture.test/login'`],
  ['credentials in action',`f.action='https://user:pass@fixture.test/login'`],
  ['new-window target',`f.target='_blank'`],
  ['base target',`const b=document.createElement('base');b.target='_blank';document.head.append(b)`],
  ['external action override',`document.querySelector('#login').setAttribute('formaction','https://other.test/')`],
  ['two passwords in the same login form',`const second=document.createElement('input');second.type='password';f.append(second)`],
]) await test('Reject save: '+name,async()=>{
  const fixturePage=await fixture(form);
  try{await fixturePage.page.fill('#pass','TEST_ONLY_negative');await fixturePage.page.evaluate(code=>{const p=document.querySelector('#pass'),f=document.querySelector('form');eval(code)},mutation);
    await fixturePage.page.click('#login');assert.equal((await fixturePage.signals()).filter(x=>x[0]==='candidate').length,0);assert.deepEqual(fixturePage.errors,[]);
  }finally{await fixturePage.close()}
});
// Manager and design run unchanged; the Windows/vault response is mocked.
await test('Manager groups sites, uses custom theme, has no add action, locks on blur',async()=>{
  const context=await browser.newContext({viewport:{width:1240,height:850}});
  await context.route('**/*',async route=>{
    const url=new URL(route.request().url());const name=url.pathname==='/'?'password-manager.html':url.pathname.slice(1);
    try{const body=await fs.readFile(path.join(app,'ui',name));await route.fulfill({body,contentType:name.endsWith('.js')?'text/javascript':name.endsWith('.css')?'text/css':'text/html'})}catch{await route.fulfill({status:404,body:''})}
  });
  await context.addInitScript(()=>{
    window.__ROOTED_LOCALE__='ru-RU';
    window.calls=[];window.cefQuery=q=>{const d=JSON.parse(q.request);calls.push(d.cmd);let result={};
      if(d.cmd==='passwordSites')result={sites:[{site:'https://example.test',count:2},{site:'https://second.test',count:1}]};
      if(d.cmd==='passwordUnlockSite')result={session:'TEST_ONLY_grant',expiresIn:60,credentials:[{id:'fixture1',revision:'r1',username:'alice',url:d.site},{id:'fixture2',revision:'r2',username:'bob',url:d.site}]};
      if(d.cmd==='passwordReveal')result={password:'TEST_ONLY_revealed'};
      if(d.cmd==='designGet')result={api:'rooted.design/v1',revision:1,appearance:{theme:'dark',accent:'lilac'},tokens:{accent:'#c7afff',surface:'#272039'},scopes:{passwords:{background:{type:'color',color:'#1e152c'}}}};
      queueMicrotask(()=>q.onSuccess?.(JSON.stringify(result)));
    };
  });
  const page=await context.newPage();try{
    await page.goto('https://manager.test/');await page.waitForSelector('.pm-site');assert.equal(await page.locator('.pm-site').count(),2);assert.equal(await page.locator('.pm-count').first().textContent(),'2');
    assert.equal(await page.getByText('Add login',{exact:true}).count(),0);assert.equal(await page.locator('html').getAttribute('data-rooted-scope'),'passwords');
    assert.equal((await page.evaluate(()=>getComputedStyle(document.documentElement).getPropertyValue('--accent'))).trim(),'#c7afff');
    await page.screenshot({path:path.join(output,'passwords-sites.png'),fullPage:true});
    await page.locator('.pm-site').first().click();await page.waitForSelector('.pm-card');assert.equal(await page.locator('.pm-card').count(),2);assert.ok((await page.evaluate(()=>calls)).includes('passwordUnlockSite'));
    await page.getByRole('button',{name:'Показать',exact:true}).first().click();await page.waitForFunction(()=>document.body.textContent.includes('TEST_ONLY_revealed'));
    await page.evaluate(()=>window.dispatchEvent(new Event('blur')));assert.equal(await page.locator('.pm-card').count(),0);assert.ok(!(await page.textContent('body')).includes('TEST_ONLY_revealed'));assert.ok((await page.evaluate(()=>calls)).includes('passwordLock'));
  }finally{await context.close()}
});
await test('Cancelled pending Windows check cannot reopen the manager or revoke a later grant',async()=>{
  const context=await browser.newContext();
  await context.route('**/*',async route=>{const name=new URL(route.request().url()).pathname.slice(1)||'password-manager.html';try{await route.fulfill({body:await fs.readFile(path.join(app,'ui',name)),contentType:name.endsWith('.js')?'text/javascript':name.endsWith('.css')?'text/css':'text/html'})}catch{await route.fulfill({status:404,body:''})}});
  await context.addInitScript(()=>{
    window.__ROOTED_LOCALE__='ru-RU';
    window.calls=[];window.pending=[];
    window.cefQuery=q=>{const d=JSON.parse(q.request);calls.push(d.cmd);if(d.cmd==='passwordUnlockSite'){pending.push(q);return;}const result=d.cmd==='passwordSites'?{sites:[{site:'https://test',count:1}]}:{};queueMicrotask(()=>q.onSuccess?.(JSON.stringify(result)))};
  });
  const page=await context.newPage();try{
    await page.goto('https://manager.test/');await page.locator('.pm-site').click();
    assert.equal(await page.getByRole('button',{name:'Обновить',exact:true}).isDisabled(),true);
    await page.evaluate(()=>{Object.defineProperty(document,'visibilityState',{configurable:true,value:'hidden'});document.dispatchEvent(new Event('visibilitychange'))});
    assert.ok((await page.evaluate(()=>calls)).includes('passwordLock'));assert.equal(await page.locator('.pm-card').count(),0);
    await page.evaluate(()=>{Object.defineProperty(document,'visibilityState',{configurable:true,value:'visible'})});
    await page.locator('.pm-site').click();
    await page.evaluate(()=>pending[0].onSuccess(JSON.stringify({session:'OLD',credentials:[{id:'old',username:'stale'}]})));
    assert.equal(await page.locator('.pm-card').count(),0);
    assert.equal(await page.getByRole('button',{name:'Обновить',exact:true}).isDisabled(),true,'old finally must not enable pending controls');
    await page.evaluate(()=>pending[1].onSuccess(JSON.stringify({session:'NEW',credentials:[{id:'new',username:'current'}]})));
    await page.waitForSelector('.pm-card');assert.equal(await page.locator('.pm-username').textContent(),'current');
    assert.equal((await page.evaluate(()=>calls)).filter(x=>x==='passwordLock').length,1,'stale response must not revoke the new grant');
    await page.getByRole('button',{name:'Обновить',exact:true}).click();await page.waitForSelector('.pm-site');assert.equal(await page.locator('.pm-card').count(),0);
  }finally{await context.close()}
});
await browser.close();
await fs.writeFile(path.join(output,'password-browser-results.json'),JSON.stringify(results,null,2));
const failed=results.filter(x=>!x.ok);console.log(`${results.length-failed.length}/${results.length} Chromium DOM tests passed. Windows/CEF IPC not tested here.`);
if(failed.length)process.exitCode=1;
