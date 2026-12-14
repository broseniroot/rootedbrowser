// Real DOM regressions for the unified production closure. Native IPC/OS focus
// and the native account window are mocked explicitly, not claimed as tested.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const {chromium} = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const app = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const source = await fs.readFile(process.env.PASSWORD_AGENT_SOURCE || path.join(app, 'ui-source/password-page-agent.js'), 'utf8');
const browser = await chromium.launch({headless: true, args: ['--no-sandbox']});
const results = [];
const fields = '<input id="user" autocomplete="username"><input id="pass" type="password" autocomplete="current-password">';
async function test(name, body, run) {
  const context = await browser.newContext({viewport: {width: 1100, height: 760}});
  await context.route('**/*', r => r.fulfill({contentType: 'text/html', body: '<!doctype html><meta charset="utf-8"><style>input,button{display:block;padding:9px;margin:10px}</style>' + body}));
  await context.addInitScript({content: `window.signals=[];
    window.__rnmNativeSave=(...args)=>{window.signals.push(args);return true;};
    try { window.verify=(${source}); }
    finally { delete window.__rnmNativeSave; }`});
  const page = await context.newPage(); page.setDefaultTimeout(2500);
  const errors = []; page.on('pageerror', e => errors.push(e.message));
  try {
    await page.goto('https://login.fixture.test/login'); await page.bringToFront();
    assert.equal(await page.evaluate(() => typeof verify), 'function');
    await run(page); assert.deepEqual(errors, []);
    results.push({name, ok: true}); console.log('PASS', name);
  } catch (error) { results.push({name, ok: false, error: error.message}); console.log('FAIL', name, error.message); }
  finally { await context.close(); }
}
async function offered(page) {
  await page.waitForFunction(() => signals.some(x => x[0] === 'suggest'));
  return page.evaluate(() => signals.filter(x => x[0] === 'suggest').at(-1)[1]);
}
async function prepare(page) { const id = await page.evaluate(() => verify('prepare')); assert.ok(Number.isInteger(id) && id > 0, 'native toolbar must bind the private closure'); return id; }
async function fill(page, id, secret = 'TEST_ONLY_SECRET') {
  assert.equal(await page.evaluate(([id, secret]) => verify('fill', id, 'fixture-user', secret), [id, secret]), true);
}
await test('Toolbar fills a formless SPA through the private closure', '<section>' + fields + '</section>', async p => {
  await p.click('#user'); await fill(p, await prepare(p)); assert.equal(await p.inputValue('#pass'), 'TEST_ONLY_SECRET');
});
await test('Toolbar uses a GET/default-method form without submitting it', '<form onsubmit="window.submitted=true;event.preventDefault()">' + fields + '</form>', async p => {
  await fill(p, await prepare(p)); assert.equal(await p.inputValue('#pass'), 'TEST_ONLY_SECRET'); assert.equal(await p.evaluate(() => !!window.submitted), false);
});
await test('Toolbar recognizes the only login without an earlier field click', '<form>' + fields + '</form>', async p => {
  await fill(p, await prepare(p)); assert.equal(await p.inputValue('#user'), 'fixture-user');
});
await test('Toolbar does not guess between independent login forms', '<form>' + fields + '</form><form><input autocomplete="username"><input type="password"></form>', async p => {
  assert.equal(await p.evaluate(() => verify('prepare')), -2, 'no eligible field pair'); assert.equal(await p.inputValue('#pass'), '');
});
await test('Toolbar refuses to leave a focused OTP/search field', '<input id="otp" autocomplete="one-time-code"><form>' + fields + '</form>', async p => {
  await p.click('#pass'); await p.click('#otp'); assert.equal(await p.evaluate(() => verify('prepare')), -2, 'no eligible field pair');
});
await test('Username-only probe requests no secret from native storage', '<form><input id="user" autocomplete="username"><button>Continue</button></form>', async p => {
  const id = await prepare(p); assert.equal(await p.evaluate(id => verify('password', id), id), false);
  await fill(p, id, ''); assert.equal(await p.inputValue('#user'), 'fixture-user');
});
await test('A password cannot be added to an already prepared first-step pair', '<form><input id="user" autocomplete="username"></form>', async p => {
  const id = await prepare(p); await p.evaluate(() => document.querySelector('form').insertAdjacentHTML('beforeend', '<input type="password" id="pass">'));
  assert.equal(await p.evaluate(id => verify('fill', id, 'fixture-user', 'TEST_ONLY_SECRET'), id), false); assert.equal(await p.inputValue('#pass'), '');
});
await test('Right-click binds the clicked field even when mousedown did not focus it', '<input id="search" type="search"><form>' + fields + '</form><script>document.addEventListener("mousedown",e=>{if(e.button===2)e.preventDefault()});document.addEventListener("contextmenu",e=>e.preventDefault())</script>', async p => {
  await p.click('#search'); await p.click('#pass', {button: 'right'}); assert.equal(await p.evaluate(() => document.activeElement.id), 'search');
  await p.evaluate(() => {signals.length = 0; verify('offer');}); await fill(p, await offered(p));
  assert.equal(await p.inputValue('#pass'), 'TEST_ONLY_SECRET'); assert.equal(await p.inputValue('#search'), '');
});
await test('Right-click does not fall back to another field after target removal', '<form>' + fields + '</form><script>document.addEventListener("contextmenu",e=>e.preventDefault())</script>', async p => {
  await p.click('#pass', {button: 'right'}); await p.evaluate(() => {document.querySelector('#pass').remove(); signals.length=0; verify('offer');});
  await p.waitForTimeout(320); assert.equal(await p.evaluate(() => signals.some(x => x[0] === 'suggest')), false);
  assert.equal(await p.evaluate(() => signals.some(x => x[0] === 'unavailable')), true);
});
await test('Readonly removed after focus/hydration opens the chooser without a second click', '<form><input id="user" autocomplete="username" readonly><input id="pass" type="password"></form><script>user.addEventListener("focus",()=>setTimeout(()=>user.readOnly=false,180))</script>', async p => {
  await p.click('#user'); await fill(p, await offered(p)); assert.equal(await p.inputValue('#pass'), 'TEST_ONLY_SECRET');
});
await test('Hydration inside an open shadow root is observed', '<div id="host"></div><script>const root=host.attachShadow({mode:"open"});root.innerHTML=\'<input id="user" autocomplete="username" readonly><input id="pass" type="password">\';const u=root.querySelector("#user");u.addEventListener("focus",()=>setTimeout(()=>u.readOnly=false,180));</script>', async p => {
  await p.click('#user'); await fill(p, await offered(p)); assert.equal(await p.inputValue('#pass'), 'TEST_ONLY_SECRET');
});
await test('Labels identify a first-step login when the input id is opaque', '<form><label for="field">Логин</label><input id="field"></form>', async p => {
  await p.click('#field'); await fill(p, await offered(p), ''); assert.equal(await p.inputValue('#field'), 'fixture-user');
});
await test('Camel-case account identifiers are recognized', '<form><input id="emailAddress"></form>', async p => {
  await p.click('#emailAddress'); await fill(p, await offered(p), ''); assert.equal(await p.inputValue('#emailAddress'), 'fixture-user');
});
await test('Revealed current-password fields stay passwords, not usernames', '<form><input id="user" autocomplete="username"><input id="pass" type="text" autocomplete="current-password"></form>', async p => {
  await p.click('#pass'); const id=await offered(p); assert.equal(await p.evaluate(id=>verify('password',id),id),true);
  await fill(p,id); assert.equal(await p.inputValue('#pass'),'TEST_ONLY_SECRET');
});
await test('Controlled form rerender on username input cannot erase the password fill', '<form>' + fields + '</form><script>const state={user:"",pass:""};document.addEventListener("input",e=>{if(e.target.id in state){state[e.target.id]=e.target.value;user.value=state.user;pass.value=state.pass;}})</script>', async p => {
  await p.click('#user'); await fill(p, await offered(p)); assert.equal(await p.inputValue('#pass'), 'TEST_ONLY_SECRET');
});
await test('Shadow inputs emit composed events to the framework outside the root', '<div id="host"></div><script>host.attachShadow({mode:"open"}).innerHTML=' + JSON.stringify(fields) + ';window.inputs=0;document.addEventListener("input",()=>inputs++)</script>', async p => {
  await p.click('#pass'); await fill(p, await offered(p)); assert.equal(await p.evaluate(() => inputs), 2);
});
await test('Changing form action from the username input handler prevents secret assignment', '<form>' + fields + '</form><script>user.addEventListener("input",()=>document.querySelector("form").action="https://other.test/")</script>', async p => {
  await p.click('#pass'); const id=await offered(p); assert.equal(await p.evaluate(id=>verify('fill',id,'fixture-user','TEST_ONLY_SECRET'),id),false); assert.equal(await p.inputValue('#pass'),'');
});
await test('Rejected controlled password values are not reported as successfully filled', '<form>' + fields + '</form><script>pass.addEventListener("input",()=>pass.value="")</script>', async p => {
  await p.click('#pass'); const id=await offered(p); assert.equal(await p.evaluate(id=>verify('fill',id,'fixture-user','TEST_ONLY_SECRET'),id),false);
});
await test('Same-origin History API navigation invalidates a displayed choice', '<form>' + fields + '</form>', async p => {
  await p.click('#pass'); const id=await offered(p); await p.evaluate(()=>history.pushState({},'', '/different'));
  assert.equal(await p.evaluate(id=>verify('fill',id,'fixture-user','TEST_ONLY_SECRET'),id),false); assert.equal(await p.inputValue('#pass'),'');
});
await test('Arrow/Enter select the native popup instead of submitting the website', '<form onsubmit="event.preventDefault();window.submitted=true">' + fields + '</form>', async p => {
  await p.click('#pass'); const id=await offered(p); await p.evaluate(id=>verify('popup',id,12),id);
  await p.keyboard.press('ArrowDown'); await p.keyboard.press('ArrowUp'); await p.keyboard.press('Enter');
  assert.deepEqual(await p.evaluate(()=>signals.filter(x=>x[0]==='pickKey').map(x=>x[2])),['ArrowDown','ArrowUp','Enter']);
  assert.equal(await p.evaluate(()=>!!window.submitted),false); assert.equal(await p.evaluate(()=>signals.some(x=>x[0]==='candidate')),false);
});
await test('Expired native popup no longer intercepts Enter', '<form onsubmit="event.preventDefault();window.submitted=true">' + fields + '<button>Sign in</button></form>', async p => {
  await p.fill('#pass','TEST_ONLY_TYPED'); const id=await offered(p); await p.evaluate(id=>{verify('popup',id,2);verify('popup',id,0)},id);
  await p.keyboard.press('Enter'); assert.equal(await p.evaluate(()=>!!window.submitted),true);
});
await test('No delayed observer/geometry callback reopens a completed fill', '<form>' + fields + '</form>', async p => {
  await p.click('#pass'); await fill(p,await offered(p)); await p.evaluate(()=>signals.length=0); await p.waitForTimeout(240);
  assert.equal(await p.evaluate(()=>signals.some(x=>x[0]==='suggest')),false);
});
await test('Unicode/source-like secret is passed as data and never executed', '<form>' + fields + '</form>', async p => {
  const value='"; window.executed=true; // пароль漢字\\\u2028'; await p.click('#pass'); await fill(p,await offered(p),value);
  assert.equal(await p.inputValue('#pass'),value); assert.equal(await p.evaluate(()=>!!window.executed),false);
});
await test('Controlled username-only rejection is not reported as a successful fill', '<form><input id="user" autocomplete="username"></form><script>user.addEventListener("input",()=>user.value="")</script>', async p => {
  await p.click('#user'); const id=await offered(p); assert.equal(await p.evaluate(id=>verify('fill',id,'fixture-user',''),id),false);
});
await test('Line breaks that HTML inputs would silently strip are rejected before assignment', '<form>' + fields + '</form>', async p => {
  await p.click('#pass'); const id=await offered(p); assert.equal(await p.evaluate(id=>verify('fill',id,'fixture-user','TEST_ONLY\nSECRET'),id),false);
  assert.equal(await p.inputValue('#user'),''); assert.equal(await p.inputValue('#pass'),'');
});
await browser.close();
if(process.env.ROOTED_TEST_OUTPUT){await fs.mkdir(process.env.ROOTED_TEST_OUTPUT,{recursive:true});await fs.writeFile(path.join(process.env.ROOTED_TEST_OUTPUT,'results.json'),JSON.stringify(results,null,2));}
console.log(`${results.filter(x=>x.ok).length}/${results.length} unified-fill Chromium scenarios passed; native OS/IPC is mocked.`);
if(results.some(x=>!x.ok))process.exitCode=1;
