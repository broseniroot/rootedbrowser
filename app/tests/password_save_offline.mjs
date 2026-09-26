// Current source/packaging contracts only. Runtime DOM coverage lives in
// password_browser.mjs; production C++ state/consent in password_native_offline.py.
// The retired embedded kSaveListener DOM model intentionally is not resurrected.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
// Compare source text, not checkout-specific Windows CRLF translation.
const read=name=>fs.readFileSync(new URL('../'+name,import.meta.url),'utf8').replace(/\r\n/g,'\n');
const native=read('src/password_manager.cc'),agent=read('ui-source/password-page-agent.js'),shell=read('src/shell.cc');
test('STATIC: embedded closure exactly matches the maintained production source',()=>{
  const header=read('src/password_agent.generated.h');
  const chunks=[...header.matchAll(/R"ROOTEDPAGE\(([\s\S]*?)\)ROOTEDPAGE"/g)].map(x=>x[1]);
  assert.ok(chunks.length);assert.equal(chunks.join(''),agent);assert.match(native,/context->Eval\(kPasswordPageAgent/);
});
test('STATIC: private listener does not persist, submit, log or expose a page bridge',()=>{
  assert.doesNotMatch(agent,/\.submit\(|\.requestSubmit\(|preventDefault\(|cefQuery|fetch\(|XMLHttpRequest|localStorage|sessionStorage|console\./);
  assert.doesNotMatch(agent,/window\.[A-Za-z_]+\s*=(?!=)/);assert.match(agent,/event\.isTrusted/);assert.match(agent,/value\.includes\('\\0'\)/);
});
test('STATIC: browser context/IPC wiring precedes generic fill routing',()=>{
  assert.match(read('src/rooted_app.h'),/RootedPasswordManagerContextCreated\(browser, frame, context\)/);
  const handler=native.slice(native.indexOf('bool RootedPasswordManagerBrowserMessage'),native.indexOf('bool RootedPasswordManagerRendererMessage'));
  assert.ok(handler.indexOf('SaveBrowserMessage(')<handler.indexOf('Pending().find'));
  assert.match(native,/source != PID_RENDERER/);assert.match(native,/source != PID_BROWSER/);
});
test('STATIC: consent is a native anchored popup with URL and lifetime revalidation',()=>{
  const consent=native.slice(native.indexOf('void OfferDocument('),native.indexOf('void RootedPasswordManagerBeforeBrowse'));
  assert.match(consent,/RootedPasswordSavePopup/);assert.match(consent,/offered_url=current/);assert.match(consent,/!PasswordURLsEqual\(url,offered_url\)/);
  assert.match(consent,/!state->live/);assert.match(consent,/state->Expired/);assert.match(consent,/SafeTarget/);
  assert.ok(consent.indexOf('if (!consent')<consent.indexOf('RootedStorage::SavePassword'));
  assert.match(consent,/SaveAccounts/);assert.match(consent,/identical/);
});
test('STATIC: site/account authentication does not restore manual password creation',()=>{
  const query=native.slice(native.indexOf('bool RootedPasswordManagerQuery'),native.indexOf('bool RootedPasswordManagerBrowserMessage'));
  assert.match(query,/command == "passwordAdd" \|\| command == "passwordEdit"/);assert.match(query,/Manual creation is disabled/);
  assert.match(query,/RootedVerifyDevice/);assert.match(query,/ManagerEpochs\(\)\[manager_id\] != epoch/);
  assert.ok(query.indexOf('!AuthorizedManager(')<query.indexOf('RootedStorage::PasswordSecret'));
});
test('STATIC: navigation and shutdown invalidate save/fill state',()=>{
  assert.match(shell,/RootedPasswordManagerAddressChanged\(browser, frame, url.ToString\(\)\)/);
  const close=shell.slice(shell.indexOf('void RootedShell::CloseAll()'),shell.indexOf('void RootedShell::DragWindow()'));
  assert.ok(close.indexOf('RootedPasswordManagerCancelForBrowser')<close.indexOf('CloseBrowser(true)'));
  assert.match(close,/browser_pool_[\s\S]*RootedPasswordManagerCancelForBrowser/);
  assert.match(native,/SaveTimeout[\s\S]*DropSave/);
});
