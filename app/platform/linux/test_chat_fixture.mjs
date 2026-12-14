// Exercise the staged controller in a request-recording DOM model. Synthetic
// events below exercise decision paths; they are not desktop or CEF input.
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInNewContext} from "node:vm";

const read = name => readFileSync(join(process.argv[2], name), "utf8");
const page = read("ai.html"), script = read("chat_fixture.js");
assert.equal(page.match(/<script\b/g)?.length, 1);
assert.match(page, /<script src="chat_fixture\.js" defer><\/script>/);
assert.doesNotMatch(page, /<a |<img|<iframe|<input|<select|common\.js|ai\.js|data-rl=|https?:|rooted:/i);
assert.doesNotMatch(script,
  /\b(fetch|WebSocket|EventSource|XMLHttpRequest|navigator|localStorage|sessionStorage|indexedDB|innerHTML|outerHTML|postMessage|eval|importScripts|insertAdjacentHTML)\b/);
assert.match(read("chat_fixture.css"), /overflow-y:auto;/);
assert.match(read("browse.css"), /:not\(\[data-chat-fixture="1"\]\) \.chrome #aibtn/);

class Element {
  constructor(tag) {
    this.tagName = tag.toUpperCase();
    this.listeners = new Map();
    this.children = [];
    this.attributes = {};
    this.dataset = {};
    this.value = "";
    this.textContent = "";
    this.disabled = false;
  }
  addEventListener(type, fn) {
    assert(!this.listeners.has(type));
    this.listeners.set(type, fn);
  }
  setAttribute(key, value) { this.attributes[key] = String(value); }
  emit(type, extra = {}) {
    const event = {isTrusted:false, target:this, ...extra, preventDefault(){this.prevented = true;}};
    this.listeners.get(type)(event);
    return event;
  }
  append(...nodes) {
    for (const node of nodes) node.parent = this;
    this.children.push(...nodes);
  }
  get childElementCount() { return this.children.length; }
  get firstElementChild() { return this.children[0]; }
  replaceChildren() { this.children = []; }
  remove() { this.parent.children.splice(this.parent.children.indexOf(this), 1); }
  focus() { this.focused = true; }
  scrollIntoView() {}
}

function mount(locale, bridge = true, manual = false) {
  const els = {}, labels = [], wire = [], host = new Element("window");
  for (const [,tag,attrs] of page.matchAll(/<([a-z0-9]+)\b([^>]*)>/gi)) {
    const el = new Element(tag);
    const id = attrs.match(/\bid="([^"]+)"/)?.[1];
    if (id) { assert(!els[id]); els[id] = el; }
    if (attrs.includes(" data-en=")) {
      for (const lang of ["en","ru"]) el.dataset[lang] = attrs.match(new RegExp('data-'+lang+'="([^"]+)"'))[1];
      labels.push(el);
    }
    el.disabled = attrs.includes(" disabled");
  }
  for (const key of ["closeAI","send","stop","prompt"]) assert(els[key].disabled);
  const dark = new Element("media");
  const body = new Element("body");
  if (manual) body.dataset.rootedManual = "1";
  const document = {body, documentElement:new Element("html"), focused:true,
    hasFocus(){return this.focused;}, getElementById:id=>els[id],
    querySelectorAll:q=>{assert.equal(q,"[data-en][data-ru]");return labels;},
    createElement:tag=>{assert(["div","article","header"].includes(tag)); return new Element(tag);}};
  if (bridge) host.cefQuery = data => {
    assert.equal(data.persistent, false);
    const body = JSON.parse(data.request);
    const allowed = {chatSubmit:["cmd","id","text"], chatStop:["cmd","id"], chatClose:["cmd"]};
    assert.deepEqual(Object.keys(body),allowed[body.cmd]);
    wire.push({body, success:data.onSuccess, fail:data.onFailure});
  };
  runInNewContext(script, {document, window:host,
    addEventListener:host.addEventListener.bind(host), matchMedia:q=>{
      assert.equal(q,"(prefers-color-scheme: dark)");return dark;
    }}, {timeout:1000,codeGeneration:{strings:false, wasm:false}});
  const style = (overrides={}) => host.emit("rooted-native",{detail:{
    type:"chatAppearance",locale,theme:"system",accent:"sand",manual,...overrides}});
  style({type:"tabs", url:"https://example.invalid/private"});
  style({locale:"other"}); style({accent:"unexpected"}); style({manual: !manual});
  assert.equal(els.prompt.disabled,true);
  assert.equal(wire.length,0);
  style();
  const click = name => els[name].emit("click", {isTrusted:true});
  const type = value => {els.prompt.value=value;els.prompt.emit("input");};
  const key = (key,opts={}) => host.emit("keydown",{key,isTrusted:true,target:els.prompt,...opts});
  return {els,wire,host,dark,style,key,click,type,document};
}

