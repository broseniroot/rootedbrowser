// Structural wiring tests complement, not replace, production C++ fixtures.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
const read=f=>fs.readFileSync(new URL('../'+f,import.meta.url),'utf8');
const native=read('src/password_manager.cc'),shell=read('src/shell.cc');
test('generic native success is JSON and never an empty string',()=>{
 const start=shell.indexOf('bool UiCommandHandler::OnQuery(');
 const query=shell.slice(start,shell.indexOf('\n}\n',start)+3);
 assert.match(query,/callback->Success\("\{\}"\)/);assert.doesNotMatch(query,/callback->Success\(""\)/);
});
test('content lifecycle dispatch includes subframes without changing top-level tab URL',()=>{
 const address=shell.slice(shell.indexOf('void ContentClient::OnAddressChange('),shell.indexOf('void ContentClient::OnFaviconURLChange('));
 assert.ok(address.indexOf('RootedPasswordManagerAddressChanged(browser, frame')<address.indexOf('if (frame->IsMain())'));
 assert.match(address,/if \(frame->IsMain\(\)\) \{\s*shell_->OnUrl/);
 assert.match(shell,/RootedPasswordManagerLoadFinished\(browser, f, status/);
 assert.match(read('src/context_menu.cc'),/RootedPasswordManagerRequestSuggestion\(owner,browser,current->ActiveBrowser\(\),frame\)/);
});
test('fill dispatch binds native target frame and per-document context',()=>{
 assert.match(native,/fill.target_frame = state->frame/);
 assert.match(native,/state.target_frame->GetIdentifier\(\)!=frame->GetIdentifier\(\)/);
 assert.match(native,/it->second.context->IsSame\(state.context\)/);
 assert.match(native,/target_frame->SendProcessMessage\(PID_RENDERER, message\)/);
 assert.match(shell,/fill->SetString\("targetFrame", target->GetIdentifier\(\)\)/);
});
test('sibling frame key events cannot choose another document popup',()=>{
 const keys=native.slice(native.indexOf('if (name==kSuggestKey)'),native.indexOf('if (name==kSuggestOpen)'));
 assert.match(keys,/PopupDocuments\(\).at\(browser_id\)!=document/);
 assert.match(native,/std::map<std::string, std::shared_ptr<SaveDocument>>& SaveDocuments/);
 assert.ok(native.indexOf('    PruneSaveDocuments();')<native.indexOf('if (SaveDocuments().size()>=512)'));
});
