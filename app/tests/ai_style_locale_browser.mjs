// Exercise native ROOTED AI view styles and real controls in the generated UI.
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const browser=await chromium.launch({headless:true});
const ui=new URL('../ui/',import.meta.url);
try{
  const issues=[];
  const p=await browser.newPage({viewport:{width:930,height:860},reducedMotion:'reduce'});
  p.setDefaultTimeout(5000);
  p.on('pageerror',e=>issues.push(e.message));
  await p.route('**/*',r=>{
    const u=new URL(r.request().url());
    if(u.origin!=='https://ui.invalid'||!/^\/[a-zA-Z0-9.-]+\.(html|css|js|woff2)$/.test(u.pathname)) return r.abort();
    return r.fulfill({path:fileURLToPath(new URL(u.pathname.slice(1),ui))});
  });
  await p.addInitScript(()=>{
    window.__ROOTED_LOCALE__='en-US';
    localStorage.setItem('rooted.ai.lastChat','a');
    window.calls=[];
    const reply=d=>{
      calls.push(d.cmd);
      if (d.cmd==='aiConfigGet')return {providers:[{id:'a',name:'Выбрать',enabled:true,models:['A','B'],kind:'openai'}]};
      if (d.cmd==='skillsList')return {skills:[]};
      if (d.cmd==='settingsData')return {theme:'dark',motion:'none'};
      if (d.cmd==='aiChatGet')return {revision:1,document:{draft:'Доступ',messages:[{role:'user',text:'Прикрепить'}],
        waiting:{question:'Нужен ответ',options:['Голосовое'],callId:'test'}}};
      return {};
    };
    window.__ROOTED_AI_TEST__=reply;
    window.cefQuery=q=>queueMicrotask(()=>q.onSuccess(JSON.stringify(reply(JSON.parse(q.request)))));
  });
  await p.goto('https://ui.invalid/ai.html');
  await p.waitForFunction(()=>calls.includes('aiReady'));
  const set=locale=>p.evaluate(v=>RootedI18n.setLocale(v),locale);
  const style=style=>p.evaluate(style=>{
    document.documentElement.dataset.aiStyle=style;
    RootedAiViews.apply(style);
  },style);
  const check=async (style,selector,part,en,ru)=>{
    const item=p.locator(selector).first();

    const heights=[];
    for(const locale of ['en-US','ru-RU','en-US']){
      await set(locale);
      // Shared select controls intentionally close on language changes.
      const access=selector==='.rooted-select-pop:visible';
      const target=access?p.locator('#mode+.rooted-select-trigger'):item;
      await target.waitFor();
      const result=await target.evaluate((n,{part,access})=>{
        if(access){
          if(n.getAttribute('aria-expanded')!=='true') n.click();
          n=document.querySelector('.rooted-select-pop.open');
        }
        const rect=n.getBoundingClientRect();
        return {content:getComputedStyle(n,part).content,width:Math.round(rect.width),height:Math.round(rect.height),
          title:n.title,aria:n.getAttribute('aria-label'),overflow:n.scrollWidth-n.clientWidth,offscreen:rect.x<0||rect.right>innerWidth+1};
      },{part,access});
      console.log(style,selector,locale,JSON.stringify(result));
      assert.equal(result.content,JSON.stringify(locale==='ru-RU'?ru:en));
      assert.ok(result.height>1&&result.width>1&&!result.offscreen);
      if(selector.startsWith('#attach')||selector.startsWith('#voice')){
        assert.ok(result.overflow<=1);
        assert.ok(result.aria.toLowerCase().includes((locale==='ru-RU'?ru:en).toLowerCase()));
      }
      heights.push(result.height);
    }
    assert.equal(heights[0],heights[2]);
  };
  for(const name of ['studio','cosmos','graphite','paper','neon']){
    await style(name);
    await p.locator('#vwRoot').waitFor();
    if(name==='studio'||name==='cosmos'){
      await check(name,'#attachMenuToggle','::after','Attach','Прикрепить');
      if(name==='studio')await check(name,'#voiceRecord','::after','Voice','Голосовое');
      if(name==='cosmos')await check(name,'#waitingLabel','::after','Reply needed','Нужен ответ');
      await check(name,'.rooted-select-pop:visible','::before','Access','Доступ');
      await p.keyboard.press('Escape');
    }else{
      if(name!=='neon')await check(name,'#waitingLabel','::after','▼  select · Enter to reply','▼  выбрать · Enter — ответить');
      await p.locator('#modelChip').click();
      if(name==='neon')await check(name,'.picker-folder small','::after',' · all',' · все');
      else await check(name,'.picker-heading','::before','▲ ▼  select   ↵  open','▲ ▼  выбрать   ↵  открыть');
      await p.keyboard.press('Escape');
    }
    assert.equal(await p.locator('#prompt').inputValue(),'Доступ');
    assert.equal(await p.locator('#waitingQuestion').textContent(),'Нужен ответ');
    assert.equal(await p.locator('#waitingChoices button').textContent(),'Голосовое');
    console.log('PASS',name);
  }
  await style('base');
  assert.equal(await p.locator('#attachMenuToggle').getAttribute('aria-label'),null);
  assert.equal(await p.evaluate(()=>Array.from(document.body.style).some(s=>s.startsWith('--vw-label-'))),false);
  assert.equal(await p.evaluate(()=>calls.includes('aiRequest')),false);
  assert.deepEqual(issues,[]);
}finally{await browser.close()}