for (const locale of ["en-US","ru-RU"]) {
  const ru=locale==="ru-RU";
  const offline=mount(locale,false);
  offline.type("draft");offline.click("send");assert.equal(offline.wire.length,0);
  assert(offline.els.prompt.disabled);
  const {els,wire,host,dark,style,key,click,type,document} = mount(locale);
  const root=document.documentElement, log=els.messages;
  assert.equal(root.lang,ru?"ru":"en");
  assert.equal(root.dataset.theme,"light");
  dark.matches=true;dark.emit("change");
  assert.equal(root.dataset.theme,"dark");
  assert.equal(root.dataset.accent,"sand");
  assert.equal(els.send.attributes["aria-label"],ru?"Отправить":"Send");
  assert.match(els.fixtureDescription.textContent,ru?/ИИ не подключён/:/No AI is connected/);
  assert(els.prompt.focused && !els.prompt.disabled && !els.closeAI.disabled);
  assert(els.send.disabled && els.stop.disabled);
  for (const value of ["", "\n \t", "\u00a0", "\u0000x", "x\u007f", "x".repeat(16001)]) {
    type(value);click("send");key("Enter");assert(els.send.disabled);
  }
  const text = '👋\n<img src="https://example.invalid/image"> [link](file:///example) literal';
  type(text);
  for (const opts of [{isTrusted:false},{repeat:true},{shiftKey:true},{ctrlKey:true},
                       {metaKey:true},{altKey:true},{isComposing:true},{keyCode:229},{target:els.closeAI}])
    key("Enter", opts);
  els.send.emit("click");els.composer.emit("submit",{isTrusted:true});
  document.focused=false;click("send");key("Enter");document.focused=true;
  assert(host.emit("drop").prevented && host.emit("dragover").prevented);
  assert.equal(wire.length,0);
  click("send");
  assert.deepEqual(wire[0].body,{cmd:"chatSubmit",id:1,text});
  assert.equal(els.prompt.value,"");
  assert(els.send.disabled && !els.stop.disabled && !els.activity.hidden);
  const plain = (row,expected) => {
    assert.equal(row.children[1].className,"reply");
    assert.equal(row.children[1].childElementCount,0);
    assert.equal(row.children[1].textContent,expected);
  };
  plain(log.children[0],text);
  type("second");key("Enter");click("send");els.stop.emit("click");
  style({locale:ru?"en-US":"ru-RU",theme:"light",accent:"ice"});
  assert.equal(els.prompt.value,"second");assert.equal(wire.length,1);
  click("stop");click("stop");
  assert.deepEqual(wire[1].body,{cmd:"chatStop",id:1});
  assert.equal(wire.length,2);
  assert(els.stop.disabled && !els.send.disabled && els.activity.hidden);
  key("Enter");
  assert.deepEqual(wire[2].body,{cmd:"chatSubmit",id:2,text:"second"});
  wire[0].success(text);wire[0].fail();
  assert.equal(log.childElementCount,2);assert(!els.activity.hidden);
  wire[2].success(text);wire[2].success("duplicate");wire[1].fail();
  assert.equal(log.childElementCount,3);plain(log.children[2],text);
  assert.equal(log.children[2].className,"message assistant");
  assert.equal(els.activity.hidden,true);
  type("f".repeat(16000));key("Enter");wire[3].fail(500,"never put provider text in the UI");
  assert.equal(wire.length,4);assert.doesNotMatch(els.fixtureStatus.textContent,/provider/);
  type("retry");click("send");wire[4].success({html:"<b>ignored</b>"});
  assert.equal(log.childElementCount,5);
  for(let i=0;i<20;i++){
    const txt="synthetic "+i;
    type(txt);click("send");const last=wire.at(-1);assert.equal(last.body.text,txt);last.success(txt);
  }
  assert.equal(log.childElementCount,24);
  type("last");key("Enter");const last=wire.at(-1);
  key("Escape");assert.equal(wire.at(-1).body.cmd,"chatStop");
  key("Escape",{repeat:true});els.closeAI.emit("click");
  assert.equal(wire.at(-1).body.cmd,"chatStop");
  type("discard");key("Escape");assert.deepEqual(wire.at(-1).body,{cmd:"chatClose"});
  last.success("late");style();click("send");
  assert.equal(log.childElementCount,0);assert.equal(els.prompt.value,"");assert(els.send.disabled);
  const again=mount(locale);again.type("one");again.click("send");
  assert.equal(again.wire[0].body.id,1);
  again.host.emit("pagehide");again.wire[0].success("late");again.wire[0].fail();
  assert.equal(again.els.messages.childElementCount,0);
  assert.equal(again.wire.length,1);
}

