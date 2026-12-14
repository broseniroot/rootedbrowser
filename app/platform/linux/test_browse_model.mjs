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

// Execute the actual prepared strip handlers with deterministic 100 px tabs.
// No Win32 transport, DOM dependency or synthetic CEF event source is needed.
const app = script("app.js");
assert.doesNotThrow(() => new vm.Script(app));
assert.equal(app.includes("cmd:'beginTabDrag'"), false);
assert.equal(app.includes("cmd:'moveTabOut'"), false);
const start = app.indexOf("function tabMotion()");
const end = app.indexOf("// Private window", start);
const target = app.indexOf("document.addEventListener('pointerdown',e=>{if(e.button!==2)");
const afterTarget = app.indexOf("new ResizeObserver(", target);
assert.ok(start > afterTarget && end > start && afterTarget > target && target > 0);
const stripHandlers = app.slice(target, afterTarget) + app.slice(start, end);
function gestures() {
  const events = [], hooks = {}, children = [];
  const state = {active:1,tabs:[1,2,3].map(id => ({id}))};
  let captured = false, ghost = false;
  const listen = (type, f) => { hooks[type] = f; };
  const classList = {add(){},remove(){},toggle(){}};
  const tabViewport = {
    children, scrollLeft:0, addEventListener:listen,
    setPointerCapture() { captured = true; },
    hasPointerCapture() { return captured; },
    releasePointerCapture() { captured = false; },
    getBoundingClientRect: () => ({left:0,right:300,top:0,bottom:34}),
    insertBefore(chip, next) {
      assert.notEqual(next, chip);
      children.splice(children.indexOf(chip), 1);
      children.splice(next ? children.indexOf(next) : children.length, 0, chip);
    }
  };
  for (const {id} of state.tabs) children.push({
    dataset:{id}, classList, isConnected:true, focus(){}, setAttribute(){},
    get offsetLeft() { return children.indexOf(this) * 100; }, offsetWidth:100,
    getBoundingClientRect() { return {left:this.offsetLeft,top:0,width:100,height:34}; },
    closest(selector) { return selector === "#tabs .tab" ? this : null; },
    getAnimations:() => [],
    cloneNode: () => ({classList,style:{},setAttribute(){},removeAttribute(){},
                       querySelectorAll:() => [],getAnimations:() => [],remove(){ghost=false;}})
  });
  const env = vm.createContext({
    window:{RootedUI:{native:true}}, document:{addEventListener:listen,
      documentElement:{dataset:{motion:"none"}},body:{classList,append(){ghost=true;}}},
    matchMedia:() => ({matches:true}), verticalTabs:() => false, tabViewport,
    $:() => tabViewport, state, cmd:item => events.push(JSON.parse(JSON.stringify(item))),
    addEventListener:listen, innerWidth:300, innerHeight:90, requestAnimationFrame:() => 1,
    cancelAnimationFrame(){}, clearTimeout(){}, syncTabStrip(){}, render(){}, dragCtx:null
  });
  vm.runInContext(stripHandlers, env);
  const press = (index, x) => env.beginTabPress(point(x, children[index]), state.tabs[index], children[index]);
  function point(x, chip = children[0], y = 12) {
    return {pointerId:19,isPrimary:true,button:0,buttons:1,target:chip,clientX:x,clientY:y,
            screenX:x,screenY:y,preventDefault(){},stopPropagation(){}};
  }
  return {events, children, state, hooks, press, point,
          released:() => !captured && !ghost && env.dragCtx === null};
}
{
  const g = gestures();
  g.press(1, 130);
  g.hooks.pointermove(g.point(133));
  g.hooks.pointerup(g.point(133));
  assert.ok(g.released());
  assert.deepEqual(g.events, [{cmd:"activateTab",id:2,focus:true}]);
  g.hooks.pointerdown({...g.point(45),button:2});
  g.hooks.pointerdown({...g.point(45,{closest:() => null}),button:2});
  assert.deepEqual(g.events.slice(-2), [{cmd:"tabContextTarget",id:1},{cmd:"tabContextTarget",id:0}]);
}
for (const [i,x,drop,order] of [[0,15,215,[2,3,1]],[2,215,15,[3,1,2]],[0,15,115,[2,1,3]]]) {
  const g = gestures();
  g.press(i, x);
  g.hooks.pointermove(g.point(drop));
  g.hooks.pointerup(g.point(drop));
  assert.deepEqual(g.events, [{cmd:"activateTab",id:i+1,focus:false},{cmd:"reorderTabs",order}]);
  assert.deepEqual(g.children.map(c => c.dataset.id), order);
  assert.deepEqual(Array.from(g.state.tabs, t => t.id), order);
  assert.ok(g.released());
}
for (const reason of ["escape","blur","pointercancel","lostpointercapture","outside","release"]) {
  const g = gestures();
  g.press(0, 15);
  g.hooks.pointermove(g.point(210));
  if (reason === "escape") g.hooks.keydown({...g.point(210),key:"Escape"});
  else if (reason === "outside") g.hooks.pointerup(g.point(210, g.children[0], 81));
  else if (reason === "release") g.hooks.pointermove({...g.point(210), buttons:0});
  else g.hooks[reason](g.point(210));
  assert.ok(g.released());
  assert.deepEqual(g.events, [{cmd:"activateTab",id:1,focus:false}]);
  assert.deepEqual(g.state.tabs.map(t => t.id), [1,2,3]);
}
console.log("PASS shared strip click/target, both directions, skipped slots and six drag cancellation paths");
