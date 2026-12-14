// Generated panel and real streaming/parser paths, deterministic local IPC.
// No services, real models, browser profiles, credentials or uploads.
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const browser=await chromium.launch({headless:true});
const ui=new URL('../ui/',import.meta.url);
try {
  const p=await browser.newPage({viewport:{width:540,height:980},reducedMotion:'reduce'});
  const issues=[];
  p.setDefaultTimeout(6000);
  p.on('pageerror',error=>issues.push(error.message));
  await p.route('**/*',r=>{
    const u=new URL(r.request().url());
    if (u.origin!=='https://ui.invalid'||!/^\/[a-zA-Z0-9.-]+\.(html|css|js|woff2)$/.test(u.pathname)) {
      if(/^https?:/.test(u.protocol)) issues.push(u.href);
      return r.abort();
    }
    return r.fulfill({path:fileURLToPath(new URL(u.pathname.slice(1),ui))});
  });
  await p.addInitScript(()=>{
    window.__ROOTED_LOCALE__='en-US';
    localStorage.setItem('rooted.ai.agent.v6',JSON.stringify({subagents:true,subagentSteps:4}));
    window.requests=[];window.saves=[];window.stages=[];
    let revision=1;
    const reply=d=>{
      switch(d.cmd) {
        case 'aiConfigGet':return {providers:[{id:'p',name:'Провайдер',enabled:true,models:['test'],kind:'openai',
          modelOptions:{test:{_manual:true,tools:true}}}]};
        case 'settingsData':return {theme:'dark',motion:'none'};
        case 'skillsList':return {skills:[]};
        case 'aiTool':return {active:null,tabs:[]};
        case 'aiChatPut':saves.push(structuredClone(d.document));return {revision:++revision};
        case 'aiRequest':requests.push(structuredClone(d));return {};
        case 'aiReady':window.ready=true;return {};
        default:return {};
      }
    };
    window.__ROOTED_AI_TEST__=reply;
    window.cefQuery=q=>queueMicrotask(()=>q.onSuccess(JSON.stringify(reply(JSON.parse(q.request)))));
    window.answer=({n,name,args,text})=>{
      const message={role:'assistant',content:text||null};
      if(name) message.tool_calls=[{id:'id'+n,type:'function',function:{name,arguments:JSON.stringify(args)}}];
      const data=JSON.stringify({choices:[{message}]}),requestId=requests[n].requestId;
      window.__rootedEvent({type:'aiChunk',requestId,data:btoa(String.fromCharCode(...new TextEncoder().encode(data)))});
      window.__rootedEvent({type:'aiDone',requestId});
    };
  });
  await p.goto('https://ui.invalid/ai.html');
  await p.waitForFunction(()=>window.ready);
  await p.evaluate(()=>{
    const orig=RootedAgent.SubagentPool.prototype.snapshot;
    RootedAgent.SubagentPool.prototype.snapshot=function(...args) {
      window.pool=this;
      return orig.apply(this,args);
    };
    const stage=document.querySelector('#activityText');
    new MutationObserver(()=>stages.push(stage.textContent)).observe(stage,{childList:true});
  });
  await p.selectOption('#model',JSON.stringify(['p','test']),{force:true});
  await p.fill('#prompt','Ожидаю уточнения');
  await p.click('#send');
  const wait=n=>p.waitForFunction(n=>requests.length>=n,n);
  const answer=d=>p.evaluate(d=>window.answer(d),d);
  const text=selector=>p.locator(selector).textContent();
  const lang=locale=>p.evaluate(v=>RootedI18n.setLocale(v),locale);
  await wait(1);
  assert.equal(await text('#activityText'),'Preparing a reply');
  await lang('ru-RU');
  assert.equal(await text('#activityText'),'Готовлю ответ');
  await lang('en-US');
  assert.equal(await text('#activityText'),'Preparing a reply');
  await answer({n:0,name:'plan',args:{steps:[{text:'Все шаги выполнены',status:'running'}]}});
  await wait(2);
  assert.equal(await text('.plan-title small'),'Все шаги выполнены');
  await answer({n:1,name:'runSubagent',args:{task:'Анализ задачи',tools_allowlist:['tabs'],max_steps:4}});
  await wait(4);
  await p.locator('.subagent-card').waitFor();
  await p.evaluate(()=>{
    window.card=document.querySelector('.subagent-card');card.open=true;
    window.cancel=card.querySelector('.subagent-cancel');cancel.focus();
    window.originalJob=JSON.stringify(pool.snapshot());
  });
  assert.ok(await p.evaluate(()=>pool.snapshot()[0].stage==='Анализ задачи'));
  for(const locale of ['en-US','ru-RU','en-US']){
    const ru=locale==='ru-RU';
    await lang(locale);
    assert.equal(await text('#activityText'),ru?'Готовлю ответ':'Preparing a reply');
    assert.equal(await text('.plan-title small'),'Все шаги выполнены');
    assert.equal(await text('.subagent-message-text'),'Анализ задачи');
    assert.equal(await text('.subagent-name'),'Анализ задачи');
    assert.equal(await text('.subagent-message header'),ru?'Сообщение от ROOTED AI':'Message from ROOTED AI');
    assert.equal(await text('.subagent-steps-head'),ru?'Ход работы':'Progress');
    assert.equal(await text('.subagent-pill'),ru?'Работает':'Running');
    assert.ok((await text('.subagent-status')).startsWith(ru?'Анализ задачи · шаг 1 из 4':'Analyzing task · step 1 of 4'));
    assert.equal(await text('.subagent-empty'),ru?'Подагент начинает работу…':'Starting subagent…');
    assert.equal(await text('.subagent-meta'),(ru?'Инструменты: ':'Tools: ')+'tabs');
    assert.equal(await text('.subagent-cancel'),ru?'Остановить подзадачу':'Stop subtask');
    assert.ok(await p.evaluate(()=>card.isConnected&&card.open&&cancel===document.activeElement&&originalJob===JSON.stringify(pool.snapshot())));
  }
  const child=await p.evaluate(()=>requests.findIndex(r=>r.body.messages.some(m=>m.role==='user'&&JSON.stringify(m).includes('Анализ задачи'))));
  assert.ok(child===2||child===3);
  await answer({n:child===2?3:2,text:'Жду результат'});
  await p.waitForFunction(()=>document.querySelector('#activityText').textContent==='Waiting for subagent results');
  await lang('ru-RU');
  assert.equal(await text('#activityText'),'Ожидаю результаты подагентов');
  await lang('en-US');
  await answer({n:child,text:'Сообщение от ROOTED AI'});
  await wait(5);
  await p.locator('.subagent-card[data-status=completed]').waitFor();
  for(const locale of ['en-US','ru-RU','en-US']){
    await lang(locale);
    assert.equal(await text('.subagent-pill'),locale==='ru-RU'?'Готово':'Done');
    assert.equal(await text('.subagent-result'),'Сообщение от ROOTED AI');
    assert.equal(await text('.subagent-transcript li'),'Сообщение от ROOTED AI');
    assert.ok(await p.evaluate(()=>card.open&&pool.snapshot()[0].stage==='Готово'));
  }
  await p.locator('#subagentTasks').waitFor({state:'hidden'});
  assert.ok(await p.evaluate(()=>JSON.stringify(requests[4].body.messages).includes('Сообщение от ROOTED AI')));
  await answer({n:4,text:'Готовлю ответ'});
  await p.locator('#activity').waitFor({state:'hidden'});
  assert.equal(await p.evaluate(()=>requests.length),5);
  assert.ok(await p.evaluate(()=>stages.includes('Getting page context')&&stages.includes('Running: plan')));
  assert.equal(await p.locator('.message.user .reply').first().textContent().then(v=>v.trim()),'Ожидаю уточнения');
  assert.equal(await p.locator('.message.assistant .reply').last().textContent().then(v=>v.trim()),'Готовлю ответ');
  assert.deepEqual(issues,[]);
  console.log('PASS live progress, plan, child run, active and final labels, focus, expiry, untouched job snapshots and messages');
} finally {await browser.close()}
