// Generated panel, local fixture only. Exercise restored and live progress
// labels without mutating queue payloads, plan text, drafts, or request state.
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const browser=await chromium.launch({headless:true});
const ui=new URL('../ui/',import.meta.url);
async function fixture(outcome){
  const p=await browser.newPage({viewport:{width:536,height:930},reducedMotion:'reduce'});
  p.setDefaultTimeout(5500);
  const issues=[];
  p.on('pageerror',e=>issues.push(e.message));
  await p.route('**/*',r=>{
    const u=new URL(r.request().url());
    if (u.origin!=='https://ui.invalid'||!/^\/[a-zA-Z0-9.-]+\.(html|css|js|woff2)$/.test(u.pathname)) {
      if(/^https?:/.test(u.protocol)) issues.push(u.href);
      return r.abort();
    }
    return r.fulfill({path:fileURLToPath(new URL(u.pathname.slice(1),ui))});
  });
  await p.addInitScript(outcome=>{
    window.__ROOTED_LOCALE__='en-US';
    localStorage.setItem('rooted.ai.lastChat','test');
    window.calls=[];
    let revision=1;
    const reply=d=>{
      calls.push(structuredClone(d));
      switch(d.cmd) {
      case 'aiConfigGet':return {providers:[{id:'p',name:'План задачи',enabled:true,models:['test'],kind:'openai',
        modelOptions:{test:{_manual:true,tools:true}}}]};
      case 'settingsData':return {theme:'dark',motion:'none'};
      case 'skillsList':return {skills:[]};
      case 'aiTool':return {active:null,tabs:[]};
      case 'aiChatPut':return {revision:++revision};
      case 'aiChatGet':return {revision,document:{
        messages:[{role:'user',text:'План задачи'}],draft:'Мой черновик',
        preferences:{model:JSON.stringify(['p','test']),display:'instant'},
        queue:[{id:'q',text:'Изменить'},{id:'r',text:'Убрать из очереди'}],
        plan:[{text:'План задачи',status:'done'},{text:'Все шаги выполнены',status:outcome==='completed'?'done':outcome==='error'?'failed':'pending'}],
        planEndedAt:Date.now(),planOutcome:outcome,
      }};
      default:return {};
      }
    };
    window.__ROOTED_AI_TEST__=reply;
    window.cefQuery=q=>queueMicrotask(()=>q.onSuccess(JSON.stringify(reply(JSON.parse(q.request)))));
  },outcome);
  await p.goto('https://ui.invalid/ai.html');
  await p.waitForFunction(()=>calls.some(c=>c.cmd==='aiReady'));
  return {p,issues};
}
try {
  for(const [outcome,en,ru] of [['completed','All steps complete','Все шаги выполнены'],['error','Request interrupted','Запрос прервался'],['stopped','Stopped','Остановлено']]){
    const {p,issues}=await fixture(outcome);
    await p.locator('.resume-queue').waitFor();
    await p.evaluate(()=>{
      window.card=document.querySelector('.plan-card');
      card.open=true;
      window.edit=document.querySelector('.queued-message button');
      edit.focus();
    });
    for(const locale of ['en-US','ru-RU','en-US']) {
      const russian=locale==='ru-RU';
      await p.evaluate(lang=>RootedI18n.setLocale(lang),locale);
      assert.equal(await p.locator('.queued-message button').first().textContent(),russian?'Изменить':'Edit');
      assert.equal(await p.locator('.queued-message button').last().getAttribute('aria-label'),russian?'Убрать из очереди':'Remove from queue');
      assert.equal(await p.locator('.resume-queue').textContent(),(russian?'Продолжить очередь':'Resume queue')+' · 2');
      assert.equal(await p.locator('.plan-title b').textContent(),russian?'План задачи':'Task plan');
      assert.equal(await p.locator('.plan-title small').textContent(),russian?ru:en);
      const count=outcome==='completed'?2:1;
      assert.equal(await p.locator('.plan-card summary').getAttribute('aria-label'),
        (russian?'План задачи: '+count+' из 2':'Task plan: '+count+' of 2')+(outcome==='error'?(russian?', есть ошибки':', with errors'):''));
      assert.deepEqual(await p.locator('.plan-step span').allTextContents(),['План задачи','Все шаги выполнены']);
      assert.deepEqual(await p.locator('.queued-message span').allTextContents(),['Изменить','Убрать из очереди']);
      assert.equal(await p.locator('#prompt').inputValue(),'Мой черновик');
      assert.ok(await p.evaluate(()=>card.open&&card.isConnected&&edit===document.activeElement));
    }
    if(outcome==='completed') {
      await p.locator('.queued-message button').first().click();
      assert.equal(await p.locator('#contextNote').textContent(),'Send or clear your draft first.');
      await p.evaluate(()=>RootedI18n.setLocale('ru-RU'));
      assert.equal(await p.locator('#contextNote').textContent(),'Сначала отправьте или очистите текущий черновик');
      await p.locator('#taskPlan').waitFor({state:'hidden'});
      assert.equal(await p.locator('.queued-message').count(),2);
    }
    assert.equal(await p.evaluate(()=>calls.some(c=>c.cmd==='aiRequest')),false);
    assert.deepEqual(issues,[]);
    console.log('PASS queue and plan',outcome,'EN ↔ RU, identity, focus, submitted data, no auto-resume');
    await p.close();
  }
} finally {await browser.close()}
