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
assert.equal(query("rooted://settings")[0].url, "rooted://settings");
assert.equal(query("rooted://design")[0].url, "rooted://design");
assert.equal(query("other").find(r => r.kind === "tab")?.tabId, 1);
assert.ok(query("star").some(r => r.kind === "bookmark"));
assert.ok(query("history").some(r => r.kind === "history"));
for (const id of ["ddg","google","bing","brave"]) {
  assert.equal(query("два слова", id)[0].url, engine.engines[id][1] + encodeURIComponent("два слова"));
}
for (const text of ["file:///local", "rooted://app/index.html", "data:text/plain,local",
                    "chrome://settings", "rooted://app/error.html", "rooted://app/confirm.html", "rooted://settings#s-main", "rooted://design?file", "https://user:pass@example.test", "? private"]) {
  assert.equal(query(text).length, 0);
}
assert.equal(query("two words", "").length, 0);
assert.equal(query("two words", "unknown").length, 0);
assert.equal(query("https://fixture.test/", "")[0].url, "https://fixture.test/");
sandbox.onmessage({data:{type:"clear"}});
assert.equal(query("").length, 0);
console.log("PASS shared omnibox source ranking, providers and worker capability filter");

// Regress early Enter with actual generated controller + Linux bindings.
// Keep sources and provider acknowledgements outstanding until explicitly
// released. No HTTP request or real browser is involved.
const controller = script("omnibox.js");
const tick = () => new Promise(resolve => setImmediate(resolve));
function instantSearch(isPrivate) {
  const nodes = {}, requests = [], pending = {ranks:[]};
  function target() {
    const listeners = {};
    return {
      value:"",dataset:{},setAttribute(){},removeAttribute(){},add(){},append(){},replaceChildren(){},
      addEventListener(type, fn) { (listeners[type] ??= []).push(fn); },
      dispatchEvent(e) { for (const fn of listeners[e.type] || []) { fn(e); if (e.stopped) break; } },
      before(node) { nodes[node.id] = node; }, insertBefore(node){ nodes[node.id] = node; }, select(){},
      focus(){this.dispatchEvent({type:"focus"});},blur(){this.dispatchEvent({type:"blur"});}
    };
  }
  for (const id of ["omnibox","newtab","wincontrols","menubtn","url-wrap","reload","back","downloadsbtn","toolbar"])
    nodes[id] = target();
  const view = vm.createContext({
    ...target(), URL, clearTimeout, performance:{timeOrigin:1},
    requestAnimationFrame:fn=>{pending.frame=fn;return 1;},
    RootedI18n:{locale:"en-US",t:key=>key},
    Worker:class {
      postMessage(data) {
        if (data.type === "sources") this.index=engine.prepare(data.sources);
        if (data.type === "clear") this.index=[];
        if (data.type === "query") {
          const rows=engine.suggest({...data,index:this.index||[]});
          pending.ranks.push(() => this.onmessage({data:{id:data.id,rows}}));
        }
      }
    },
    location:{search:isPrivate ? "?private=1" : ""},
    Event:class {constructor(type){this.type=type;}}, Option:class {}, ResizeObserver:class {observe(){}},
    document:{...target(),body:target(),documentElement:{lang:"en-US",dataset:{rootedBrowse:"1"},toggleAttribute(){}},
      createElement:target,getElementById:id=>nodes[id]},
    RootedUI:{buttonIcon(){},toast(s){pending.notice=s;},json(d) {
      if (["settingsData","setSetting","omniboxSources"].includes(d.cmd))
        return new Promise(resolve => {pending[d.cmd] = resolve;});
      if (d.cmd === "omniboxPresent") pending.present=d;
      if (["navigate","newTab"].includes(d.cmd)) requests.push(JSON.parse(JSON.stringify(d)));
      return Promise.resolve({});
    }}
  });
  view.window=view;
  vm.runInContext(files["omnibox-core.js"],view);
  vm.runInContext(files["browse.js"],view);
  vm.runInContext(controller,view);
  const input=nodes.omnibox, picker=nodes["browse-engine"];
  nodes["url-wrap"].getBoundingClientRect=()=>({x:0,top:0,bottom:25,width:600,height:25});
  return {picker, pending, requests, input,
    backLabel(lang, tab) {
      view.document.documentElement.lang = lang;
      view.dispatchEvent({type:"rooted-native",detail:{type:"tabs",active:tab.id,tabs:[tab]}});
      return nodes.back.title;
    },
    notice(type) {
      view.dispatchEvent({type:"rooted-native",detail:{type}});
      return pending.notice;
    },
    session(lang, flags) {
      view.document.documentElement.lang = lang;
      view.dispatchEvent({type:"rooted-native",detail:{type:"settingsChanged",search:"ddg",...flags}});
      return nodes["browse-session"];
    },
    update(){view.dispatchEvent({type:"rooted-native",detail:{type:"libraryChanged"}});},
    choose(model, index) {view.RootedOmnibox.nativeEvent({type:"omniboxChoose",model,index});},
    down(){input.dispatchEvent({type:"keydown",key:"ArrowDown",preventDefault(){}});},
    confirm(search){view.dispatchEvent({type:"rooted-native",detail:{type:"settingsChanged",search}});},
    type(text){input.focus();input.value=text;input.dispatchEvent({type:"input"});},
    enter(altKey=false){input.dispatchEvent({type:"keydown",key:"Enter",altKey,preventDefault(){},
      stopImmediatePropagation(){this.stopped=true;}});}
  };
}
{
  const normal=instantSearch(false), isolated=instantSearch(true);
  const phrase="two words", literal="http://127.0.0.1:8111/test?q=literal";
  const action=(id,cmd)=>({cmd,engine:id,url:engine.searchUrl(phrase,id)});
  normal.type(phrase); normal.enter(); normal.enter(true);
  assert.equal(normal.requests.length,0);  // never guess DDG while awaiting settings
  normal.type(literal); normal.enter();
  assert.deepEqual(normal.requests.pop(),{cmd:"navigate",url:literal});
  await tick();
  isolated.confirm("ddg");
  normal.confirm("bing");
  normal.type(phrase); normal.enter();
  assert.deepEqual(normal.requests.pop(),action("bing","navigate"));
  await tick();
  normal.type(phrase);
  const oldRank = normal.pending.ranks.at(-1);
  normal.confirm("google"); normal.confirm("brave");
  oldRank();
  normal.pending.omniboxSources({engine:"ddg",online:false});
  normal.pending.settingsData({search:"google"});
  await tick();
  normal.enter(true);
  assert.deepEqual(normal.requests.pop(),action("brave","newTab"));
  await tick();
  normal.picker.value="bing";
  normal.picker.dispatchEvent({type:"change"});
  normal.type(phrase); normal.enter(true);
  assert.equal(normal.requests.length,0);
  normal.confirm("google"); // a newer authoritative window update wins
  normal.pending.setSetting({search:"bing"});
  await tick();
  normal.enter();
  assert.deepEqual(normal.requests.pop(),action("google","navigate"));
  isolated.type(phrase); isolated.enter(true);
  assert.deepEqual(isolated.requests.pop(),action("ddg","newTab"));
}
console.log("PASS confirmed Enter/Alt+Enter, literal URL, rapid change, late replies and isolated engine");
for (const [lang, saved, temporary, unavailable, privacy] of [
  ["en-US", /last-tab action are saved locally/, /Session only/, /only to this session/, /not anonymous/],
  ["ru-RU", /последней вкладки сохраняются/, /До закрытия/, /только в этом сеансе/, /не анонимно/]
]) {
  const normal = instantSearch(false), privateStrip = instantSearch(true);
  const flags = {localProfile:true, localUiPrefs:true, privateWindow:false};
  assert.match(normal.session(lang, flags).title, saved);
  assert.match(normal.session(lang, {...flags,localUiPrefs:false}).title, unavailable);
  assert.match(normal.session(lang, {...flags,localProfile:false}).textContent, temporary);
  assert.match(privateStrip.session(lang, flags).textContent, privacy);
  assert.doesNotMatch(privateStrip.session(lang, flags).title, saved);
}
console.log("PASS EN/RU strip distinguishes saved, temporary, unavailable and private UI preferences");

// A delayed worker answer, a late source snapshot and a stale popup click
// cannot reintroduce an entry removed by another window in this session.
for (const source of ["bookmarks", "history"]) {
  const row={u:"http://127.0.0.1:8001/local",t:"Fixture"};
  const q=instantSearch(false), other=instantSearch(true);
  q.confirm("bing"); q.type("fixture"); other.confirm("ddg"); other.type("fixture");
  const isolated=other.pending.omniboxSources;
  q.pending.omniboxSources({[source]:[row]});
  await tick();
  const oldRank=q.pending.ranks.at(-1);
  oldRank(); q.down(); q.pending.frame();
  const {model,rows,selected}=q.pending.present;
  assert.equal(rows[selected].url,row.u);
  q.update();
  const late=q.pending.omniboxSources;
  q.update();
  assert.notEqual(q.pending.omniboxSources,late);
  late({[source]:[row]}); await tick(); oldRank(); q.choose(model,selected);
  q.enter(true);  // the vanished selection must not become a search
  assert.deepEqual(q.requests,[]);
  assert.equal(q.input.value,"fixture");
  assert.equal(other.pending.omniboxSources,isolated);
  q.pending.omniboxSources({history:[],bookmarks:[]});
  await tick(); q.pending.ranks.at(-1)(); q.pending.frame();
  assert.ok(!q.pending.present.rows.some(r=>r.url===row.u));
  assert.notEqual(q.pending.present.model,model);
  q.down(); q.enter();
  assert.deepEqual(q.requests.pop(),{cmd:"navigate",engine:"bing",url:engine.searchUrl("fixture","bing")});
  await tick();
  // Blur intentionally retains the last model for a normal pointer click.
  // A subsequent library change must revoke that grace even when not editing.
  q.type("fixture"); q.pending.omniboxSources({[source]:[row]});
  await tick(); q.pending.ranks.at(-1)(); q.pending.frame();
  const prior=q.pending.present;
  assert.equal(prior.rows[1].url,row.u);
  q.input.blur(); q.update(); q.choose(prior.model,1);
  assert.deepEqual(q.requests,[]);
}
console.log("PASS live local suggestions, expired selection, delayed replies, click grace and isolation");

