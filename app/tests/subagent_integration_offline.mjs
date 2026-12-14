// Execute production orchestration functions with a provider/native transport fixture.
// The pool, request bodies, tool filtering and dispatch guards are NOT mocked.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import {createRequire} from 'node:module';
const require=createRequire(import.meta.url);
const A=require('../ui-source/agent-runtime.js'),C=require('../ui-source/ai-core.js');
const src=fs.readFileSync(new URL('../ui-source/ai.js',import.meta.url),'utf8');
function section(start, end) {
  const from = src.indexOf(start), to = src.indexOf(end, from + 1);
  assert.ok(from >= 0 && to > from, 'Missing ai.js section: ' + start);
  return src.slice(from, to);
}
const production = [
  section('  async function runSubagent(', '  async function pump('),
  section('  const RESULT_CAP =', '  const pause ='),
  section('  function uiPrefs(', '  function autoModel('),
  section('  function syncRegistry(', '  const AGENT_STATUS='),
].join('\n');
assert.equal(A.options().subagents, false);
assert.equal(A.options().subagentSteps, 150);
assert.equal(A.options({subagentSteps: -1}).subagentSteps, 1);
assert.equal(A.options({subagentSteps: 501}).subagentSteps, 500);
const tick=()=>new Promise(r=>setImmediate(r));
const native=[],bodies=[],gates=[];
const context=vm.createContext({A,C,AbortController,console,chat:null,persist(){},agentOptions:{subagents:true,subagentSteps:3,interaction:'background',memory:false},RootedUI:{getPreferences:()=>({})},S:{toWire:m=>m,estimate:()=>10},M:{requestedOutput:()=>1000},R:{retry:fn=>fn()},recordUsage(){},renderSubagents(){},busy(){},rpc:async call=>{if(String(call?.cmd||"").startsWith("mcp"))return {tools:[],errors:[]};native.push(call);return {ok:true};},stream:async(id,body,kind,delta,status,signal)=>{
 bodies.push(body);return new Promise((resolve,reject)=>{gates.push(resolve);signal.addEventListener('abort',()=>reject(Error('cancelled')),{once:true});});
}});
vm.runInContext(production+';globalThis.spawn=runSubagent;',context);
let chatSeq=0;
function run(){return {depth:0,abort:new AbortController(),allowedTools:new Set(['tabs','snapshot','runSubagent']),modelMeta:{tools:true,vision:false,context:10000},provider:{id:'fixture',kind:'openai'},item:{model:'fixture',mode:'read'},chat:{id:'test-'+(++chatSeq)}};}
const parent=run();
const first=await context.spawn({args:{task:'Read tabs',tools_allowlist:['tabs','modulesWrite','madeUp']}},parent);
assert.equal(first.background,true);await tick();assert.equal(parent.pool.running.length,1);
assert.deepEqual(bodies[0].tools.map(t=>t.function.name),['tabs']);
// A hallucinated unavailable tool must become an error, never native dispatch.
gates[0]({text:'',calls:[{id:'bad',name:'madeUp',args:{}},{id:'good',name:'tabs',args:{}}],assistant:{}});await tick();
assert.deepEqual(native.map(c=>c.op),['tabs']);
assert.equal(native[0].memory,false);
assert.equal(native[0].taskId,parent.chat.id+':'+first.id);
const secondWire=bodies[1].messages;
assert.ok(JSON.stringify(secondWire).includes('availableTools'));
gates[1]({text:'Tabs verified',calls:[],assistant:{}});await tick();
assert.equal(parent.pool.snapshot(first.id)[0].report,'Tabs verified');
assert.equal(parent.chat.subagents[0].status,'completed');
assert.equal(native.at(-1).cmd,'aiNetTaskEnd');
assert.equal(native.at(-1).taskId,native[0].taskId);
assert.equal((await context.spawn({args:{action:'status',id:first.id}},parent)).status,'completed');
assert.equal((await context.spawn({args:{action:'list'}},parent)).tasks.length,1);
await assert.rejects(()=>context.spawn({args:{task:'No tools',tools_allowlist:[]}},parent),/Allowlist/);
await assert.rejects(()=>context.spawn({args:{task:'Nested'}},{...parent,depth:1}),/глубина/);
context.agentOptions.subagents=false;await assert.rejects(()=>context.spawn({args:{task:'Disabled'}},parent),/выключены/);context.agentOptions.subagents=true;
const parallel=run();for(let i=0;i<5;i++)await context.spawn({args:{task:'Independent '+i,tools:['tabs']}},parallel);
await assert.rejects(()=>context.spawn({args:{task:'Sixth'}},parallel),/5/);
await tick();const ids=parallel.pool.snapshot().map(j=>j.id);
await context.spawn({args:{action:'cancel',id:ids[0]}},parallel);await tick();assert.equal(parallel.pool.running.length,4);assert.equal(parallel.abort.signal.aborted,false);
parallel.pool.cancelAll();await tick();assert.equal(parallel.pool.running.length,0);
for(const kind of ['openai','anthropic','responses']){
 const body=C.body(kind,'fixture',[], 'default',{tools:true,vision:true},'full',1000,'',{toolAllowlist:[],subagents:true});
 assert.equal((body.tools||[]).length,0,'empty allowlist must deny all tools: '+kind);
 const child=C.body(kind,'fixture',[], 'default',{tools:true,vision:true},'read',1000,'',{toolAllowlist:['tabs','runSubagent','click'],nested:true,subagents:false});
 assert.deepEqual(child.tools.map(t=>t.name||t.function?.name),['tabs']);
}
console.log('PASS: production subagent dispatch, recovery from unavailable tools, provider allowlists, opt-out, five parallel children, status/report and isolated cancellation');
