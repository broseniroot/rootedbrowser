// Synthetic task cards in the delivered Chromium UI. No tool is executed.
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const browser=await chromium.launch({headless:true});
const ui=new URL('../ui/',import.meta.url);
try {
  const p=await browser.newPage({viewport:{width:520,height:910},reducedMotion:'reduce'});
  p.setDefaultTimeout(6000);
  const errors=[];
  p.on('pageerror',e=>errors.push(e.message));
  await p.route('**/*',r=>{
    const u=new URL(r.request().url());
    if (u.origin!=='https://ui.invalid'||!/^\/[a-zA-Z0-9.-]+\.(html|css|js|woff2)$/.test(u.pathname)) return r.abort();
    return r.fulfill({path:fileURLToPath(new URL(u.pathname.slice(1),ui))});
  });
  await p.addInitScript(()=>{
    window.__ROOTED_LOCALE__='en-US';
    window.calls=[];
    const reply=d=>{
      calls.push(d.cmd);
      if(d.cmd==='aiConfigGet')return {providers:[]};
      if(d.cmd==='skillsList')return {skills:[]};
      if(d.cmd==='settingsData')return {theme:'dark',motion:'none'};
      return {};
    };
    window.__ROOTED_AI_TEST__=reply;
    window.cefQuery=q=>queueMicrotask(()=>q.onSuccess(JSON.stringify(reply(JSON.parse(q.request)))));
  });
  await p.goto('https://ui.invalid/ai.html');
  await p.waitForFunction(()=>calls.includes('aiReady'));
  await p.evaluate(()=>{
    const host=document.createElement('section');
    document.body.append(host);
    const welcome=document.createElement('div');host.append(welcome);
    const view=new RootedChatView.View(host,welcome);
    addEventListener('rooted-locale',()=>view.refreshLabels());
    host.addEventListener('rooted-ask-tool',e=>{
      e.stopPropagation();
      window.quote={title:e.detail.title,record:e.detail.records[0]};
    });
    window.cardFixture={host,view};
  });
  const states={
    pending:['Working','Работаю'],
    done:['Completed in','Завершено за'],
    error:['Paused','Приостановлено'],
    waiting:['Waiting for reply','Ожидаю ответ'],
    named:['Working','Работаю'],
  };
  for(const [status,[en,ru]] of Object.entries(states)){
    await p.evaluate(async status=>{
      RootedI18n.setLocale('en-US');
      const {host,view}=cardFixture;
      const pending=['pending','waiting','named'].includes(status);
      const user={uiId:status+'u',role:'user',text:'Ожидаю ответ',startedAt:Date.now()-1800};
      if(!pending){user.completedAt=user.startedAt+1600;user.outcome=status==='error'?'error':'success';}
      const args={url:'https://example.invalid/'};
      if(status==='named')args.task='Название задачи из данных';
      const call={uiId:status+'t',role:'tool',name:status==='waiting'?'askUser':'snapshot',callId:status+'c',
        pending,args,durationMs:400,data:pending?undefined:{title:'Заголовок сайта',url:args.url},error:status==='error'?'Ответ системы':undefined};
      const messages=[user,call];
      const data=JSON.stringify(messages);
      view.render(messages,{active:pending,display:'instant'});
      for (const el of host.querySelectorAll('details:not(.tool-diagnostic)')) el.open=true;
      await new Promise(r=>setTimeout(r,50));
      const selector='article,details,summary,.turn-label,.task-count,.tool-title,.tool-ask,.tool-result,dt,dd';
      const nodes=[...host.querySelectorAll(selector)];
      host.querySelector('.tool-ask').focus();
      Object.assign(cardFixture,{selector,nodes,messages,data,call});
    },status);
    for(const locale of ['en-US','ru-RU','en-US']){
      const result=await p.evaluate(locale=>{
        RootedI18n.setLocale(locale);
        const {host,nodes,selector,messages,data,call}=cardFixture;
        const text=s=>host.querySelector(s)?.textContent?.trim();
        const button=host.querySelector('.tool-ask');
        button.click();
        const now=[...host.querySelectorAll(selector)];
        return {
          title:text('.turn-label'),group:text('.task-heading'),count:text('.task-count'),
          ask:button.textContent, name:text('.tool-title'),step:text('.step-live'),
          body:text('.tool-friendly p'),summary:text('.tool-diagnostic summary'),
          user:text('.message.user .reply'),site:text('.tool-friendly dd:last-child'),
          same:now.length===nodes.length&&nodes.every((n,i)=>n===now[i]),
          focused:document.activeElement===button,open:host.querySelector('.tool-row').open,
          data:JSON.stringify(messages)===data,quote:quote.title,record:quote.record===call,
        };
      },locale);
      const russian=locale==='ru-RU';
      assert.ok(result.title.startsWith(russian?ru:en),result.title);
      assert.ok(result.title.includes(russian?'1 вызов':'1 call'));
      assert.equal(result.ask,russian?'Спросить':'Ask');
      assert.equal(result.group,status==='named'?'Название задачи из данных':russian?'Действия в браузере':'Browser actions');
      assert.equal(result.user,'Ожидаю ответ');
      assert.equal(result.name,status==='waiting'?(russian?'Уточнение у пользователя':'Asking for clarification'):(russian?'Читаю страницу':'Reading the page'));
      assert.equal(result.summary,russian?'Технические данные · JSON':'Technical details · JSON');
      if(status==='done'||status==='error')assert.equal(result.site,'Заголовок сайта');
      if(status==='waiting')assert.equal(result.step,russian?'Ждёт вашего ответа':'Waiting for your reply');
      if(status==='pending')assert.equal(result.step,russian?'Читает example.invalid':'Reading example.invalid');
      if(!russian)assert.doesNotMatch(result.body+' '+result.count,/[А-Яа-яёЁ]/);
      assert.equal(result.quote,status==='waiting'?'Уточнение у пользователя':'Читаю страницу');
      assert.ok(result.record&&result.same&&result.open&&result.focused&&result.data,JSON.stringify(result));
    }
    console.log('PASS',status,'EN → RU → EN; DOM, focus, data and quote preserved');
  }
  await p.waitForTimeout(1100);
  assert.ok((await p.evaluate(()=>cardFixture.host.querySelector('.turn-label').textContent)).startsWith('Working'));
  assert.deepEqual(await p.evaluate(()=>calls.filter(c=>['aiRequest','aiTool'].includes(c))),[]);
  assert.deepEqual(errors,[]);
} finally {await browser.close()}
