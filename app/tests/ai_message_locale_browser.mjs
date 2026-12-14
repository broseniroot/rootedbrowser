// Generated UI and synthetic messages only. No microphone, model or network.
import assert from 'node:assert/strict';
import { fileURLToPath } from 'node:url';
const { chromium } = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const browser = await chromium.launch({headless:true});
const ui = new URL('../ui/',import.meta.url);
try {
  for (const lang of ['en-US','ru-RU']) {
    const p=await browser.newPage({viewport:{width:540,height:920},reducedMotion:'reduce'});
    p.setDefaultTimeout(5000);
    const errors=[];
    p.on('pageerror',e=>errors.push(e.message));
    await p.route('**/*',r=>{
      const u=new URL(r.request().url());
      if(u.origin!=='https://ui.invalid'||!/^\/[a-zA-Z0-9.-]+\.(html|css|js|woff2)$/.test(u.pathname)) return r.abort();
      return r.fulfill({path:fileURLToPath(new URL(u.pathname.slice(1),ui))});
    });
    await p.addInitScript(locale=>{
      window.__ROOTED_LOCALE__=locale;
      localStorage.setItem('rooted.ai.lastChat','example');
      window.calls=[];
      const doc={
        title:'Проверка',draft:'Мой текст',preferences:{model:JSON.stringify(['p','test']),display:'instant'},
        messages:[
          {role:'user',text:'Оставить этот текст как есть.',voice:{dataUrl:'data:audio/webm;base64,GkXfow==',duration:1,peaks:[.1,.5,.2]}},
          {role:'assistant',text:['Копировать ответ','', '| Кнопка | Значение |','|---|---|','| Сохранить | Скопировано |','','~~~js','const s="Готово";','~~~'].join('\n'),
            media:[{kind:'image',dataUrl:'data:image/gif;base64,R0lGODlhAQABAAD/ACwAAAAAAQABAAACADs=',caption:'Моя иллюстрация'}],
            modelLabel:'Моя модель'},
          {role:'error',text:'Сообщение провайдера'},
        ],recovery:{id:'retry',text:'Задача',providerId:'p',model:'test'},
      };
      const reply=d=>{
        calls.push(d.cmd);
        if (d.cmd==='aiConfigGet') return {providers:[{id:'p',name:'Мой провайдер',enabled:true,models:['test'],kind:'openai'}]};
        if (d.cmd==='aiChatGet') return {revision:1,document:structuredClone(doc)};
        if (d.cmd==='skillsList') return {skills:[]};
        if (d.cmd==='settingsData') return {theme:'dark',motion:'none'};
        return {};
      };
      window.__ROOTED_AI_TEST__=reply;
      window.cefQuery=q=>queueMicrotask(()=>q.onSuccess(JSON.stringify(reply(JSON.parse(q.request)))));
      new MutationObserver((_,observer)=>{
        const voice=document.querySelector('.voice-play');
        if(!voice)return;
        window.firstVoice=voice.getAttribute('aria-label');
        observer.disconnect();
      }).observe(document,{childList:true,subtree:true});
    },lang);
    await p.goto('https://ui.invalid/ai.html');
    await p.waitForFunction(()=>calls.includes('aiReady'));
    await p.locator('#recovery').waitFor();
    await p.locator('.table-tools').waitFor({state:'attached'});
    assert.equal(await p.evaluate(()=>firstVoice), lang==='ru-RU'?'Слушать голосовое':'Play voice message');
    await p.evaluate(()=>{
      window.originalAudio=document.querySelector('audio');
      window.originalReply=document.querySelector('.message.assistant .reply');
    });
    for(const locale of [lang,lang==='ru-RU'?'en-US':'ru-RU',lang]){
      const ru=locale==='ru-RU';
      await p.evaluate(locale=>RootedI18n.setLocale(locale),locale);
      const statuses=await p.evaluate(()=>{
        // Exercise recorder UI only, without starting/capturing audio.
        const bar={dataset:{}}, state={};
        const recorder=new RootedCompose.Recorder({bar,state});
        return ['recording','processing'].map(step=>{
          bar.dataset.state=step;
          recorder.refreshLabel();
          return state.textContent;
        });
      });
      assert.deepEqual(statuses,ru?['Запись…','Расшифровка на этом компьютере…']:['Recording…','Transcribing on this computer…']);
      assert.equal(await p.locator('.voice-play').getAttribute('aria-label'),ru?'Слушать голосовое':'Play voice message');
      assert.equal(await p.locator('.voice-text-toggle').textContent(),ru?'Показать текст':'Show transcript');
      await p.locator('.voice-text-toggle').evaluate(n=>n.click());
      assert.equal(await p.locator('.voice-text-toggle').textContent(),ru?'Скрыть текст':'Hide transcript');
      await p.locator('.voice-text-toggle').evaluate(n=>n.click());
      assert.equal(await p.locator('.message-action').getAttribute('aria-label'),ru?'Копировать ответ':'Copy reply');
      assert.equal(await p.locator('.message-action span').textContent(),ru?'Копировать':'Copy');
      assert.equal(await p.locator('.code-bar button').textContent(),ru?'Копировать':'Copy');
      assert.equal(await p.locator('.table-tool').last().textContent(),ru?'Скачать CSV':'Download CSV');
      assert.equal(await p.locator('.chat-media-action').textContent(),ru?'Сохранить':'Save');
      assert.equal(await p.locator('.message.error header').textContent(),ru?'Задача приостановлена':'Task paused');
      assert.equal(await p.locator('#retryModel').getAttribute('title'),(ru?'Новый запрос: ':'New request: ')+'Мой провайдер / test');
      assert.ok((await p.locator('#recoveryText').textContent()).startsWith(ru?'История':'Your chat'));
      assert.equal(await p.locator('.message.user .reply').textContent().then(x=>x.trim()),'Оставить этот текст как есть.');
      assert.equal(await p.locator('.message.assistant header').textContent(),'Моя модель');
      assert.equal(await p.locator('.message.assistant .reply p').first().textContent(),'Копировать ответ');
      assert.equal(await p.locator('.chat-media-caption').textContent(),'Моя иллюстрация');
      assert.equal(await p.locator('.message.error .reply').textContent().then(x=>x.trim()),'Сообщение провайдера');
      assert.equal(await p.locator('table tbody td').last().textContent(),'Скопировано');
      assert.equal(await p.locator('.code-block code').textContent().then(x=>x.trim()),'const s="Готово";');
      assert.equal(await p.locator('#prompt').inputValue(),'Мой текст');
      assert.equal(await p.evaluate(()=>originalAudio===document.querySelector('audio')&&originalReply===document.querySelector('.message.assistant .reply')),true);
    }
    assert.deepEqual(await p.evaluate(()=>calls.filter(x=>['aiVoiceTranscribe','aiRequest','aiTool','aiMediaFetch'].includes(x))),[]);
    assert.deepEqual(errors,[]);
    console.log('PASS',lang,'first label, recovery, audio, copy, CSV, media; original transcript, draft, code, labels in content and DOM untouched');
    await p.close();
  }
} finally { await browser.close(); }
