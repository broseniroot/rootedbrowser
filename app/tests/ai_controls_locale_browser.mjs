// Only local built-in UI text is translated. Generated/user data, selected
// provider/model names and the prompts behind quick actions must survive.
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
const {chromium} = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const browser = await chromium.launch({headless:true});
const ui = new URL('../ui/',import.meta.url);
const provider = 'Пользовательский provider';
const model = 'model-A';
try {
  for (const lang of ['en-US','ru-RU']) {
    const p = await browser.newPage({viewport:{width:420,height:840},reducedMotion:'reduce'});
    p.setDefaultTimeout(5000);
    const errors=[];
    p.on('pageerror',e=>errors.push(e.message));
    await p.route('**/*',r=>{
      const u=new URL(r.request().url());
      if (u.origin!=='https://ui.invalid' || !/^\/[a-zA-Z0-9.-]+\.(html|css|js|woff2)$/.test(u.pathname)) return r.abort();
      return r.fulfill({path:fileURLToPath(new URL(u.pathname.slice(1),ui))});
    });
    await p.addInitScript(({lang,provider,model})=>{
      window.__ROOTED_LOCALE__=lang;
      window.calls=[];
      const reply=d=>{
        calls.push(d.cmd);
        if (d.cmd==='aiConfigGet') return {providers:[{id:'a',name:provider,enabled:true,models:[model],kind:'openai'}]};
        if (d.cmd==='aiChatsList') return {chats:d.q==='check'?[{id:'sample',title:'Моя заметка',snippet:'Текст проекта',agents:2}]:[]};
        if (d.cmd==='skillsList') return {skills:[]};
        if (d.cmd==='settingsData') return {displayName:'Артур',theme:'dark',motion:'none'};
        return {};
      };
      window.__ROOTED_AI_TEST__=reply;
      window.cefQuery=q=>queueMicrotask(()=>q.onSuccess(JSON.stringify(reply(JSON.parse(q.request)))));
    },{lang,provider,model});
    await p.goto('https://ui.invalid/ai.html');
    await p.waitForFunction(()=>calls.includes('aiReady'));
    await p.fill('#prompt','Пользовательский текст: Change language');
    const quick = p.locator('#quickActions [data-quick=summary]');
    const original=await quick.getAttribute('data-prompt');
    const option=await p.locator('#model').inputValue();
    for(const code of [lang,lang==='en-US'?'ru-RU':'en-US',lang]) {
      await p.evaluate(locale=>RootedI18n.setLocale(locale),code);
      const ru=code==='ru-RU';
      assert.equal(await p.locator('#contextToggle').getAttribute('title'),ru?'Открепить страницу':'Detach page');
      assert.equal(await p.locator('#send').getAttribute('aria-label'),ru?'Отправить':'Send');
      assert.equal(await p.locator('#prompt').getAttribute('placeholder'),ru?'Спросите об этой странице…':'Ask about this page…');
      assert.equal(await p.locator('#prompt').inputValue(),'Пользовательский текст: Change language');
      assert.equal(await quick.getAttribute('data-prompt'),original);
      assert.equal(await quick.locator('div').evaluate(e=>e.firstChild.data),ru?'Выделить главное':'Summarize');
      assert.equal(await p.locator('#model').inputValue(),option);
      assert.equal(await p.locator('#model option').first().textContent(),provider+' · '+model);
      await p.click('#modelChip');
      assert.equal(await p.locator('.picker-heading strong').textContent(),ru?'Выберите модель':'Choose a model');
      assert.equal(await p.locator('.model-search').getAttribute('aria-label'),ru?'Поиск модели':'Search models');
      assert.equal(await p.locator('.picker-auto .picker-model-name').textContent(),ru?'Авто':'Auto');
      await p.keyboard.press('Escape');
    }
    // Rebinding history controls must not trigger storage requests, replace
    // the focused button, or rewrite a user-provided title or snippet.
    await p.click('#aiMenuToggle');
    await p.click('#historyOpen');
    await p.locator('.history-empty').waitFor();
    for (const code of ['en-US','ru-RU']) {
      const ru=code==='ru-RU';
      await p.evaluate(locale=>RootedI18n.setLocale(locale),code);
      assert.equal(await p.locator('.chat-jump-button').getAttribute('aria-label'),ru?'К последнему сообщению':'Jump to latest message');
      assert.equal(await p.locator('.history-empty strong').textContent(),ru?'Здесь будут ваши диалоги':'Your chats will appear here');
      assert.equal(await p.locator('#historyStatus').textContent(),ru?'0 · сохранено':'0 · saved');
    }
    await p.fill('#chatSearch','check');
    await p.locator('.saved-chat-open').waitFor();
    await p.focus('.saved-chat-open');
    const count=await p.evaluate(()=>calls.filter(c=>c==='aiChatsList').length);
    for (const code of ['en-US','ru-RU']) {
      const ru=code==='ru-RU';
      await p.evaluate(locale=>RootedI18n.setLocale(locale),code);
      assert.equal(await p.locator('.saved-chat-open strong').textContent(),'Моя заметка');
      assert.equal(await p.locator('.saved-chat-snippet').textContent(),'Текст проекта');
      assert.equal(await p.locator('.saved-chat-open').evaluate(n=>n===document.activeElement),true);
      assert.equal(await p.locator('.saved-chat button').last().getAttribute('aria-label'),ru?'Удалить диалог':'Delete chat');
      assert.equal(await p.locator('.saved-chat-agents summary').textContent(),ru?'Агенты · 2':'Agents · 2');
      assert.equal(await p.evaluate(()=>calls.filter(c=>c==='aiChatsList').length),count);
    }
    await p.click('#historyClose');
    const views = {
      glass:['.vw-sub','How can I help today?','Чем помочь сегодня?'],
      cosmos:['.vw-side-card strong','Your models','Свои модели'],
      studio:['.vw-title','AI chat','ИИ-чат'],
      paper:['.vw-title-btn span','New chat','Новый чат'],
      graphite:['.vw-title-btn span','New chat','Новый чат'],
      neon:['.vw-who-sub','Browser assistant','Помощник в браузере'],
      editorial:['.vw-ask','How can I help?','Чем могу помочь?'],
    };
    await p.evaluate(()=>window.originalPrompt=document.getElementById('prompt'));
    for(const [style,[selector,en,ru]] of Object.entries(views)) {
      await p.evaluate(style=>RootedAiViews.apply(style),style);
      for(const locale of ['ru-RU','en-US']) {
        await p.evaluate(locale=>RootedI18n.setLocale(locale),locale);
        assert.equal(await p.locator(selector).first().textContent(),locale==='ru-RU'?ru:en);
        assert.equal(await p.locator('#prompt').inputValue(),'Пользовательский текст: Change language');
        assert.equal(await p.evaluate(()=>document.getElementById('prompt')===window.originalPrompt),true);
        assert.equal(await p.locator('#model').inputValue(),option);
      }
    }
    await p.evaluate(()=>RootedAiViews.apply('base'));
    assert.equal(await p.locator('#vwRoot,#vwStash').count(),0);
    assert.ok((await p.locator('#newChat').textContent()).includes('New chat'));
    assert.equal(await p.evaluate(()=>calls.includes('aiRequest')),false);
    assert.deepEqual(errors,[]);
    console.log('PASS',lang,'composer, quick actions, picker, history, seven views, live language, unchanged draft and prompts');
    await p.close();
  }
}finally{await browser.close()}
