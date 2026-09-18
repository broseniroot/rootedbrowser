/* Offline JavaScript tests: generated AI context, actual ES5 bootstrap and
   overlay rendering against a small DOM fixture. Not live CEF acceptance. */
import assert from "node:assert/strict";
import fs from "node:fs";
import vm from "node:vm";
import {createRequire} from "node:module";
const require=createRequire(import.meta.url);
const root=new URL("../",import.meta.url);
const read=path=>fs.readFileSync(new URL(path,root),"utf8");
const source=JSON.parse(read("api/rooted-api.source.json"));
const catalog=JSON.parse(read("api/rooted-api.catalog.json"));
const C=require("../ui-source/ai-core.js");
const D=require("../ui-source/module-design.js");
let count=0;
function test(label,fn){fn();count++;console.log("PASS: "+label);}
function request(kind="chat",mode="full",runtime={}){
  return C.body(kind,"offline-test",[],"default",{tools:true,vision:true},mode,4096,"",runtime);
}
test("AI tools are the authoritative generated schema",()=>assert.deepEqual(C.tools,source.aiTools));
test("native and generated revisions agree",()=>assert.equal(C.apiRevision,catalog.apiRevision));
test("SYSTEM context uses generated scoped-design methods and permissions",()=>{
  const text=request().messages[0].content;
  const design=JSON.parse(text.split("MODULE_DESIGN: ")[1].split("; ephemeral")[0]);
  assert.deepEqual(design.map(m=>m.name),["design.scopedApply","design.scopedList","design.scopedRevert"]);
  assert.ok(design.every(m=>m.permissions.length===1&&m.permissions[0]==="design.scoped"));
  assert.ok(text.includes("API_REVISION: "+C.apiRevision));
});
test("read mode names only exposed tools",()=>{
  const req=request("chat","read");
  const names=req.tools.map(t=>t.function.name);
  const namesInContext=req.messages[0].content.split("AVAILABLE_AI_TOOLS: ")[1].split("\n")[0].split(", ");
  assert.deepEqual(namesInContext,names);
  assert.ok(names.includes("apiSchema"));assert.ok(!names.includes("designPatch"));
});
test("allowlists and nested agents do not gain tools from generated context",()=>{
  const req=request("chat","full",{toolAllowlist:["tabs","runSubagent","apiSchema"],nested:true,subagents:true});
  assert.deepEqual(req.tools.map(t=>t.function.name),["apiSchema","tabs"]);
});
test("all provider formats carry the API revision",()=>{
  assert.ok(request("anthropic").system.includes(C.apiRevision));
  assert.ok(request("responses").instructions.includes(C.apiRevision));
});
test("stale native revision blocks request construction",()=>{
  C.setApiRevision("obsolete-build");
  assert.throws(()=>request(),/API_REVISION_MISMATCH/);
  C.setApiRevision(C.apiRevision);assert.doesNotThrow(()=>request());
});
test("missing revision in an old native config fails closed",()=>{
  C.setApiRevision(undefined);assert.throws(()=>request(),/API_REVISION_MISMATCH/);
  C.setApiRevision(C.apiRevision);
});
test("schema lookup is read-only and does not need a web tab",()=>{
  const tool=C.tools.find(t=>t.name==="apiSchema");
  assert.ok(tool);assert.ok(!C.WRITE_TOOLS.has(tool.name));
  assert.ok(!("tabId" in tool.parameters.properties));
});
const night={scope:"newtab",selector:"body",css:{"background-color":"#0b1020",color:"#e5e7eb"},vars:{bg:"#0b1020"}};
test("CSS is restricted to the declared internal scope",()=>{
  const css=D.compile([night],"newtab",{});
  assert.ok(css.includes('html[data-rooted-scope="newtab"] :where(body)'));
  assert.ok(css.includes("background-color:#0b1020 !important"));
  assert.ok(css.includes("--bg:#0b1020 !important"));
  assert.equal(D.compile([night],"settings",{}),"");
});
test("module layer outranks unlayered user theme declarations",()=>{
  assert.ok(D.compile([night],"newtab",{}).startsWith("@layer rooted-module-scoped"));
});
test("registry order wins at equal selector specificity",()=>{
  const css=D.compile([{...night,selector:"#hero",css:{color:"red"}},{...night,css:{color:"blue"}}],"newtab",{});
  assert.ok(css.includes(":where(#hero)"));
  assert.ok(css.indexOf("color:red")<css.indexOf("color:blue"));
});
test("selectors containing comma remain within their scope",()=>{
  const css=D.compile([{...night,selector:"body, .item"}],"newtab",{});
  assert.ok(css.includes(':where(body, .item)'));
});
test("selector breakout and unknown element IDs are ignored",()=>{
  assert.equal(D.compile([{...night,selector:"body}html{"}],"newtab",{}),"");
  assert.equal(D.compile([{...night,elementId:"missing"}],"newtab",{}),"");
});
test("unsafe CSS cannot insert rules or external resources",()=>{
  for(const value of ["url(https://example.invalid/a)","red;display:none","red !important","expression(alert(1))","u\\72l(foo)"]){
    assert.ok(!D.compile([{scope:"newtab",css:{color:value}}],"newtab",{}).includes(value));
  }
});
function documentFixture(){
  const nodes=new Map();const parent={firstChild:null,insertBefore(node){nodes.set(node.id,node);this.firstChild=node;}};
  return {head:parent,documentElement:parent,nodes,getElementById:id=>nodes.get(id)||null,
    createElement(){return {id:"",textContent:"",remove(){nodes.delete(this.id);}};}};
}
test("new overlay creates one disposable stylesheet",()=>{
  const doc=documentFixture();D.render(doc,[night],"newtab",{});assert.equal(doc.nodes.size,1);
  D.render(doc,[night],"newtab",{});assert.equal(doc.nodes.size,1);
});
test("empty native registry removes the stylesheet without touching user theme",()=>{
  const doc=documentFixture();const userStyle={id:"user-design",textContent:"original"};doc.nodes.set(userStyle.id,userStyle);
  D.render(doc,[night],"newtab",{});D.render(doc,[],"newtab",{});
  assert.equal(doc.nodes.size,1);assert.equal(doc.nodes.get("user-design"),userStyle);assert.equal(userStyle.textContent,"original");
});
test("scope navigation drops old overlay",()=>{
  const doc=documentFixture();D.render(doc,[night],"newtab",{});D.render(doc,[night],"settings",{});assert.equal(doc.nodes.size,0);
});
const cpp=read("src/module_host_main.cc");
const bootstrap=cpp.match(/const wchar_t kBootstrap\[\] = LR"ROOTED_JS\(([\s\S]*?)\)ROOTED_JS";/);
assert.ok(bootstrap,"Actual Windows JScript bootstrap must exist");
const calls=[];
const context={JSON:undefined,encodeURIComponent,rootedNative:{
  call(method,params){calls.push([method,JSON.parse(params)]);return JSON.stringify(method==="design.scopedApply"?{overrideId:"fixture-1"}:{});},
  log(){},memory(){return "{}";},readModule(){return "";}
}};
vm.runInNewContext(bootstrap[1],context,{filename:"native-bootstrap.js"});
test("20-line example executes through the real CommonJS SDK bootstrap",()=>{
  const code=read("examples/modules/newtab-night/main.js");assert.equal(code.trimEnd().split("\n").length,20);
  vm.runInNewContext(code,context,{filename:"newtab-night/main.js"});
  assert.equal(calls[0][0],"design.scopedApply");assert.deepEqual(calls[0][1],nightWithAllVars());
});
function nightWithAllVars(){return {...night,vars:{bg:"#0b1020",surface:"#111827",text:"#e5e7eb"}};}
test("manual revert uses the exact returned override ID",()=>{
  context.module.exports.revert();assert.deepEqual(calls[1],["design.scopedRevert",{overrideId:"fixture-1"}]);
});
console.log("\n"+count+" offline JavaScript checks passed; no browser/provider call or native build was performed.");
