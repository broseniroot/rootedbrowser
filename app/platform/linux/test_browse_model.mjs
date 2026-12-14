// Run the generated Windows model and its worker over the actual in-memory
// Linux templates. No DOM, network, credentials or Chromium process required.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import vm from "node:vm";

const [policy, ui] = process.argv.slice(2);
const script = file => execFileSync(policy, [ui, "en-US", file], {encoding:"utf8"});
const files = Object.fromEntries(["omnibox-core.js", "browse.js", "omnibox-worker.js"]
  .map(name => [name, script(name)]));
const sandbox = vm.createContext({URL});
sandbox.self = sandbox;
let response;
sandbox.importScripts = file => {
  assert.ok(Object.hasOwn(files, file));
  vm.runInContext(files[file], sandbox, {filename:file});
};
sandbox.postMessage = message => { response = message; };
sandbox.importScripts("omnibox-worker.js");
const engine = sandbox.RootedOmniboxCore;
const query = (text, provider = "ddg") => {
  sandbox.onmessage({data:{type:"query", id:12, query:text, engine:provider, activeId:2}});
  assert.equal(response.id, 12);
  assert.ok(!response.rows.some(row => row.kind === "ai"));
  return response.rows;
};
sandbox.onmessage({data:{type:"sources", sources:{
  history:[{u:"https://history.test/", t:"History"}],
  bookmarks:[{u:"https://star.test/", t:"Star"}],
  tabs:[{id:1,url:"https://other.test/",title:"Other tab"}]
}}});
assert.equal(query("localhost:8899/page")[0].url, "http://localhost:8899/page");
assert.equal(query("https://site.test/address")[0].url, "https://site.test/address");
assert.equal(query("other").find(r => r.kind === "tab")?.tabId, 1);
assert.ok(query("star").some(r => r.kind === "bookmark"));
assert.ok(query("history").some(r => r.kind === "history"));
for (const id of ["ddg","google","bing","brave"]) {
  assert.equal(query("два слова", id)[0].url, engine.engines[id][1] + encodeURIComponent("два слова"));
}
for (const text of ["file:///local", "rooted://app/index.html", "data:text/plain,local",
                    "chrome://settings", "https://user:pass@example.test", "? private"]) {
  assert.equal(query(text).length, 0);
}
sandbox.onmessage({data:{type:"clear"}});
assert.equal(query("").length, 0);
console.log("PASS shared omnibox source ranking, providers and worker capability filter");
