// Execute production orchestration functions with a provider/native transport fixture.
// The pool, request bodies, tool filtering and dispatch guards are NOT mocked.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import {createRequire} from 'node:module';
const require=createRequire(import.meta.url);
const A=require('../ui-source/agent-runtime.js'),C=require('../ui-source/ai-core.js');
const src=fs.readFileSync(new URL('../ui-source/ai.js',import.meta.url),'utf8');
// Execute production callbacks and their own dependencies, not just the dispatcher.
function block(from, to) {
  const start=src.indexOf(from), end=src.indexOf(to, start);
  assert.ok(start>=0 && end>start, 'production boundary missing: '+from);
  return src.slice(start, end);
}
const production=[
  block('  async function runSubagent(', '  async function pump('),
  block('  function syncRegistry(', '  const AGENT_STATUS='),
  block('  function uiPrefs()', '  function autoModel()'),
  block('  const RESULT_CAP =', '  async function toolResultRead('),
  block('  const netInbox =', '  const pause ='),
].join('\n');
const tick=()=>new Promise(r=>setImmediate(r));
const native=[],bodies=[],gates=[],saved=[],renders=[];
let studioUpdates=0;
const context=vm.createContext({A,C,AbortController,console,agentOptions:{subagents:true,subagentSteps:3,interaction:'background',memory:false},RootedUI:{getPreferences:()=>({})},S:{toWire:m=>m,estimate:()=>10},M:{requestedOutput:()=>1000},R:{retry:fn=>fn()},recordUsage(){},busy(){},
 chat:null,
 renderSubagents({chat,pool}){renders.push({chat,version:pool.version});},
 persist(immediate,target){saved.push({immediate,id:target.id,rows:structuredClone(target.subagents)});},
 studioRender(){studioUpdates++;},
 rpc:async call=>{if(String(call?.cmd||"").startsWith("mcp"))return {tools:[],errors:[]};native.push(call);return {ok:true};},stream:async(id,body,kind,delta,status,signal)=>{
 bodies.push(body);return new Promise((resolve,reject)=>{gates.push(resolve);signal.addEventListener('abort',()=>reject(Error('cancelled')),{once:true});});
}});
vm.runInContext(production+';globalThis.spawn=runSubagent;',context);
function run(id){return {children:new Set(),depth:0,abort:new AbortController(),allowedTools:new Set(['tabs','snapshot','runSubagent']),modelMeta:{tools:true,vision:false,context:10000},provider:{id:'fixture',kind:'openai'},item:{model:'fixture',mode:'read'},chat:{id}};}
const parent=run('active');context.chat=parent.chat;
const first=await context.spawn({args:{task:'Read tabs',tools_allowlist:['tabs','modulesWrite','madeUp']}},parent);
assert.equal(first.background,true);await tick();assert.equal(parent.pool.running.length,1);
assert.equal(parent.chat.subagents[0].id,first.id);
assert.equal(parent.chat.subagents[0].status,'running');
assert.equal(parent.chat.subagents[0].steps,1);
assert.equal(saved.length,0);
assert.deepEqual(bodies[0].tools.map(t=>t.function.name),['tabs']);
// A hallucinated unavailable tool must become an error, never native dispatch.
gates[0]({text:'',calls:[{id:'bad',name:'madeUp',args:{}},{id:'good',name:'tabs',args:{}}],assistant:{}});await tick();
assert.deepEqual(native.map(c=>c.op),['tabs']);
const secondWire=bodies[1].messages;
assert.ok(JSON.stringify(secondWire).includes('availableTools'));
gates[1]({text:'Tabs verified',calls:[],assistant:{}});await tick();
assert.equal(parent.pool.snapshot(first.id)[0].report,'Tabs verified');
assert.equal(parent.chat.subagents[0].steps,2);
assert.equal(parent.chat.subagents[0].status,'completed');
assert.equal(parent.chat.subagents[0].report,'Tabs verified');
assert.ok(parent.chat.subagents[0].endedAt >= parent.chat.subagents[0].startedAt);
assert.equal(saved.length,1);
assert.equal(saved[0].id,parent.chat.id);
assert.equal(saved[0].rows[0].status,'completed');
assert.equal(parent.children.size,0);
assert.ok(studioUpdates>0);
assert.equal(native.at(-1).cmd,'aiNetTaskEnd');
assert.equal(native.at(-1).taskId,parent.chat.id+':'+first.id);
assert.equal((await context.spawn({args:{action:'status',id:first.id}},parent)).status,'completed');
assert.equal((await context.spawn({args:{action:'list'}},parent)).tasks.length,1);
await assert.rejects(()=>context.spawn({args:{task:'No tools',tools_allowlist:[]}},parent),/Allowlist/);
await assert.rejects(()=>context.spawn({args:{task:'Nested'}},{...parent,depth:1}),/глубина/);
context.agentOptions.subagents=false;await assert.rejects(()=>context.spawn({args:{task:'Disabled'}},parent),/выключены/);context.agentOptions.subagents=true;
const parallel=run('parallel');for(let i=0;i<5;i++)await context.spawn({args:{task:'Independent '+i,tools:['tabs']}},parallel);
await assert.rejects(()=>context.spawn({args:{task:'Sixth'}},parallel),/5/);
await tick();const ids=parallel.pool.snapshot().map(j=>j.id);
const updatesBefore=studioUpdates;
assert.equal(parallel.chat.subagents.length,5);
assert.equal(parallel.children.size,5);
await assert.rejects(()=>context.spawn({args:{action:'status',id:first.id}},parallel),/не найден/);
const other=await context.spawn({args:{task:'Concurrent in active chat',tools:['tabs']}},parent);
await tick();
assert.equal(parent.pool.running.length,1);
assert.equal(parallel.pool.running.length,5);
const updatesActive=studioUpdates;
assert.ok(updatesActive>updatesBefore);
await context.spawn({args:{action:'cancel',id:ids[0]}},parallel);await tick();assert.equal(parallel.pool.running.length,4);assert.equal(parallel.abort.signal.aborted,false);
parallel.pool.cancelAll();await tick();assert.equal(parallel.pool.running.length,0);
assert.equal(parallel.children.size,0);
assert.equal(studioUpdates,updatesActive,'inactive chat must not repaint active studio');
assert.equal(saved.filter(s=>s.id===parallel.chat.id).length,5);
assert.ok(parallel.chat.subagents.every(j=>j.status==='cancelled' && j.endedAt));
assert.equal(parent.pool.running[0].id,other.id);
gates.at(-1)({text:'Independent',calls:[],assistant:{}});await tick();
assert.equal(parent.chat.subagents[1].status,'completed');
assert.equal(parent.children.size,0);
assert.equal(native.filter(c=>c.cmd==='aiNetTaskEnd'&&c.chatId===parallel.chat.id).length,5);
assert.ok(renders.some(e=>e.chat===parallel.chat && e.version===parallel.pool.version));
const restored=run('reloaded');
restored.chat.subagents=structuredClone(parent.chat.subagents);
assert.equal((await context.spawn({args:{action:'status',id:other.id}},restored)).status,'lost');
for(const kind of ['openai','anthropic','responses']){
 const body=C.body(kind,'fixture',[], 'default',{tools:true,vision:true},'full',1000,'',{toolAllowlist:[],subagents:true});
 assert.equal((body.tools||[]).length,0,'empty allowlist must deny all tools: '+kind);
 const child=C.body(kind,'fixture',[], 'default',{tools:true,vision:true},'read',1000,'',{toolAllowlist:['tabs','runSubagent','click'],nested:true,subagents:false});
 assert.deepEqual(child.tools.map(t=>t.name||t.function?.name),['tabs']);
}
console.log('PASS: production subagent dispatch, recovery from unavailable tools, provider allowlists, opt-out, five parallel children, status/report and isolated cancellation');