for (const locale of ["en-US","ru-RU"]) {
  const ru = locale === "ru-RU";
  const {els,wire,host,style,type,key,click,document}=mount(locale,true,true);
  const log=els.messages;
  const started = id => host.emit("rooted-native",{detail:{type:"chatSending",id}});
  assert.equal(els.fixtureLabel.textContent,"OpenAI");
  assert.match(els.fixtureDescription.textContent,/OpenAI/);
  assert.match(els.send.title,ru?/Проверить/:/Review/);
  assert.doesNotMatch(els.fixtureHint.textContent,/Demo|Демо|echo/);
  style({manual:false});
  assert.equal(els.fixtureLabel.textContent,"OpenAI");
  assert.equal(wire.length,0);
  document.focused=false;type("first");key("Enter");click("send");assert.equal(wire.length,0);
  document.focused=true;els.send.emit("click");key("Enter",{isTrusted:false});assert.equal(wire.length,0);
  key("Enter");
  assert.deepEqual(wire[0].body,{cmd:"chatSubmit",id:1,text:"first"});
  assert.equal(els.prompt.value,"first");assert(els.prompt.readOnly);
  assert.equal(log.childElementCount,0);
  click("send");key("Enter");started(2);started("1");assert.equal(wire.length,1);
  assert.equal(log.childElementCount,0);
  wire[0].fail(409,"do-not-leak");started(1);wire[0].success("late");
  assert.equal(log.childElementCount,0);
  assert(!els.prompt.readOnly && !els.send.disabled && els.prompt.value==="first");
  assert.match(els.fixtureStatus.textContent,ru?/до отправки/:/before sending/);
  type("next\n🌲");click("send");
  assert.deepEqual(wire[1].body,{cmd:"chatSubmit",id:2,text:"next\n🌲"});
  started(1);assert.equal(log.childElementCount,0);
  started(2);started(2);
  assert.equal(log.childElementCount,1);
  assert.equal(els.prompt.value,"");assert(!els.prompt.readOnly);
  assert.equal(log.children[0].children[1].textContent,"next\n🌲");
  type("draft");key("Enter");assert.equal(wire.length,2);
  const answer='<a href="https://example.invalid">plain text</a> ![image](file:///ignored)';
  wire[1].success(answer);wire[1].fail(501);wire[1].success("duplicate");started(2);
  assert.equal(log.childElementCount,2);
  assert.equal(log.children[1].children[0].textContent,"OpenAI");
  assert.equal(log.children[1].children[1].textContent,answer);
  assert.equal(log.children[1].children[1].childElementCount,0);
  assert.equal(els.prompt.value,"draft");
  click("send");assert.deepEqual(wire[2].body,{cmd:"chatSubmit",id:3,text:"draft"});
  started(3);click("stop");wire[2].success("late");
  assert.deepEqual(wire[3].body,{cmd:"chatStop",id:3});
  assert.equal(log.childElementCount,3);assert(els.activity.hidden);
  assert.match(els.fixtureStatus.textContent,ru?/отозвать/:/recalled/);
  type("close review");click("send");key("Escape");started(4);wire[4].success("late");
  assert.equal(log.childElementCount,3);
  assert.equal(els.prompt.value,"close review");
  for (const code of [401,429,400,504,502,409,413,503,-1]) {
    type("one "+code);click("send");const current=wire.at(-1);
    const count=wire.length;
    current.fail(code,"do-not-leak: headers or response");
    assert.equal(wire.length,count);
    assert(els.activity.hidden && !els.prompt.readOnly && els.fixtureStatus.textContent.length>5);
    assert.doesNotMatch(els.fixtureStatus.textContent,/do-not-leak|headers|response/);
  }
  type("completion arrived first");click("send");const result=wire.at(-1);
  result.success("OK");started(result.body.id);
  assert.equal(log.children.at(-1).children[1].textContent,"OK");
  type("abandoned");click("send");const stale=wire.at(-1);click("closeAI");
  stale.success("late");started(stale.body.id);style();
  assert.equal(log.childElementCount,0);assert.equal(els.prompt.value,"");
  assert.deepEqual(wire.at(-1).body,{cmd:"chatClose"});
  const reset=mount(locale,true,true);
  assert.equal(reset.els.messages.childElementCount,0);assert.equal(reset.wire.length,0);
}
console.log("PASS EN/RU isolated echo + manual review controller, synthetic input, cancellation and no automatic retry");