// Run the generated data-page closure against small DOM and transport doubles.
// Leave the first request outstanding to exercise out-of-order replies.
const libraryHTML=script("data.html");
const libraryFrom=libraryHTML.indexOf("  function action(icon, title, fn, extra =");
const libraryTo=libraryHTML.indexOf('  if (page === "settings") {',libraryFrom);
assert.ok(libraryFrom>0 && libraryTo>libraryFrom);
function deferred() {
  const state={};
  state.promise=new Promise((resolve,reject)=>Object.assign(state,{resolve,reject}));
  return state;
}
const libraryHint={detail:{type:"libraryChanged"}};
for (const tab of ["history","bookmarks"]) {
  const events={},fields={},reads=[],changes=[],first=deferred();
  const node=()=>({value:"",children:[],setAttribute(k,v){this[k]=v;},addEventListener(){},
    append(...items){this.children.push(...items);},appendChild(child){this.append(child);},
    replaceChildren(){this.children=[];}});
  const $=id=>fields[id]??=node();
  const row={u:"http://127.0.0.1:8010/fixture",t:"Fixture",at:1700000000};
  let marked=true;
  const R={
    json(d) {
      reads.push({...d});
      if(reads.length===1)return first.promise;
      return d.cmd==="historyList"?{v:[row]}:{b:marked?[row]:[]};
    },
    query(d){changes.push({...d});marked=d.cmd==="bookmarkAdd";},
    sectionActive(){},icon(){},empty(){},favicon:node,day:()=>1,time:()=>1,stamp:()=>1,
    hostOf:()=>"127.0.0.1",toast:msg=>assert.fail(msg)
  };
  const env=vm.createContext({page:"data",window:{},R,$,document:{createElement:node},
    URLSearchParams,location:{search:"?tab="+tab},clearTimeout,
    addEventListener:(event,fn)=>events[event]=fn});
  vm.runInContext('(()=>{'+libraryHTML.slice(libraryFrom,libraryTo)+'})();',env);
  const q=$("q"), list=$("list");
  q.value="Fixture";
  const at=new Date(row.at*1000);
  $("ftime").value=String(at.getHours()).padStart(2,"0")+":00";
  $("fdate").value=[at.getFullYear(),at.getMonth()+1,at.getDate()].map(x=>String(x).padStart(2,"0")).join("-");
  const filter=[$("fdate").value,$("ftime").value];
  const count=reads.length;
  events["rooted-native"]({detail:{type:"download"}});
  assert.equal(reads.length,count);
  events["rooted-native"](libraryHint);
  await tick();
  assert.equal(reads[count].q,q.value);
  assert.deepEqual([$("fdate").value,$("ftime").value],filter);
  assert.equal(list["aria-busy"],"false");
  const action=()=>list.children.at(-1).children.at(-1).children[0];
  const stale=action();
  first.resolve({v:[],b:[]});await tick();
  assert.equal(action(),stale);
  marked=false;events["rooted-native"](libraryHint);await tick();
  if(tab==="history")assert.equal(action()["aria-pressed"],"false");
  else assert.equal(list.children.length,0);
  await stale.onclick();
  assert.deepEqual(changes.pop(),{cmd:"bookmarkRemove",url:row.u});
  if(tab==="history"){
    await action().onclick();
    assert.deepEqual(changes.pop(),{cmd:"bookmarkAdd",url:row.u});
    assert.equal(action()["aria-pressed"],"true");
  }
  assert.equal(q.value,"Fixture");
  const clear=$("clearbtn");
  assert.equal(clear.hidden,tab!=="history");
  if(tab==="history"){
    const review=deferred();
    let prompts=0,toasts=0;
    R.toast=()=>++toasts;
    R.confirm=()=>{++prompts;return review.promise;};
    const first=clear.onclick(), repeated=clear.onclick();
    await tick();
    assert.equal(prompts,1);assert.deepEqual(changes,[]);
    review.resolve(false);await Promise.all([first,repeated]);
    assert.deepEqual(changes,[]);assert.equal(toasts,0);
    R.confirm=()=>{++prompts;return true;};
    await clear.onclick();
    assert.equal(prompts,2);assert.equal(toasts,1);
    assert.deepEqual(changes,[{cmd:"historyClear"}]);
  }
}
{
  const startPage=script("newtab.html");
  const from=startPage.indexOf("      let librarySequence = 0;");
  const to=startPage.indexOf("      function navigate(raw)",from);
  assert.ok(from>0 && to>from);
  const events={},reads=[],stats=[],note={};
  const env=vm.createContext({native:true,sourceSites:[],dataState:"",$:()=>note,
    cleanSite:s=>s,renderSites(){},renderStats:data=>stats.push(data),
    queryNative(d){assert.equal(d.cmd,"newtabData");reads.push(deferred());return reads.at(-1).promise;},
    addEventListener:(event,fn)=>events[event]=fn});
  vm.runInContext(startPage.slice(from,to)+"loadData();",env);
  events["rooted-native"](libraryHint);events["rooted-native"](libraryHint);
  reads[2].resolve({top:[],stats:{bookmarks:0,sites:0}});await tick();
  reads[1].reject(new Error("expired"));reads[0].resolve({top:[{}],stats:{bookmarks:1,sites:1}});
  await tick();
  assert.deepEqual(stats,[{bookmarks:0,sites:0}]);
  assert.equal(env.sourceSites.length,0);
  assert.equal(env.dataState,"ready");
  assert.equal(note.textContent,"");
}
console.log("PASS generated library updates: filter retention, stale deletes/stars and late New Tab replies");

