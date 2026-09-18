import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import {fileURLToPath} from 'node:url';
import test from 'node:test';

const app = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const native = fs.readFileSync(path.join(app, 'src/password_manager.cc'), 'utf8');
const storage = fs.readFileSync(path.join(app, 'src/storage.cc'), 'utf8');
const ui = fs.readFileSync(path.join(app, 'ui-source/password-manager.js'), 'utf8');
const fillSource = fs.readFileSync(path.join(app, 'ui-source/password-page-agent.js'), 'utf8');
// Runtime fill coverage uses this production closure in real Chromium, in
// password_browser.mjs and password_integration_browser.mjs. Do not restore the
// obsolete second implementation or a fake DOM that accepts invalid input values.
test('source contract: all native entry points use the one private document closure', () => {
  new vm.Script('(' + fillSource + ')');
  assert.match(native, /bool RunPageFill\(const PreparedFill&/);
  assert.match(native, /BindPageFill\(state\)/);
  assert.match(native, /RunFill\(state, "probe"/);
  assert.match(native, /RunFill\(state, "password"/);
  assert.match(native, /it->second.verify->ExecuteFunction/);
  assert.doesNotMatch(native, /kFillFunction|ROOTEDPW/);
});

class Node {
  constructor(tag = '') {
    this.tagName = tag.toUpperCase(); this.children = []; this.listeners = new Map();
    this.dataset = {}; this.attributes = {}; this.value = ''; this.className = '';
    this._text = ''; this.parentNode = null; this.disabled = false; this.style = {};
    this.classList = {add: (...names) => { this.className = [...new Set([...this.className.split(' '), ...names])].join(' ').trim(); },
      remove: name => { this.className = this.className.split(' ').filter(x => x !== name).join(' '); },
      toggle: (name, force) => { if (force) this.classList.add(name); else this.classList.remove(name); }};
  }
  get textContent() { return this._text + this.children.map(child => child.textContent).join(''); }
  set textContent(value) { this._text = String(value); for (const child of this.children) child.parentNode = null; this.children = []; }
  get isConnected() { return this.tagName === '#DOCUMENT' || !!this.parentNode?.isConnected; }
  append(...children) { for (const child of children) { this.children.push(child); child.parentNode = this; } }
  replaceChildren(...children) { this.textContent = ''; this.append(...children); }
  remove() { if (this.parentNode) this.parentNode.children = this.parentNode.children.filter(child => child !== this); this.parentNode = null; }
  setAttribute(name, value) { this.attributes[name] = value; }
  addEventListener(type, fn) { const list = this.listeners.get(type) || []; list.push(fn); this.listeners.set(type, list); }
  emit(type, event = {}) { for (const fn of this.listeners.get(type) || []) fn({type, isTrusted: true, preventDefault() {}, ...event}); }
  matches(selector) {
    if (selector.startsWith('.')) return this.className.split(' ').includes(selector.slice(1));
    if (selector === '[data-password-manager]') return Object.hasOwn(this.dataset, 'passwordManager');
    return this.tagName.toLowerCase() === selector;
  }
  querySelectorAll(selector) { return this.children.flatMap(child => [...(child.matches(selector) ? [child] : []), ...child.querySelectorAll(selector)]); }
  querySelector(selector) { return this.querySelectorAll(selector)[0] || null; }
  showModal() { this.open = true; }
  close() { this.open = false; this.emit('close'); }
  focus() {}
  reportValidity() { return true; }
}

const metadata = {id: 'a'.repeat(32), revision: 'b'.repeat(32), origin: 'https://example.com',
  url: 'https://example.com/login', username: 'alice <img src=x>', updated: 1720000000, fillable: true};
const tick = async () => { await Promise.resolve(); await Promise.resolve(); await Promise.resolve(); };
function manager({mount = true, nativeAvailable = true, responder} = {}) {
  const document = new Node('#document');
  document.body = new Node('body'); document.append(document.body); document.readyState = 'complete';
  document.visibilityState = 'visible'; document.hasFocus = () => true;
  document.createElement = tag => new Node(tag);
  const root = new Node('main');
  if (mount) { root.dataset.passwordManager = ''; document.body.append(root); }
  const window = new Node('window');
  const requests = [], pending = [], timers = new Map(); let nextTimer = 0;
  if (nativeAvailable) window.cefQuery = options => {
    const request = JSON.parse(options.request); requests.push(request);
    if (responder) responder(request, options);
    else if (request.cmd === 'passwordSites') options.onSuccess(JSON.stringify({sites: [{site: metadata.origin, count: 2}]}));
    else pending.push({request, options});
  };
  const context = vm.createContext({window, document,
    setTimeout(fn, delay) { const id = ++nextTimer; timers.set(id, {fn, delay}); return id; },
    clearTimeout(id) { timers.delete(id); },
    localStorage: new Proxy({}, {get() { throw new Error('Password UI must not access localStorage'); }}),
    console: new Proxy({}, {get() { throw new Error('Password UI must not log'); }})});
  vm.runInContext(ui, context);
  const findButton = text => document.querySelectorAll('button').find(node => node.textContent === text);
  return {window, document, root, requests, pending, timers, findButton,
    click(text, trusted = true) { const node = findButton(text); assert.ok(node, `Missing button ${text}`); node.emit('click', {isTrusted: trusted}); },
    runTimers(delay) { for (const [id, timer] of [...timers]) if (timer.delay === delay) { timers.delete(id); timer.fn(); } }};
}

// Updated contract: site groups -> device grant -> account actions. There is no
// manual creation or renderer fill picker in this page; field fill is covered by
// password_browser.mjs (real Chromium events, mocked native bridge).
async function unlock(page) {
  await tick();page.document.querySelector('.pm-site').emit('click');
  assert.equal(page.pending[0].request.cmd,'passwordUnlockSite');
  page.pending.shift().options.onSuccess(JSON.stringify({session:'TEST_GRANT',expiresIn:60,credentials:[metadata]}));await tick();
}
test('manager initially shows site counts, never usernames or passwords',async()=>{
  const page=manager();await tick();assert.deepEqual(page.requests.map(x=>x.cmd),['passwordSites']);
  assert.ok(page.root.textContent.includes(metadata.origin));assert.ok(!page.root.textContent.includes(metadata.username));
  assert.equal(page.document.querySelector('.pm-count').textContent,'2');
  assert.equal(page.findButton('Add login'),undefined);assert.equal(page.findButton('Edit'),undefined);
  assert.doesNotMatch(ui,/innerHTML|localStorage[.[=]|sessionStorage[.[=]|console\.|navigator\.clipboard|__ROOTED_PREVIEW_RPC__/);
});
test('outside ROOTED the manager reports missing native connection without retrying secrets',async()=>{
  const page=manager({nativeAvailable:false});await tick();assert.ok(page.root.textContent.includes('Повторный ввод пароля не поможет'));assert.equal(page.requests.length,0);
});
test('synthetic site, reveal, copy and delete actions are ignored',async()=>{
  const page=manager();await tick();page.document.querySelector('.pm-site').emit('click',{isTrusted:false});assert.equal(page.requests.length,1);
  await unlock(page);for(const action of ['Показать','Копировать','Удалить'])page.click(action,false);assert.equal(page.requests.length,2);
});
test('device grant precedes account metadata; markup is rendered as text',async()=>{
  const page=manager();await unlock(page);assert.equal(page.pending.length,0);assert.ok(page.root.textContent.includes(metadata.username));assert.equal(page.document.querySelector('img'),null);
  assert.deepEqual(page.requests[1],{cmd:'passwordUnlockSite',site:metadata.origin,gesture:true});
});
test('reveal uses the grant, hides after 20 seconds and locks on blur',async()=>{
  const page=manager();await unlock(page);page.click('Показать');assert.deepEqual(page.pending[0].request,{cmd:'passwordReveal',id:metadata.id,revision:metadata.revision,session:'TEST_GRANT',gesture:true});
  page.pending.shift().options.onSuccess('{"password":"SENSITIVE_FIXTURE"}');await tick();assert.ok(page.root.textContent.includes('SENSITIVE_FIXTURE'));
  page.runTimers(20000);assert.ok(!page.root.textContent.includes('SENSITIVE_FIXTURE'));
  page.click('Показать');page.pending.shift().options.onSuccess('{"password":"SENSITIVE_FIXTURE"}');await tick();page.window.emit('blur');
  assert.equal(page.document.querySelector('.pm-card'),null);assert.ok(!page.root.textContent.includes('SENSITIVE_FIXTURE'));assert.equal(page.requests.at(-1).cmd,'passwordLock');
});
test('late reveal cannot restore credentials after locking or hiding',async()=>{
  const page=manager();await unlock(page);page.click('Показать');const pending=page.pending.shift();page.document.visibilityState='hidden';page.document.emit('visibilitychange');
  pending.options.onSuccess('{"password":"SENSITIVE_FIXTURE"}');await tick();assert.ok(!page.root.textContent.includes('SENSITIVE_FIXTURE'));assert.equal(page.document.querySelector('.pm-card'),null);
});
test('native failure never displays a stale password and allows retry',async()=>{
  const page=manager();await unlock(page);page.click('Показать');page.pending.shift().options.onFailure(-2,'Vault unavailable');await tick();
  assert.ok(page.root.textContent.includes('Vault unavailable'));assert.equal(page.findButton('Показать').disabled,false);
});
test('copy and delete contain identity, revision and grant but no plaintext',async()=>{
  const page=manager();await unlock(page);page.click('Копировать');assert.deepEqual(page.pending[0].request,{cmd:'passwordCopy',id:metadata.id,revision:metadata.revision,session:'TEST_GRANT',gesture:true});
  page.pending.shift().options.onSuccess('{"copied":true}');await tick();page.click('Удалить');assert.equal(page.pending.length,0,'deletion confirmation is still needed');
  const dialog=page.document.querySelector('dialog');dialog.querySelectorAll('button').find(x=>x.textContent==='Удалить').emit('click');
  assert.equal(page.pending[0].request.cmd,'passwordRemove');assert.equal(Object.hasOwn(page.pending[0].request,'password'),false);
});
test('grant expiration removes account metadata as well as secrets',async()=>{
  const page=manager();await unlock(page);page.runTimers(60000);assert.equal(page.document.querySelector('.pm-card'),null);assert.ok(!page.root.textContent.includes(metadata.username));
});
test('site search filters locally and old loads cannot replace new ones',async()=>{
  const replies=[],page=manager({responder(request,options){replies.push({request,options});}});
  page.click('Обновить');replies[1].options.onSuccess(JSON.stringify({sites:[{site:'https://new.test',count:1}]}));await tick();
  replies[0].options.onSuccess(JSON.stringify({sites:[{site:'https://stale.test',count:1}]}));await tick();assert.ok(page.root.textContent.includes('https://new.test'));assert.ok(!page.root.textContent.includes('https://stale.test'));
  const search=page.root.querySelector('input');search.value='absent';search.emit('input');assert.equal(page.requests.length,2);assert.equal(page.document.querySelector('.pm-site'),null);
});

// These are deliberately labeled source contracts. They do not substitute for
// executing the Windows/CEF native vault; no compiler/browser/network is used.
test('native source contract: DPAPI user scope, encrypted backup, exclusive lock and flushed atomic replacement', () => {
  const vault = storage.slice(storage.indexOf('class PasswordTransaction'), storage.indexOf('void ReadPasswordMetadata'));
  assert.match(vault, /CryptUnprotectData/); assert.match(vault, /CryptProtectData/);
  assert.doesNotMatch(vault, /CRYPTPROTECT_LOCAL_MACHINE|std::ios::trunc|CREATE_ALWAYS/);
  assert.match(vault, /GENERIC_READ \| GENERIC_WRITE,\s*0, nullptr, OPEN_ALWAYS/);
  assert.match(vault, /CopyFileW[\s\S]*?\.bak/);
  assert.ok(vault.indexOf('CopyFileW') < vault.indexOf('if (!Commit())'));
  assert.ok(vault.indexOf('CryptProtectData') < vault.indexOf('WriteFile'));
  assert.ok(vault.indexOf('FlushFileBuffers') < vault.indexOf('ReplaceFileW'));
  assert.match(vault, /GetLastError\(\) != ERROR_FILE_NOT_FOUND/);
  assert.match(vault, /no records have been discarded/);
  assert.match(vault, /root_->GetInt\("version"\) != 1/);
});

test('native source contract: importer merges exact triples, retains changed secrets, and metadata is an allowlist', () => {
  const merge = storage.slice(storage.indexOf('bool RootedStorage::StoreImportedPasswords'), storage.indexOf('bool RootedStorage::PasswordsJson'));
  assert.match(merge, /if \(!tx.Load\(\)\) return false/);
  assert.match(merge, /GetString\("url"\)[\s\S]*GetString\("username"\)[\s\S]*a.text == b.text/);
  assert.match(merge, /tx.rows\(\)->SetDictionary\(tx.rows\(\)->GetSize\(\), copy\)/);
  assert.doesNotMatch(merge, /rows\(\)->Clear|rows\(\)->Remove|SetSize\(0\)/);
  const listing = storage.slice(storage.indexOf('bool RootedStorage::PasswordsJson'), storage.indexOf('bool RootedStorage::PasswordMetadataById'));
  assert.doesNotMatch(listing, /GetString\("password"\)|SetString\("password"\)|SetDictionary\([^\n]*row\)/);
  assert.match(listing, /CefDictionaryValue::Create/);
  assert.match(storage, /row->GetString\("revision"\) != revision/);
  assert.match(storage, /if \(password\) row->SetString\("password", \*password\)/);
});

test('native source contract: gesture is not authorization; reveal, copy and fill require native confirmation', () => {
  assert.match(native, /MessageBoxW\(owner/); assert.match(native, /MB_DEFBUTTON2/);
  assert.match(native, /GetForegroundWindow/);
  assert.match(native, /frame->IsMain\(\)/);
  assert.match(native, /source_is_chrome != chrome_command/);
  assert.match(native, /SameBrowser\(browser, active\)/);
  assert.match(native, /rooted::PasswordCertificateAllowed\(ssl->IsSecureConnection\(\), static_cast<uint32_t>\(ssl->GetCertStatus\(\)\)\)/);
  const query = native.slice(native.indexOf('bool RootedPasswordManagerQuery'), native.indexOf('bool RootedPasswordManagerBrowserMessage'));
  assert.ok(query.indexOf('if (command == "passwordFill" && !Confirm(owner, action, meta))') < query.indexOf('RootedStorage::PasswordSecret'));
  assert.doesNotMatch(native, /ExecuteJavaScript|ShellExecute|std::cout/);
  const logger = native.slice(native.indexOf('bool PasswordReject('), native.indexOf('// Positive checkpoints'));
  assert.equal((native.match(/LOG\(/g)||[]).length,1);
  assert.match(logger,/LOG\(WARNING\) << "rooted\/password-manager: " << reason/);
  assert.doesNotMatch(logger,/username|password\.value|GetURL|document|token/);
  assert.match(native,/void PasswordNote\(const char\* reason\) \{ \(void\)PasswordReject\(reason\); \}/);
  for(const call of native.replace('void PasswordNote(const char* reason) { (void)PasswordReject(reason); }','').matchAll(/Password(?:Reject|Note)\(([^)]+)\)/g))
    assert.ok(call[1]==='const char* reason'||/^"[a-z-]+"$/.test(call[1]),'diagnostics accept fixed reason codes only');
  assert.match(native, /CanIncludeInClipboardHistory/); assert.match(native, /CanUploadToCloudClipboard/);
  assert.match(native, /GetClipboardSequenceNumber\(\) == sequence/);
});

test('native source contract: private IPC is token-bound, origin-bound, active-tab-bound and document-bound', () => {
  assert.match(native, /source != PID_RENDERER/); assert.match(native, /source != PID_BROWSER/);
  assert.match(native, /Pending\(\).find\(token\)/); assert.match(native, /Prepared\(\).find\(token\)/);
  assert.match(native, /SafeTarget\(owner, browser, active_browser, state.meta.origin, state.url, true, state.target_frame\)/);
  assert.match(native, /state.context->IsSame\(current\)/);
  assert.match(native, /PasswordURLsEqual\(frame->GetURL\(\), state.url\)/);
  assert.match(native, /GetTickCount64\(\) <= state.expires/);
  assert.match(native, /CefV8Value::CreateString\(password\)/);
  assert.doesNotMatch(fillSource, /\.submit\(|\.requestSubmit\(|fetch\(|XMLHttpRequest|cefQuery/);
});

test('source contract: username-only steps do not read or send an unused password', () => {
  assert.match(native, /needs_password && !RootedStorage::PasswordSecret/);
  assert.match(native, /current.revision!=state.meta.revision/);
  assert.match(native, /current.origin!=state.meta.origin/);
  assert.match(native, /current.username!=state.meta.username/);
  assert.match(native, /values->SetBool\(2,ok && state.needs_password\)/);
  assert.match(native, /state.needs_password \|\| secret.value.empty\(\)/);
});
