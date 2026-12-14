import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import {createRequire} from 'node:module';
const require=createRequire(import.meta.url);
const {SubagentPool}=require('../ui-source/agent-runtime.js');
// Reload in a fresh realm, with only the fixture's storage retained.
const storage=new Map();
const runtime=fs.readFileSync(new URL('../ui-source/agent-runtime.js',import.meta.url),'utf8');
function freshOptions() {
  const context={localStorage:{getItem:key=>storage.get(key)??null, setItem:(k,v)=>storage.set(k,v)}};
  vm.runInNewContext(runtime,context);
  return context.RootedAgent;
}
assert.equal(freshOptions().loadOptions().subagents,false);
assert.equal(freshOptions().loadOptions().subagentSteps,150);
// HTML rejects empty/out-of-range input. Stored numeric strings are normalized
// separately by options(): Number('') is 0, absent/invalid options default to 150.
for (const [value,expected] of [[undefined,150],['invalid',150],['',1],[0,1],[1,1],[150,150],[500,500],[501,500]]) {
  storage.clear();
  const saved=freshOptions().saveOptions({subagents:true,subagentSteps:value});
  const restored=freshOptions().loadOptions();
  assert.equal(saved.subagentSteps,expected);
  assert.equal(restored.subagentSteps,expected);
  assert.equal(restored.subagents,true);
}
console.log('PASS: agent defaults, step boundaries and options persisted across reload');
const tick=()=>new Promise(resolve=>setImmediate(resolve));
let changes=0;
const pool=new SubagentPool(()=>changes++),gates=[];
for(let i=0;i<5;i++){
 const result=pool.spawn('Research '+i,async(signal,update)=>{
  update('snapshot',1);
  return new Promise((resolve,reject)=>{gates.push(resolve);signal.addEventListener('abort',()=>reject(Error('cancelled')),{once:true});});
 });
 assert.equal(result.background,true);assert.equal(result.status,'running');
}
assert.equal(pool.running.length,5);
assert.throws(()=>pool.spawn('sixth',()=>{}),/5/);
let mainRan=false;await Promise.resolve().then(()=>mainRan=true);assert.ok(mainRan,'spawn must not await child completion');
await tick();assert.equal(pool.snapshot()[0].stage,'snapshot');assert.equal(pool.snapshot()[0].steps,1);
const first=pool.running[0].id;pool.cancel(first);await tick();
assert.equal(pool.snapshot(first)[0].status,'cancelled');assert.equal(pool.running.length,4);
assert.throws(()=>pool.cancel('missing'),/не найден/);
const extra=pool.spawn('bounded',async()=>({report:'x'.repeat(30000)}));await tick();
assert.equal(pool.snapshot(extra.id)[0].report.length,12000);
assert.equal(pool.snapshot(extra.id)[0].untrusted,true);
const wait=pool.waitNext();gates[1]({report:'verified result'});await wait;
assert.equal(pool.snapshot()[1].status,'completed');assert.equal(pool.running.length,3);
const bad=pool.spawn('failure',async()=>{throw Error('network failure')});await tick();
assert.equal(pool.snapshot(bad.id)[0].status,'failed');assert.equal(pool.snapshot(bad.id)[0].error,'network failure');
const limited=pool.spawn('step limit',async()=>({report:'partial',incomplete:true}));await tick();
assert.equal(pool.snapshot(limited.id)[0].status,'incomplete');
pool.cancelAll();await tick();assert.equal(pool.running.length,0);assert.ok(changes>10);
const empty=new SubagentPool();await empty.waitNext();assert.deepEqual(empty.snapshot(),[]);
const cancelledEarly=new SubagentPool();let executed=false;
const early=cancelledEarly.spawn('cancel before start',async()=>{executed=true;return {report:'unexpected'};});
cancelledEarly.cancel(early.id);await tick();assert.equal(executed,false);
const uncooperative=new SubagentPool();
const stuck=uncooperative.spawn('pending native operation',()=>new Promise(()=>{}));
await tick();const waiting=uncooperative.waitNext();uncooperative.cancel(stuck.id);
await Promise.race([waiting,new Promise((_,reject)=>{const t=setTimeout(()=>reject(Error('cancel did not wake parent')),500);t.unref();})]);
assert.equal(uncooperative.snapshot(stuck.id)[0].status,'cancelled');
const malformed=empty.spawn('malformed result',async()=>null);await tick();assert.equal(empty.snapshot(malformed.id)[0].status,'failed');
console.log('PASS: 5 concurrent tasks, nonblocking parent, progress, results, bounds, isolated cancellation (including pending work), failures and step limits');