// Execute the actual prepared strip handlers with deterministic 100 px tabs.
// No Win32 transport, DOM dependency or synthetic CEF event source is needed.
const app = script("app.js");
assert.doesNotThrow(() => new vm.Script(app));
assert.equal(app.includes("cmd:'beginTabDrag'"), false);
assert.equal(app.includes("cmd:'moveTabOut'"), false);
// Use the delivered strip's handlers and native snapshot update. Two
// presses before the next frame can both see a two-tab strip even though
// the second close now needs confirmation. Cancel must not hide the survivor.
{
  function part(from, to) {
    const i = app.indexOf(from), j = app.indexOf(to, i + 1);
    assert.ok(i >= 0 && j > i, from);
    return app.slice(i, j);
  }
  const back = part('$("back").onclick', '$("forward").onclick');
  for (const privateWindow of [false,true]) {
    const home = {id:8,url:"rooted://app/newtab.html",canBack:true};
    const web = {id:7,url:"https://site.test/private",canBack:true};
    const state = {active:8,tabs:[web,home]}, commands=[], button={};
    vm.runInNewContext(back, {state,$:id=>{assert.equal(id,"back");return button;},
      cmd:d=>commands.push(JSON.parse(JSON.stringify(d)))});
    button.onclick({isTrusted:false}); button.onclick();
    home.canBack=false; button.onclick({isTrusted:true});
    home.canBack=true; state.active=9; button.onclick({isTrusted:true});
    assert.deepEqual(commands,[]);
    state.active=8; button.onclick({isTrusted:true});
    state.active=7; button.onclick({isTrusted:true});
    assert.deepEqual(commands,[{cmd:"back",id:8},{cmd:"back",id:7}]);
    const strip=instantSearch(privateWindow);
    for(const [lang,once,refused,busy] of [
      ["ru-RU",/формы и прокрутка/,/повторять запрос/,/окончания загрузки/],
      ["en-US",/forms and scroll position/,/replaying a request/,/Wait for the download/]]) {
      assert.match(strip.backLabel(lang,home),once);
      assert.match(strip.notice("homeUnavailable"),refused);
      assert.match(strip.notice("keepDownload"),busy);
      assert.doesNotMatch(strip.backLabel(lang,web),once);
    }
  }
  console.log("PASS EN/RU Home: one-step Back label, trusted clicks, no renderer URL, safe refusal messages");
  const close = part("function closeTab(t, chip)", "// Suggestion selection");
  const click = part("    x.onclick = (e) => {", "    if (fresh) d.append");
  const middle = part("    d.onauxclick = e =>", "    renderedChips.set");
  const keyboard = part('    } else if (k === "w") {', '    } else if (k === "l") {');
  const update = part("    state.active = ev.active;", "    refreshShields();");
  const visible = app.split("\n").find(line => line.includes("const visible = state.tabs.filter("));
  for (const handler of ["x", "middle", "keyboard"]) {
    const calls = [], pending = new Set(), state = {tabs:[{id:1}, {id:2}]};
    const ctx = vm.createContext({state, closingTabIds:pending, scheduleRender(){},
      window:{RootedUI:{query(d) { calls.push([d.cmd, d.id]); return Promise.resolve("{}"); }}},
      e:{button:1,preventDefault(){},stopPropagation(){}},x:{},d:{}});
    vm.runInContext(close,ctx);
    function press(tab) {
      state.active = tab.id;
      ctx.t = tab;
      vm.runInContext(handler === "x" ? click + "x.onclick(e)" :
        handler === "middle" ? middle + "d.onauxclick(e)" :
        'if (false) { ' + keyboard.replace('k === "w"', "true") + ' }',ctx);
    }
    function snapshot(ids) {
      ctx.ev = {tabs:ids.map(id => ({id})),active:ids.at(-1)};
      return Array.from(vm.runInContext("{ " + update + visible + " visible.map(t=>t.id); }",ctx));
    }
    // Kept download source: no optimistic disappearance (including before
    // the native promise resolves), no adjacent chip moving under the user.
    press(state.tabs[0]); press(state.tabs[0]);
    assert.deepEqual(calls,[["closeTab",1]]);
    assert.deepEqual([...pending],[1]);
    assert.deepEqual(snapshot([1,2]),[1,2]);
    await Promise.resolve();  // success with the original two tabs still live
    assert.equal(pending.size,0);
    assert.deepEqual(snapshot([1,2]),[1,2]);
    calls.length=0;
    press(state.tabs[0]); press(state.tabs[1]);
    assert.deepEqual(calls,[["closeTab",1],["closeTab",2]]);
    assert.deepEqual([...pending],[1,2]);
    assert.deepEqual(snapshot([2]),[2]);
    assert.equal(pending.size,0);
    press(state.tabs[0]);  // still visible after cancellation
    assert.deepEqual(calls[2],["closeTab",2]);
    assert.equal(pending.size,0);
    assert.deepEqual(snapshot([2]),[2]);
    assert.deepEqual(snapshot([3]),[3]);  // successful replacement instead
  }
}
console.log("PASS shared close button, middle click and Ctrl+W: pending downloads keep their chip and retry after the native reply");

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
    return {isTrusted:true,pointerId:19,isPrimary:true,button:0,buttons:1,target:chip,clientX:x,clientY:y,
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
{
  const g = gestures();
  g.press(1, 130);
  g.hooks.pointerup({...g.point(130), isTrusted:false});
  assert.ok(g.released() && !g.events.length);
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

// No startup demand, rerender, keyboard preview or late reply opens a
// saved site. Only an explicit action carries the native one-tab ticket.
for (const lang of ["en-US", "ru-RU"]) for (const card of [false,true]) {
  function mount() {
    const calls = [], responses = [], events = {};
    const nodes = Object.fromEntries(["sessionTitle", "sessionHint", "sessionSites", "sessionHosts",
      "count", "countWord", "no", "yes"].map(id => [id, {
      disabled:true, textContent:"", children:[],
      append(n) { this.children.push(n); }, replaceChildren() { this.children=[]; },
      focus() { if (!this.disabled) document.activeElement = this; }
    }]));
    const document = {documentElement:{dataset:{rootedBrowse:"1",rootedTabLimit:"12"},lang},
      body:{dataset:{rootedSession:"1"},toggleAttribute(k,v){ this[k]=v; }},
      getElementById: k => nodes[k], createElement(tag) { assert.equal(tag,"span"); return {}; }};
    const R = {json(query) {
      calls.push({...query});
      const answer = deferred();
      responses.push(answer);
      return answer.promise;
    }};
    vm.runInNewContext(files["browse.js"], {document,window:{RootedUI:R},
      addEventListener(k,f) { events[k]=f; }});
    const reply = async value => { responses.shift().resolve(value); await tick(); };
    const key = (key, extra={}) => events.keydown({key,isTrusted:true,preventDefault(){},...extra});
    return {nodes,calls,responses,events,reply,document,key};
  }
  const data={ticket:7,placeholder:card,available:true,count:card?1:3,sites:[{host:"fixture.test"}]};
  const trusted={isTrusted:true};
  for (const invalid of [{ticket:0},{ticket:"7"},{ticket:2147483648},{count:13},{count:0},
                         {sites:[{host:"https://fixture.test/path"}]},{sites:[{host:"image(x)"}]},
                         {sites:[{host:"test",src:"abc"}]},{available:false},{url:"private-path"}]) {
    const ui=mount();
    await ui.reply({...data,...invalid});
    ui.nodes.yes.onclick(trusted); ui.nodes.no.onclick(trusted); ui.key("Escape");
    assert.ok(ui.nodes.yes.disabled && ui.nodes.no.disabled);
    assert.deepEqual(ui.calls,[{cmd:"sessionInfo"}]);
  }
  for (const yes of [false,true]) {
    const ui=mount();
    const {calls,nodes,key,events,document,responses}=ui;
    const {yes:accept,no}=nodes;
    assert.deepEqual(calls,[{cmd:"sessionInfo"}]);
    accept.onclick(trusted);
    await ui.reply(data);
    assert.equal(document.body["data-saved-tab"],card);
    assert.equal(document.activeElement,card?undefined:no);
    assert.equal(nodes.sessionSites.children.length,card?0:1);
    assert.equal(card?nodes.sessionTitle.textContent:nodes.sessionHosts.textContent,
      card?"fixture.test":" · fixture.test");
    assert.ok(!accept.disabled && !no.disabled);
    accept.onclick({isTrusted:false});no.onclick({isTrusted:false});
    if (card) { key("Escape"); key("Enter"); (yes?accept:no).focus(); }
    else if (yes) key("Tab");
    key("Enter",{isTrusted:false});key("Enter",{repeat:true});key("Enter",{isComposing:true});
    key("Enter",{altKey:true});key("Enter",{ctrlKey:true});
    assert.equal(calls.length,1);
    assert.equal(document.activeElement,yes?accept:no);
    events["rooted-locale"]();
    const late=responses.shift();
    key(card||yes?"Enter":"Escape");
    key("Enter");accept.onclick(trusted);no.onclick(trusted);
    assert.deepEqual(calls,[{cmd:"sessionInfo"},{cmd:"sessionInfo"},
      {cmd:card?(yes?"openSavedTab":"closeSavedTab"):(yes?"restoreSession":"discardSession"),ticket:7}]);
    late.resolve(data); await tick();
    assert.ok(accept.disabled && no.disabled);
    await ui.reply({});
    if (card&&!yes) {
      assert.deepEqual(calls.at(-1),{cmd:"sessionInfo"});
      await ui.reply(data);
      assert.ok(!accept.disabled);
    } else assert.equal(calls.length,3);
  }
  const ui=mount();
  await ui.reply(data);
  ui.events["rooted-locale"]();
  const old=ui.responses.shift();
  ui.events["rooted-native"]({detail:{type:"settingsChanged"}});
  await ui.reply(card?{...data,available:false,sites:[]}:{...data,ticket:8});
  old.resolve(data); await tick();
  ui.nodes.yes.onclick(trusted);
  assert.ok(ui.nodes.yes.disabled);
  assert.equal(ui.nodes.no.disabled,!card);
  assert.ok(ui.calls.every(c=>c.cmd==="sessionInfo"));
}
console.log("PASS saved tabs: EN/RU consent, host-only previews, stale, repeated and hidden activation");

// A file never enters the renderer. The trusted controller gets inert rows
// from native code, and can echo only the pending one-use ticket.
for (const lang of ["en-US", "ru-RU"]) {
  const events = {}, fields = {}, requests = [], replies = [];
  const node = () => ({
    children:[], hidden:false, disabled:true, textContent:"",
    focus(){document.activeElement=this;}, append(...children){this.children.push(...children);},
    replaceChildren(){this.children=[];},
    set innerHTML(_){assert.fail("Import preview must be text-only");}
  });
  for (const id of ["importHtml","importStart","importCancel","pageSubtitle","importNotice",
                    "importSummary","importBrowsers","importResult"]) fields[id] = node();
  const document = {
    documentElement:{lang,dataset:{rootedBrowse:"1"}}, hidden:false,
    getElementById:id=>fields[id], body:{dataset:{rootedImport:"1"}},
    createElement(tag){assert.ok(["ol","li","bdi","code"].includes(tag));return node();},
    addEventListener(k,v){events[k]=v;}
  };
  const notify = (type="bookmarkImportChanged") => events["rooted-native"]({detail:{type}});
  const R = {json(query) {
    requests.push({...query});
    const response = deferred();
    replies.push(response);
    return response.promise;
  }};
  const reply = async data => {replies.shift().resolve(data); await tick();};
  vm.runInNewContext(files["browse.js"],{URL, document, window:{RootedUI:R},
    addEventListener(k,v){events[k]=v;}});
  const {importHtml:pick,importStart:start,importCancel:cancel,importBrowsers:list,
         importResult:result,importNotice:notice,importSummary:summary} = fields;
  const trusted = {isTrusted:true};
  const rows = [{title:"<img src='https://unused.test/'>",url:"https://one.test/?q=a&b=c"},
                {title:"",url:"http://two.test/"}];
  const preview = {phase:"preview",ticket:9,rows,duplicates:3,skipped:4,excess:5};
  assert.deepEqual(requests,[{cmd:"importStatus"}]);
  assert.ok(start.disabled && pick.disabled && cancel.disabled);
  await reply({phase:"idle"});
  assert.ok(!pick.disabled && start.hidden && cancel.hidden);
  pick.onclick({isTrusted:false}); start.onclick(trusted);
  document.hidden=true; pick.onclick(trusted); document.hidden=false;
  assert.equal(requests.length,1);
  pick.onclick(trusted); pick.onclick(trusted);
  assert.deepEqual(requests.slice(1),[{cmd:"importBookmarksHtml"}]);
  await reply({});
  assert.deepEqual(requests.at(-1),{cmd:"importStatus"});
  await reply({phase:"choosing",ticket:9});
  assert.ok(pick.disabled && start.disabled && cancel.disabled);
  notify(); await reply({phase:"reading",ticket:9});
  assert.ok(pick.disabled && start.disabled && !cancel.disabled);
  notify(); await reply(preview);
  assert.ok(pick.disabled && !start.disabled && !start.hidden && !cancel.disabled && !cancel.hidden);
  assert.equal(document.activeElement,cancel);
  assert.deepEqual(summary.textContent.match(/\d+/g),["2","3","4","200","5"]);
  assert.equal(list.children.length,1);
  for (const [i,row] of rows.entries()) {
    const [name,site] = list.children[0].children[i].children;
    assert.equal(name.textContent,row.title || row.url);
    assert.equal(site.textContent,row.url);
    assert.equal(site.dir,"ltr");
  }
  const count = requests.length;
  start.onclick({isTrusted:false});cancel.onclick({isTrusted:false});
  let prevented = 0;
  for (const key of ["Enter"," ","Escape"])
    events.keydown({...trusted,key,repeat:true,preventDefault(){++prevented;}});
  assert.equal(prevented,3);
  assert.equal(requests.length,count);
  notify(); // outstanding status before cancellation must not resurrect a preview
  events.keydown({...trusted,key:"Escape",preventDefault(){}});
  assert.deepEqual(requests.at(-1),{cmd:"importCancel",ticket:9});
  await reply(preview); await reply({});
  assert.ok(!pick.disabled && start.disabled && !list.children.length);
  for (const data of [{phase:"busy"},{phase:"failed"},{...preview,rows:[]},
                      {...preview,ticket:0},{...preview,skipped:1000},{...preview,duplicates:-1},
                      {...preview,rows:Array(201).fill(rows[0])},
                      ...["file:///hidden","javascript:alert(1)","https://a:b@one.test/","data:text/plain,x"]
                        .map(url=>({...preview,rows:[{url,title:"unexpected"}]}))]) {
    notify(); await reply(data);
    assert.ok(!notice.hidden && start.disabled && !list.children.length);
  }
  notify(); await reply(preview);
  notify(); notify("bookmarkImportInvalid");
  await reply(preview);
  assert.ok(start.hidden && !notice.hidden && !list.children.length);
  notify(); document.hidden=true; events.visibilitychange(); await reply(preview);
  assert.ok(start.disabled && pick.disabled && !list.children.length);
  document.hidden=false; events.visibilitychange(); await reply({phase:"idle"});
  pick.onclick(trusted); await reply({}); await reply({...preview,ticket:10});
  start.onclick(trusted); start.onclick(trusted); cancel.onclick(trusted);
  assert.deepEqual(requests.filter(x=>x.cmd==="importConfirm"),[{cmd:"importConfirm",ticket:10}]);
  await reply({added:2});
  assert.ok(!result.hidden && !pick.disabled && start.hidden && !list.children.length);
  assert.ok(result.textContent.startsWith(lang==="ru-RU"?"Добавлено закладок: 2":"Bookmarks added: 2"));
  assert.equal(replies.length,0);
  for (const query of requests) {
    const hasTicket = ["importConfirm","importCancel"].includes(query.cmd);
    assert.ok(hasTicket || ["importStatus","importBookmarksHtml"].includes(query.cmd));
    assert.deepEqual(Object.keys(query),hasTicket?["cmd","ticket"]:["cmd"]);
  }
}
console.log("PASS HTML bookmark chooser: profile gate, inert rows, Escape, stale/late replies, one approval");

// A first run is one local view, not a normal tab or a settings page.
// Exercise form events against delayed replies without a native window.
for (const lang of ["en-US", "ru-RU"]) for (const persistent of [false, true]) {
  const other = lang === "en-US" ? "ru-RU" : "en-US";
  const calls = [], responses = [], preview = [], elements = [];
  const nodes = Object.fromEntries(["Wizard", "Form", "Choices", "Themes", "Next", "Back",
    "Cancel", "Retry", "Progress", "Preview", "Greeting", "Date", "Error", "Title", "Hint"].map(id => [
    "welcome" + id, {hidden: true, dataset: {}, textContent: "",
      setAttribute(k,v) { this[k] = v; }, removeAttribute(k) { delete this[k]; },
      querySelectorAll: () => [], querySelector() { return this; },
      addEventListener(k,v) { this[k] = v; },
      focus() { if (!this.disabled) document.activeElement = this; }}
  ]));
  const {welcomeForm: form, welcomeNext: next, welcomeBack: back, welcomeCancel: cancel,
    welcomeRetry: retry, welcomeChoices: choices, welcomeThemes: themes, welcomeError: error} = nodes;
  elements.push(choices, themes, cancel, next, back, retry);
  form.elements = Object.assign(elements, {locale: {value:lang}, theme: {value:"dark"}});
  const document = {documentElement:{dataset:{rootedBrowse:"1"},lang},
    body:{dataset:{rootedFirstRun:"1"}}, getElementById:k=>nodes[k]};
  const R = {json(query) {
    calls.push(JSON.parse(JSON.stringify(query)));
    const answer = deferred();
    responses.push(answer);
    return answer.promise;
  }};
  const i18n = {locale:lang, t:k=>k, tFor:(l,k)=>l+k,
    setLocale(l) { this.locale = document.documentElement.lang = l; }};
  const design = {loaded:()=>true, get:()=>({appearance:{theme:preview.at(-1) || "dark",accent:"ice"}}),
    preview(d) { assert.equal(d.appearance.accent,"ice"); preview.push(d.appearance.theme); }};
  vm.runInContext(files["browse.js"], vm.createContext({document,
    window:{RootedUI:R,RootedI18n:i18n,RootedDesign:design}}));
  const event = {isTrusted:true,submitter:next,preventDefault(){this.prevented=true;}};
  const reply = async value => { responses.shift().resolve(value); await tick(); };
  const state = {step:"language",locale:lang,theme:"dark",revision:1,
    localProfile:persistent,localAppearance:false};
  assert.deepEqual(calls,[{cmd:"welcomeStatus"}]);
  await reply({...state,locale:"unknown"});
  assert.ok(!error.hidden && !retry.hidden && next.hidden);
  retry.onclick(event);
  retry.onclick(event);
  assert.equal(calls.length,2);
  await reply(state);
  assert.equal(document.activeElement,choices);
  assert.ok(!cancel.hidden && !next.hidden && back.hidden && themes.hidden && !choices.hidden);
  const fake={...event,isTrusted:false};
  form.onsubmit(fake);
  cancel.onclick(fake);
  assert.ok(fake.prevented && calls.length===2);
  const repeated={...event,key:"Enter",target:{type:"radio"},repeat:true};
  form.keydown(repeated);
  assert.ok(repeated.prevented && calls.length===2);
  const dbl={...event,detail:2,target:{closest:()=>next},stopPropagation(){this.stopped=true;}};
  form.click(dbl);
  assert.ok(dbl.prevented && dbl.stopped);
  elements.locale.value=other;
  choices.onchange();
  assert.equal(nodes.welcomePreview.lang,other);
  assert.equal(document.documentElement.lang,lang);
  form.keydown({...repeated,repeat:false});
  form.onsubmit(event);
  cancel.onclick(event);
  assert.ok(calls.length===3 && next.disabled && cancel.disabled);
  assert.deepEqual(calls.at(-1),{cmd:"welcomeNext",locale:other,revision:1});
  // A delayed or lost acknowledgement can leave native state ahead. Retry
  // reads the current step, never replays a mutation or guesses a revision.
  responses.shift().reject(new Error("lost reply"));
  await tick();
  assert.ok(!error.hidden && !retry.hidden && next.hidden);
  retry.onclick(event);
  assert.deepEqual(calls.at(-1),{cmd:"welcomeStatus"});
  await reply({...state,step:"theme",revision:2,locale:other});
  assert.equal(document.activeElement,themes);
  assert.equal(document.documentElement.lang,other);
  assert.match(nodes.welcomeHint.textContent,/session only|этом сеансе/);
  elements.theme.value="light";
  themes.onchange();
  assert.equal(preview.at(-1),"light");
  back.onclick(event);
  assert.deepEqual(calls.at(-1),{cmd:"welcomeBack",revision:2});
  await reply({...state,revision:3,locale:other});
  assert.equal(preview.at(-1),"dark");
  form.onsubmit(event);
  await reply({...state,step:"theme",revision:4,locale:other});
  elements.theme.value="system";
  themes.onchange();
  if (persistent) form.onsubmit(event); else cancel.onclick(event);
  assert.deepEqual(calls.at(-1),persistent ? {cmd:"welcomeDone",theme:"system",revision:4}
                                           : {cmd:"welcomeCancel",revision:4});
  await reply({});
  form.onsubmit(event);
  cancel.onclick(event);
  assert.equal(calls.length,7);
  assert.ok(next.disabled && cancel.disabled && !responses.length);
}
console.log("PASS first run: EN/RU, preview, back, retry, duplicate submit, cancellation and finish");

// The close prompt starts inert. A delayed acknowledgment for the previous
// snapshot must never activate a question with different consequences.
for (const locale of ["en-US", "ru-RU"]) {
  const listeners = {}, pending = [], calls = [];
  const nodes = Object.fromEntries(["no", "yes", "downloadsNote", "downloads", "count",
    ".popup-body", ".popup-copy h1", ".popup-copy p"].map(id => [id, {
      disabled:true, setAttribute(name,value) { this[name] = value; },
      focus() { if (!this.disabled) document.activeElement = this; },
      addEventListener(type,handler) { this[type] = handler; }
    }]));
  const document = {
    documentElement:{dataset:{rootedBrowse:"1",rootedTabLimit:"12"},lang:locale},
    body:{dataset:{rootedConfirm:"1"}},
    getElementById:key=>nodes[key],querySelector:key=>nodes[key]
  };
  document.activeElement = document.body;
  const R = {query:message => {
    calls.push(JSON.parse(JSON.stringify(message)));
    return new Promise((resolve,reject) => pending.push({resolve,reject}));
  }};
  vm.runInContext(files["browse.js"], vm.createContext({document,window:{RootedUI:R},
    addEventListener:(type,f)=>listeners[type]=f}));
  const {no,yes} = nodes;
  const key = (key,repeat=false,isTrusted=true) =>
    listeners.keydown({key,repeat,isTrusted,preventDefault(){}});
  const show = (ticket,count=2,downloads=0,lastTab=false) => listeners["rooted-native"]({
    detail:{type:"confirmClose",ticket,count,downloads,lastTab,url:"https://ignored.test/",path:"secret-name"}});
  const visible = async (...args) => {
    const shown = show(...args);
    pending.at(-1).resolve("{}");
    await shown;
    assert.equal(no.disabled || yes.disabled, false);
    assert.equal(document.activeElement, no);
  };
  assert.equal(nodes[".popup-body"].role,"alertdialog");
  assert.equal(nodes[".popup-copy h1"].textContent,locale === "en-US" ? "Close this window?" : "Закрыть это окно?");
  await yes.click({isTrusted:true});
  for (const data of [[0],[1,1],[1,1,0,"true"],[1,2,1,true],[1,0,1],[1,13],[1,2,-1],[1,2,"3"],[1,2.5],[true]])
    await show(...data);
  assert.equal(calls.length,0);
  const obsolete = show(1,2);
  const current = show(2,1,2);
  pending[0].resolve("{}");
  await obsolete;
  assert.equal(yes.disabled && no.disabled,true);
  key("Enter");
  assert.equal(calls.length,2);
  pending[1].resolve("{}");
  await current;
  assert.equal(document.activeElement,no);
  assert.equal(nodes.downloadsNote.hidden,false);
  assert.equal(nodes.downloads.textContent,"2");
  assert.equal(nodes.count.textContent,"1");
  await yes.click({isTrusted:false});
  key("Enter",false,false);
  key("Enter",true);
  assert.equal(calls.length,2);
  key("Enter");
  await yes.click({isTrusted:true});
  assert.deepEqual(calls.at(-1),{cmd:"closeNo",ticket:2});
  assert.equal(calls.length,3);
  await visible(3,3);
  assert.equal(nodes.downloadsNote.hidden,true);
  await show(2,2,2);
  assert.equal(nodes.count.textContent,"3");
  key("Tab"); assert.equal(document.activeElement,yes);
  key("Escape");
  assert.deepEqual(calls.at(-1),{cmd:"closeNo",ticket:3});
  await visible(4);
  key("Tab"); key("Tab");
  assert.equal(document.activeElement,no);
  key("Tab"); key("Enter",true);
  for (const modifier of ["ctrlKey", "altKey", "metaKey"])
    listeners.keydown({key:"Enter", isTrusted:true, [modifier]:true, preventDefault(){}});
  assert.deepEqual(calls.at(-1),{cmd:"confirmPresented",ticket:4});
  key("Enter");
  assert.deepEqual(calls.at(-1),{cmd:"closeYes",ticket:4});
  const next = show(5,4,1);
  pending.at(-2).reject(new Error("stale"));
  await Promise.resolve();
  assert.equal(yes.disabled,true);
  pending.at(-1).resolve("{}");
  await next;
  assert.equal(document.activeElement,no);
  const once = yes.click({isTrusted:true});
  await no.click({isTrusted:true});
  assert.deepEqual(calls.at(-1),{cmd:"closeYes",ticket:5});
  pending.at(-1).reject(new Error("inactive"));
  await once;
  assert.equal(document.activeElement,no);
  await Promise.resolve();
  document.documentElement.lang = locale === "en-US" ? "ru-RU" : "en-US";
  listeners["rooted-locale"]();
  assert.equal(nodes[".popup-copy h1"].textContent,locale === "ru-RU" ? "Close this window?" : "Закрыть это окно?");
  const cancel = no.click({isTrusted:true});
  pending.at(-1).resolve("{}");
  await cancel;
  assert.deepEqual(calls.at(-1),{cmd:"closeNo",ticket:5});
  await visible(6,1,0,true);
  assert.equal(nodes.count.textContent,"1");
  assert.equal(nodes.downloadsNote.hidden,true);
  key("Enter");
  assert.deepEqual(calls.at(-1),{cmd:"closeNo",ticket:6});
  await visible(7,1,1,true);
  assert.equal(nodes.downloadsNote.hidden,false);
  key("Tab");
  key("Enter");
  assert.deepEqual(calls.at(-1),{cmd:"closeYes",ticket:7});
  assert.equal(yes.disabled && no.disabled,true);
  for (const node of Object.values(nodes))
    assert.doesNotMatch(node.textContent || "",/secret-name|ignored|https:/);
  for (const call of calls) assert.deepEqual(Object.keys(call).sort(),["cmd","ticket"]);
}
console.log("PASS close prompt: EN/RU, default cancel, focus loop, repeat, stale replies, no private data");

// A reused card must never arm an older retry after the visible tab has
// changed. Exercise the actual Linux controller with deferred native replies.
for (const locale of ["en-US", "ru-RU"]) {
  const listeners = {}, pending = [], calls = [];
  const nodes = Object.fromEntries(["pageError", "errorIcon", "errorTitle", "errorDescription",
    "errorCode", "errorDetails", "errorRetry"].map(id => [id, {dataset:{}}]));
  const retry = nodes.errorRetry;
  const document = {
    documentElement:{dataset:{rootedBrowse:"1"},lang:locale}, body:{dataset:{rootedError:"1"}},
    getElementById:key => nodes[key],hasFocus:()=>true
  };
  document.activeElement = document.body;
  retry.disabled = true;
  retry.focus = () => document.activeElement = retry;
  const on = (type, callback) => listeners[type] = callback;
  retry.addEventListener = on;
  const R = {query:message => {
    calls.push(JSON.parse(JSON.stringify(message)));
    return new Promise((resolve,reject) => pending.push({resolve,reject}));
  }};
  vm.runInContext(files["browse.js"], vm.createContext({document,window:{RootedUI:R},addEventListener:on}));
  const show = (ticket, code, kind) => listeners["rooted-native"]({
    detail:{type:"pageError",ticket,code,kind,url:"https://redacted.test/",text:"untrusted diagnostic"}});
  const click = isTrusted => listeners.click({isTrusted});
  await click(true);
  await show(0, -105, "dns");
  await show(1, 200, "connection");
  await show(1, -202, "tls");
  assert.equal(calls.length, 0);
  const old = show(1, -105, "dns");
  const fresh = show(2, -324, "connection");
  assert.equal(nodes.errorTitle.textContent, locale === "ru-RU" ? "Не удалось подключиться" : "Couldn’t connect");
  pending[0].resolve("{}");
  await old;
  assert.equal(retry.disabled, true);
  await click(true);
  pending[1].resolve("{}");
  await fresh;
  assert.equal(retry.disabled, false);
  assert.equal(document.activeElement, retry);
  await show(1, -7, "timeout");
  assert.equal(nodes.pageError.dataset.errorKind, "connection");
  assert.ok(nodes.errorCode.textContent.endsWith("-324"));
  document.documentElement.lang = locale === "en-US" ? "ru-RU" : "en-US";
  listeners["rooted-locale"]();
  assert.equal(nodes.errorTitle.textContent, locale === "en-US" ? "Не удалось подключиться" : "Couldn’t connect");
  await click(false);
  const once = click(true);
  await click(true);
  assert.deepEqual(calls, [
    {cmd:"errorPresented",ticket:1}, {cmd:"errorPresented",ticket:2}, {cmd:"errorRetry",ticket:2}
  ]);
  pending[2].resolve("{}");
  await once;
  assert.equal(retry.disabled, true);
  const hidden = show(3, -7, "timeout");
  nodes.errorDetails.open = true;
  const active = show(4, -106, "offline");
  assert.equal(nodes.errorDetails.open, false);
  document.activeElement = nodes.errorDetails;  // CEF skipped the still-disabled retry button
  pending[4].resolve("{}");
  await active;
  pending[3].reject(new Error("stale"));
  await hidden;
  assert.equal(retry.disabled, false);
  assert.equal(nodes.pageError.dataset.errorKind, "offline");
  assert.equal(document.activeElement, retry);
  document.activeElement = nodes.errorDetails;
  listeners.focus();
  assert.equal(document.activeElement, nodes.errorDetails);
  for (const node of Object.values(nodes))
    assert.doesNotMatch(node.textContent || "", /redacted|diagnostic|https:/);
}
console.log("PASS error card: EN/RU, delayed replies, visible-only retry, no request data");

// Run the Windows menu code emitted by build.py and the Linux bindings. The
// actual keyboard handlers choose rows; the harness only supplies UI events.
for (const locale of ["en-US", "ru-RU"]) {
  const html = execFileSync(policy, [ui, locale, "menu.html"], {encoding:"utf8"});
  const menuStart = html.indexOf('if (page === "menu") {');
  const menuEnd = html.indexOf('if (page === "session" || page === "confirm") {', menuStart);
  assert.ok(menuStart > 0 && menuEnd > menuStart);
  for (const [,source] of html.matchAll(/<script>([\s\S]*?)<\/script>/g))
    assert.doesNotThrow(() => new vm.Script(source));
  const events = [], listeners = {};
  const on = (name, fn) => (listeners[name] ??= []).push(fn);
  const fire = (name, event) => { for (const fn of listeners[name]) fn(event); };
  const control = act => ({
    dataset:{act}, label:{}, setAttribute(){}, focus(){ document.activeElement = this; },
    querySelector: function() { return this.label; }
  });
  const close = control("close");
  const rows = [...html.matchAll(/<button class="menu-item" type="button" data-act="(\w+)"/g)]
    .map(([,act]) => control(act));
  const list = {querySelectorAll:() => rows, setAttribute(){}};
  const document = {
    documentElement:{dataset:{rootedBrowse:"1"},lang:locale},
    body:{dataset:{page:"menu"},classList:{remove(){}}},
    getElementById:id => id === "menuClose" ? close : null,
    querySelector:selector => selector === ".menu-items" ? list : null,
    querySelectorAll:selector => selector.includes(":disabled") ? rows.filter(row => !row.disabled) : rows,
    addEventListener:on
  };
  const R = {native:true, send:message => events.push(JSON.parse(JSON.stringify(message)))};
  const env = vm.createContext({$ : document.getElementById, page:"menu", document, R,
                                window:{RootedUI:R}, addEventListener:on});
  vm.runInContext(html.slice(menuStart, menuEnd), env);
  vm.runInContext(files["browse.js"], env);
  assert.equal(events.length, 0);  // ready must follow the Linux bindings
  fire("DOMContentLoaded");
  assert.deepEqual(events, [{cmd:"popupReady",page:"menu"}]);
  const show = (canCreate=true, downloadsOpen=false, settingsOpen=false, designOpen=false) => fire("rooted-native", {
    detail:{type:"panelMotion",show:true,canCreate,downloadsOpen,settingsOpen,designOpen,privateWindow:true}
  });
  const press = key => fire("keydown", {key,preventDefault(){}});
  show();
  assert.equal(document.activeElement, rows[0]);
  press("ArrowUp"); assert.equal(document.activeElement, rows[7]);
  press("ArrowDown"); assert.equal(document.activeElement, rows[0]);
  press("End"); assert.equal(document.activeElement, rows[7]);
  press("Home"); assert.equal(document.activeElement, rows[0]);
  press("Escape"); assert.deepEqual(events.at(-1), {cmd:"menuClose"});
  show(false, false);
  assert.equal(document.activeElement, rows[1]);
  assert.equal(rows[1].label.textContent, locale==="ru-RU" ? "Ещё одно приватное окно" : "Another private window");
  press("ArrowDown"); assert.equal(document.activeElement, rows[2]);
  press("ArrowDown"); assert.equal(document.activeElement, rows[1]);
  show(false, true);
  press("ArrowUp"); assert.equal(document.activeElement, rows[5]);
  show(false, false, false, true);
  press("End"); assert.equal(document.activeElement, rows[6]);
  show(false, false, true);
  press("End"); assert.equal(document.activeElement, rows[7]);
  const choices = [
    {cmd:"newTab",url:""}, {cmd:"newWindow"}, {cmd:"newPrivateWindow"},
    {cmd:"navigate",url:"rooted://history"}, {cmd:"navigate",url:"rooted://bookmarks"},
    {cmd:"navigate",url:"rooted://downloads"}, {cmd:"navigate",url:"rooted://design"},
    {cmd:"navigate",url:"rooted://settings"}
  ];
  assert.equal(rows.length, choices.length);
  for (const [i, row] of rows.entries()) {
    show();
    await row.onclick();
    assert.deepEqual(events.slice(-2), [choices[i], {cmd:"menuClose"}]);
    const count = events.length;
    await row.onclick();  // one action per opening
    assert.equal(events.length, count);
  }
  show();
  await close.onclick();
  assert.deepEqual(events.at(-1), {cmd:"menuClose"});
}
console.log("PASS generated EN/RU menu actions, changing tab limits, private label and keyboard navigation");

// Use the actual staged i18n and locale handlers and Linux controller. The
// transport connects two active documents and one separate private document;
// the C++ test independently checks its allowed messages and profile codec.
const makeSession = privateWindow => ({
  data:{locale:"en-US",search:"ddg",showBar:"1",uiScale:"auto",lastTabClose:"confirm",privateWindow,localProfile:!privateWindow,localUiPrefs:!privateWindow},
  peers:[], requests:[],
  broadcast(update) {
    Object.assign(this.data, update);
    for (const peer of this.peers) peer({type:"settingsChanged",...this.data});
  }
});
const commonSource = script("common.js");
const confirmFrom = commonSource.indexOf("  function confirm({ title, text, accept =");
const confirmTo = commonSource.indexOf("  function date(ts) {",confirmFrom);
assert.ok(confirmFrom>0 && confirmTo>confirmFrom);
async function settingsView(session) {
  const html = script("settings.html");
  const scripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map(m => m[1]);
  assert.equal(scripts.length, 3);
  const observers = new Map();
  const handlers = () => {
    const callbacks = {};
    return {
      addEventListener(name, fn, capture) {
        const fns = callbacks[name] ??= [];
        if (capture === true) fns.unshift(fn); else fns.push(fn);
      },
      dispatchEvent(e) { for (const fn of callbacks[e.type] || []) fn(e); }
    };
  };
  const document = {
    documentElement:{dataset:{rootedBrowse:"1",locale:"en-US"},lang:"en-US"},
    ...handlers(), hidden:false, body:{dataset:{rootedSettings:"1",page:"settings"},appendChild(){}},
    querySelector:selector=>selector.startsWith("dialog") && session.dialog?.open ? session.dialog : null,
    createElement(tag) {
      const node = {...handlers(),tag,children:[],isConnected:true,open:false,
        append(...nodes){this.children.push(...nodes);},setAttribute(k,v){this[k]=v;},
        showModal(){this.open=true;session.dialog=this;},
        querySelectorAll(selector) {
          assert.equal(selector,".dialog-actions button");
          return this.children[2].children;
        },
        classList:{contains:value=>node.className.split(" ").includes(value)},
        close(){this.open=false;},
        remove(){this.isConnected=false;for(const child of this.children)child.remove();},
        focus(){document.activeElement=this;},
        click(isTrusted=false){
          if (this.disabled || !this.isConnected) return;
          let blocked=false;
          this.dispatchEvent({type:"click",isTrusted,preventDefault(){},stopImmediatePropagation(){blocked=true;}});
          if(!blocked)this.onclick?.();
        }
      };
      return node;
    },
    getElementById:id => fields[id] || null, querySelectorAll:() => []
  };
  document.activeElement = document.body;
  const fields = {};
  for (const [,id] of html.split('<body data-rooted-settings="1"')[1].matchAll(/\bid="([^"]+)"/g)) {
    fields[id] = {
      ...handlers(),hidden:true, attrs:{},
      getAttribute(k){return this.attrs[k];}, setAttribute(k,v){this.attrs[k]=v;},
      focus(){ if (!this.disabled) document.activeElement = this; },
      set disabled(value){
        this.off=value;
        if (value && document.activeElement === this) document.activeElement = document.body;
        if (observers.has(this)) queueMicrotask(observers.get(this));
      },
      get disabled(){return !!this.off;}
    };
  }
  const transport = {
    async json(message) {
      const {cmd, k, v} = message;
      if (cmd === "settingsData") return {...session.data};
      if (session.library && cmd !== "setSetting") return session.library({...message});
      assert.equal(cmd, "setSetting");
      session.requests.push([k, v]);
      if (session.reject) throw new Error("fixture denied");
      if (session.pause) return new Promise(resolve => {session.reply=resolve;});
      session.broadcast({[k]:v});
      return {...session.data};
    }
  };
  const env = vm.createContext({...handlers(), document, RootedUI:transport, cefQuery(){},
    setTimeout(fn,ms){assert.equal(ms,60000);session.timer=fn;return 1;},
    clearTimeout(){session.timer=null;},
    CustomEvent:class {constructor(type, options){this.type=type;this.detail=options.detail;}},
    MutationObserver:class {
      constructor(fn){this.fn=fn;}
      observe(node){observers.set(node,this.fn);}
    }});
  env.window = env;
  session.peers.push(detail => env.dispatchEvent({type:"rooted-native", detail}));
  for (const source of scripts) vm.runInContext(source, env);
  vm.runInContext("(()=>{let dialogOpen=false;" + commonSource.slice(confirmFrom,confirmTo) +
                  "RootedUI.confirm=confirm;})();",env);
  vm.runInContext(files["browse.js"], env);
  session.event = event => env.dispatchEvent(event);
  await tick();
  assert.equal(document.activeElement, fields.uiLocale);
  return {...fields, document, change:async (name, value) => {
    const field = fields[name];
    field.focus();
    if (value !== undefined) field.value = value;
    field.dispatchEvent({type:value === undefined ? "click" : "change"});
    await tick();
  }};
}
// Use the generated common.js dialog above, including its focus and cancel
// handlers. Only the DOM widgets, timers and asynchronous IPC are doubles.
for (const lang of ["en-US","ru-RU"]) for (const scope of ["ordinary","temporary","private"]) {
  const session = makeSession(scope==="private"), sent=[], pending=[];
  Object.assign(session.data,{locale:lang,localProfile:scope==="ordinary"});
  session.library = message => {
    sent.push(message);
    if (message.cmd==="bookmarksClearCancel") return {};
    const reply=deferred();
    pending.push(reply);
    return reply.promise;
  };
  const answer=async value=>{pending.shift().resolve(value);await tick();};
  const ui = await settingsView(session);
  const {clearHistory:history,clearBookmarks:marks,browserDataHint:hint,browserDataStatus:status}=ui;
  assert.ok(!ui.browserDataControls.hidden && !marks.disabled && !history.disabled);
  assert.ok(hint.textContent.includes(lang==="ru-RU"?"История откроется":"History opens"));
  const trusted={isTrusted:true};
  for (const button of [history,marks]) {
    await button.onclick({isTrusted:false});
    await button.onclick({...trusted,repeat:true});
    ui.document.hidden=true;await button.onclick(trusted);ui.document.hidden=false;
  }
  assert.equal(sent.length,0);
  history.onclick(trusted);history.onclick(trusted);
  assert.deepEqual(sent,[{cmd:"navigate",url:"rooted://history"}]);
  await answer({});
  marks.onclick(trusted);await answer({count:0});
  assert.ok(!session.dialog && !status.hidden);
  for(const response of [{count:201,ticket:1},{count:2,ticket:0},{count:2,ticket:1,rows:[]}]){
    marks.onclick(trusted);await answer(response);
    assert.ok(!session.dialog && !status.hidden);
  }
  let ticket=10;
  const invalidate = id=>session.event({type:"rooted-native",detail:{type:"bookmarkClearExpired",ticket:id}});
  marks.onclick(trusted);invalidate(ticket);
  await answer({count:3,ticket});
  assert.deepEqual(sent.at(-1),{cmd:"bookmarksClearCancel",ticket});
  assert.ok(!session.dialog);
  for (const action of ["early","cancel","escape","timeout","expired","hidden","accept"]) {
    const prior = sent.length;
    ++ticket;
    const completed=marks.onclick(trusted);
    marks.onclick(trusted);
    assert.deepEqual(sent.slice(prior),[{cmd:"bookmarksClearPreview"}]);
    await answer({count:3,ticket});
    assert.deepEqual(sent.at(-1),{cmd:"bookmarksClearShown",ticket});
    const dialog=session.dialog,[no,yes]=dialog.children[2].children;
    assert.ok(dialog.open && no.autofocus && ui.document.activeElement===no && yes.disabled);
    assert.ok(dialog.children[1].textContent.includes("3"));
    assert.equal(no.textContent,lang==="ru-RU"?"Отмена":"Cancel");
    yes.click(true);assert.ok(dialog.open);
    if(action==="early")no.click(true);
    await answer({});
    if(action!=="early"){
      assert.ok(!yes.disabled && dialog.open);
      yes.click(false);
      invalidate(ticket-1);
      assert.ok(dialog.open);
      for(const key of ["Enter"," "]){
        let blocked=false;
        session.event({type:"keydown",repeat:true,key,preventDefault(){blocked=true;},stopImmediatePropagation(){}});
        assert.ok(blocked);
      }
      if(action==="cancel")no.click(true);
      if(action==="escape")dialog.dispatchEvent({type:"cancel",preventDefault(){}});
      if(action==="timeout")session.timer();
      if(action==="expired")invalidate(ticket);
      if(action==="hidden"){
        ui.document.hidden=true;
        ui.document.dispatchEvent({type:"visibilitychange"});
        ui.document.hidden=false;
      }
      if(action==="accept"){
        yes.click(true);yes.click(true);await tick();
        assert.deepEqual(sent.at(-1),{cmd:"bookmarksClearConfirm",ticket});
        await answer({removed:3});
        assert.ok(!status.hidden && status.textContent.endsWith("(3)"));
      }
    }
    await completed;
    assert.ok(!dialog.open && !session.timer && !pending.length);
    assert.deepEqual(sent.slice(prior+2),[
      {cmd:action==="accept"?"bookmarksClearConfirm":"bookmarksClearCancel",ticket}]);
  }
  assert.equal(sent.filter(x=>x.cmd==="bookmarksClearConfirm").length,1);
  assert.ok(!sent.some(x=>x.cmd==="historyClear" || x.cmd==="bookmarksList"));
}
console.log("PASS shared data controls: EN/RU in three scopes, cancel first, 60 s, stale requests and one approval");
{
  const ordinary = makeSession(false), isolated = makeSession(true);
  const a = await settingsView(ordinary), b = await settingsView(ordinary);
  const p = await settingsView(isolated);
  function blockedImport(view, isTrusted) {
    let prevented = false, stopped = false;
    view.bookmarkImport.dispatchEvent({type:"click",isTrusted,
      preventDefault(){prevented=true;},stopImmediatePropagation(){stopped=true;}});
    assert.equal(prevented, stopped);
    return prevented;
  }
  assert.ok(!a.bookmarkImport.hidden && !b.bookmarkImport.hidden && p.bookmarkImport.hidden);
  assert.ok(!blockedImport(a,true) && blockedImport(b,false) && blockedImport(p,true));
  ordinary.broadcast({localProfile:false});
  assert.ok(a.bookmarkImport.hidden && blockedImport(a,true));
  ordinary.broadcast({localProfile:true});
  isolated.broadcast({localProfile:true});
  assert.ok(!b.bookmarkImport.hidden && p.bookmarkImport.hidden && blockedImport(p,true));
  isolated.broadcast({localProfile:false});
  await a.change("uiLocale", "ru-RU");
  assert.equal(a.document.activeElement, a.uiLocale);
  await a.change("search", "brave");
  await a.change("showBar");
  assert.equal(b.document.documentElement.lang, "ru-RU");
  assert.equal(b.uiLocale.value, "ru-RU");
  assert.equal(b.uiLocaleLabel.textContent, "Язык интерфейса");
  assert.equal(b.search.value, "brave");
  assert.equal(b.showBar.getAttribute("aria-checked"), "false");
  assert.equal(p.uiLocale.value, "en-US");
  assert.equal(p.search.value, "ddg");
  assert.equal(p.showBar.getAttribute("aria-checked"), "true");
  await p.change("search", "google");
  assert.equal(b.search.value, "brave");
  await b.change("search", "bing");
  await b.change("showBar");
  assert.equal(a.search.value, "bing");
  assert.equal(a.showBar.getAttribute("aria-checked"), "true");
  assert.deepEqual(ordinary.requests, [
    ["locale","ru-RU"], ["search","brave"], ["showBar","0"], ["search","bing"], ["showBar","1"]
  ]);
  for (const hint of ["lastTabCloseHint","uiScaleHint"]) {
    assert.match(b[hint].textContent,/Сохранится в профиле при выходе/);
    assert.match(p[hint].textContent,/This session only/);
    assert.doesNotMatch(p[hint].textContent,/Saved/);
  }
  ordinary.broadcast({localUiPrefs:false});
  isolated.broadcast({localUiPrefs:true});
  for (const hint of ["lastTabCloseHint","uiScaleHint"]) {
    assert.match(a[hint].textContent,/настройки недоступны/);
    assert.match(b[hint].textContent,/Только до закрытия браузера/);
    assert.match(p[hint].textContent,/This session only/);
  }
  ordinary.broadcast({localUiPrefs:true});
  assert.match(b.lastTabCloseHint.textContent,/активной загрузке/);
  assert.match(p.lastTabCloseHint.textContent,/download in progress/);
  for (const mode of ["confirm","keep","close","confirm","keep"]) {
    await a.change("lastTabClose",mode);
    assert.deepEqual(ordinary.requests.at(-1),["lastTabClose",mode]);
    assert.equal(a.document.activeElement,a.lastTabClose);
    assert.equal(a.lastTabClose.value,mode);
    assert.equal(b.lastTabClose.value,mode);
    assert.equal(p.lastTabClose.value,"confirm");
  }
  await p.change("lastTabClose","close");
  assert.equal(b.lastTabClose.value,"keep");
  assert.match(b.uiScaleHint.textContent,/Масштаб сайтов не меняется/);
  assert.match(p.uiScaleHint.textContent,/Website zoom stays separate/);
  for (const scale of ["80","90","110","125","150","175","200","auto","125"]) {
    await a.change("uiScale",scale);
    assert.deepEqual(ordinary.requests.at(-1),["uiScale",scale]);
    assert.equal(a.document.activeElement,a.uiScale);
    assert.equal(a.uiScale.value,scale);
    assert.equal(b.uiScale.value,scale);
    assert.equal(p.uiScale.value,"auto");
  }
  const added = await settingsView(ordinary);
  assert.equal(added.uiScale.value,"125");
  assert.equal(added.lastTabClose.value,"keep");
  await p.change("uiScale","80");
  assert.equal(b.uiScale.value,"125");
  const count=ordinary.requests.length;
  await a.change("lastTabClose","unexpected");
  assert.equal(ordinary.requests.length,count);
  assert.equal(a.lastTabClose.value,"keep");
  await a.change("uiScale","101");
  assert.equal(ordinary.requests.length,count);
  assert.equal(a.uiScale.value,"125");
  assert.equal(a.settingsStatus.hidden,false);
  ordinary.reject = true;
  await a.change("lastTabClose","close");
  assert.equal(a.lastTabClose.value,"keep");
  assert.equal(a.settingsStatus.hidden,false);
  await a.change("uiScale","200");
  assert.equal(a.uiScale.value,"125");
  assert.equal(a.settingsStatus.hidden,false);
  await a.change("search", "ddg");
  assert.equal(a.search.value, "bing");
  assert.equal(a.settingsStatus.hidden, false);
  await a.change("uiLocale", "en-US");
  assert.equal(a.uiLocale.value, "ru-RU");
  assert.equal(a.uiLocaleError.hidden, false);
  ordinary.reject = false;
  ordinary.pause = true;
  await a.change("search", "google");
  ordinary.broadcast({search:"ddg"});
  ordinary.reply({...ordinary.data,search:"google"}); // late reply, not a new event
  await tick();
  assert.equal(a.search.value, "ddg");
  assert.equal(b.search.value, "ddg");
  assert.equal(p.search.value, "google");
  await a.change("lastTabClose","close");
  ordinary.broadcast({lastTabClose:"confirm"});
  ordinary.reply({...ordinary.data,lastTabClose:"close"});
  await tick();
  for (const window of [a,b,added]) assert.equal(window.lastTabClose.value,"confirm");
  assert.equal(p.lastTabClose.value,"close");
  await a.change("uiScale","175");
  ordinary.broadcast({uiScale:"110"});
  ordinary.reply({...ordinary.data,uiScale:"175"});
  await tick();
  assert.equal(a.uiScale.value,"110");
  assert.equal(b.uiScale.value,"110");
  assert.equal(added.uiScale.value,"110");
  assert.equal(p.uiScale.value,"80");
}
console.log("PASS staged settings: live UI scale and last-tab mode, new and private windows, rollback and late replies");

// Run the actual shared colour resolver and Design API (including its native
// revision checks) with the Linux controller. Only transport, media changes
// and minimal document nodes are supplied by the test. No CSS or network I/O.
const common = script("common.js");
const colorsEnd = common.indexOf("  const paths = {");
const designStart = common.indexOf("/* ROOTED Design API v1");
const designEnd = common.indexOf("\n})();", common.indexOf("if (!booted) load();", designStart));
assert.ok(colorsEnd > 0 && designStart > colorsEnd && designEnd > designStart);
const resolver = common.slice(0, colorsEnd) +
  "Object.assign(window.RootedUI,{applyAppearance,getAppearance:()=>({...appearance})});})();";
const sharedDesign = common.slice(designStart, designEnd + 6);
const designData = (revision, theme, accent, dock = "top") => ({
  api:"rooted.design/v1", revision, appearance:{theme,accent}, layout:{tabsPosition:dock}
});
async function designPage() {
  const requests = [];
  const handlers = () => {
    const callbacks = new Map();
    return {
      addEventListener(type, callback) {
        if (!callbacks.has(type)) callbacks.set(type, []);
        callbacks.get(type).push(callback);
      },
      dispatchEvent(event) { for (const fn of callbacks.get(event.type) || []) fn(event); }
    };
  };
  const field = values => {
    const node = {...handlers(),value:values[0],focus(){}};
    node.options = values.map(value => ({value, set selected(on) { if (on) node.value = value; }}));
    return node;
  };
  const elements = {baseTheme:field(["dark","light","system"]),
                    baseAccent:field(["mint","ice","sand","lilac"]),
                    tabsPosition:field(["top","bottom","left","right"]), designNote:{}, designStatus:{},
                    designRecipe:{...handlers(),value:""},
                    recipeRead:{...handlers()}, recipeApply:{...handlers()}, recipeNote:{}};
  const video = {hidden:true, style:{}};
  const node = () => ({...handlers(), dataset:{}, style:{removeProperty(){}},
                       classList:{add(){},remove(){},contains(){return false;}},
                       prepend(){}, append(){}, setAttribute(){}, querySelector:() => video});
  const document = {...handlers(), documentElement:node(), body:node(), createElement:node,
                    getElementById:id => elements[id]};
  document.documentElement.lang = "en-US";
  document.documentElement.dataset.rootedBrowse = "1";
  document.body.dataset = {page:"design", rootedDesignPage:"1"};
  const media = {...handlers(), matches:false};
  const env = vm.createContext({...handlers(),document,URL,URLSearchParams,
    location:new URL("rooted://app/design.html"), cefQuery(){}, requestAnimationFrame:fn=>fn(),
    MutationObserver:class { observe(){} }, matchMedia:q=>{
      assert.equal(q, "(prefers-color-scheme: dark)");
      return media;
    },
    CustomEvent:class { constructor(type, {detail}) { Object.assign(this,{type,detail}); } },
    RootedSelect:{refresh(){}},
    RootedUI:{native:true, json(message) {
      if (message.cmd === "designGet") return Promise.resolve(designData(1,"dark","mint"));
      return new Promise((resolve,reject) => requests.push({message,resolve,reject}));
    }}
  });
  env.window = env;
  for (const source of [resolver, sharedDesign, files["browse.js"]]) vm.runInContext(source, env);
  await tick();
  assert.equal(env.RootedDesign.get().revision, 1);
  return {
    requests, elements,
    change(id, value) { elements[id].value = value; elements[id].dispatchEvent({type:"change"}); },
    inputRecipe(value) { elements.designRecipe.value = value; elements.designRecipe.dispatchEvent({type:"input"}); },
    click(id) { elements[id].dispatchEvent({type:"click"}); },
    broadcast(design, preferences = {}) {
      env.dispatchEvent({type:"rooted-native",detail:{type:"settingsChanged",design,...preferences}});
    },
    dark(value) { media.matches = value; media.dispatchEvent({type:"change"}); },
    expect(theme, accent, resolved = theme) {
      assert.equal(elements.baseTheme.value, theme);
      assert.equal(elements.baseAccent.value, accent);
      assert.equal(env.RootedUI.getAppearance().theme, theme);
      assert.equal(document.documentElement.dataset.theme, resolved);
      assert.equal(document.documentElement.dataset.accent, accent);
    }
  };
}
{
  const a = await designPage(), b = await designPage(), privatePage = await designPage();
  a.change("baseTheme","system");
  a.change("baseAccent","lilac");
  assert.deepEqual(a.requests.map(({message:m}) => [m.cmd,m.k,m.v]),
                   [["appearanceSet","theme","system"],["appearanceSet","accent","lilac"]]);
  const current = designData(3,"system","lilac");
  a.broadcast(current, {localProfile:true, localAppearance:true, privateWindow:false});
  b.broadcast(current, {localProfile:true, localAppearance:false, privateWindow:false});
  privatePage.broadcast(designData(1,"dark","mint"),
                        {localProfile:false, localAppearance:false, privateWindow:true});
  assert.match(a.elements.designNote.textContent, /Saved locally on normal exit/);
  assert.match(b.elements.designNote.textContent, /unavailable.*session only/);
  assert.match(privatePage.elements.designNote.textContent, /^This session only/);
  a.requests[1].resolve(current);
  a.requests[0].resolve(designData(2,"system","mint"));  // arrives late
  await tick();
  for (const dark of [false,true,false]) {
    for (const page of [a,b,privatePage]) page.dark(dark);
    a.expect("system","lilac",dark?"dark":"light");
    b.expect("system","lilac",dark?"dark":"light");
    privatePage.expect("dark","mint");
  }
  b.broadcast(designData(4,"light","sand"));
  b.dark(true);
  b.expect("light","sand");
  b.change("baseTheme","dark");
  b.requests[0].reject(new Error("closed"));
  await tick();
  b.expect("light","sand");
  assert.equal(b.elements.designStatus.hidden, false);
  b.change("tabsPosition","right");
  assert.deepEqual(JSON.parse(JSON.stringify(b.requests[1].message)), {cmd:"tabDockSet",position:"right"});
  b.requests[1].resolve(designData(5,"light","sand","right"));
  await tick();
  a.broadcast(designData(5,"light","sand","right"), {localProfile:true, localTabDock:false});
  assert.equal(a.elements.tabsPosition.value, "right");
  assert.equal(b.elements.tabsPosition.value, "right");
  assert.equal(privatePage.elements.tabsPosition.value, "top");
  assert.equal(privatePage.requests.length, 0);

  assert.equal(a.elements.recipeApply.disabled, true);
  a.click("recipeRead");
  assert.deepEqual(JSON.parse(a.elements.designRecipe.value), {api:"rooted.design/v1",
                   appearance:{theme:"light",accent:"sand"}, layout:{tabsPosition:"right"}});
  const personal = '{"api":"rooted.design/v1","appearance":{"theme":"dark","accent":"ice"},"layout":{"tabsPosition":"left"}}';
  a.inputRecipe(personal);
  a.click("recipeApply");
  assert.equal(a.elements.recipeApply.disabled, true);
  assert.deepEqual(JSON.parse(JSON.stringify(a.requests[2].message)), {cmd:"designRecipeApply",document:personal});
  a.requests[2].resolve(designData(6,"dark","ice","left"));
  await tick();
  a.expect("dark","ice");
  assert.equal(a.elements.tabsPosition.value, "left");
  assert.equal(a.elements.recipeApply.disabled, false);
  assert.equal(privatePage.elements.tabsPosition.value, "top");
  a.inputRecipe('{"layout":{"tabsPosition":"not-valid"}}');
  a.click("recipeApply");
  a.requests[3].reject(new Error("unsupported"));
  await tick();
  assert.equal(a.elements.tabsPosition.value, "left");
  assert.equal(a.elements.designStatus.hidden, false);
  assert.match(a.elements.designStatus.textContent, /^Not applied/);
}
console.log("PASS shared Design API: live system colours, explicit override, late reply, rollback and isolation");
