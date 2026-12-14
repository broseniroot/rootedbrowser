// Real UI, synthetic drop events and a local in-memory provider fixture.
// No real image, document, clipboard, account, profile or service is used.
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const ui=new URL('../ui/',import.meta.url);
const browser=await chromium.launch({headless:true});
try {
  const p=await browser.newPage({viewport:{width:510,height:880},reducedMotion:'reduce'});
  p.setDefaultTimeout(7000);
  const errors=[];
  p.on('pageerror',e=>errors.push(e.message));
  await p.route('**/*',r=>{
    const u=new URL(r.request().url());
    if(u.origin!=='https://ui.invalid'||!/^\/[a-zA-Z0-9.-]+\.(html|css|js|woff2)$/.test(u.pathname))return r.abort();
    return r.fulfill({path:fileURLToPath(new URL(u.pathname.slice(1),ui))});
  });
  await p.addInitScript(()=>{
    window.__ROOTED_LOCALE__='en-US';
    localStorage.setItem('rooted.ai.lastChat','test');
    window.calls=[];window.saves=[];let revision=1;
    const reply=d=>{
      calls.push(d.cmd);
      switch(d.cmd){
      case 'aiChatGet':return {revision,document:{
        draft:'Мой черновик',messages:[],
        draftImages:[{name:'Убрать изображение',width:1,height:1,dataUrl:'data:image/gif;base64,R0lGODlhAQABAAD/ACwAAAAAAQABAAACADs='}],
        draftContext:[{url:'https://example.invalid',title:'Страница'},{label:'Файл · Название',text:'Текст',origin:'chat'}]
      }};
      case 'aiChatPut':saves.push(structuredClone(d.document));return {revision:++revision};
      case 'aiConfigGet':return {providers:[]};
      case 'aiTool':return {tabs:[],active:null};
      case 'settingsData':return {theme:'dark',motion:'none'};
      case 'skillsList':return {skills:[]};
      default:return {};
      }
    };
    window.__ROOTED_AI_TEST__=reply;
    window.cefQuery=q=>queueMicrotask(()=>q.onSuccess(JSON.stringify(reply(JSON.parse(q.request)))));
  });
  await p.goto('https://ui.invalid/ai.html');
  await p.waitForFunction(()=>calls.includes('aiReady'));
  await p.evaluate(()=>{
    const dataTransfer=new DataTransfer();
    dataTransfer.items.add(new File(['Убрать все вложения'],'План.txt',{type:'text/plain'}));
    dataTransfer.items.add(new File([''],'ignore.bin',{type:'application/octet-stream'}));
    document.dispatchEvent(new DragEvent('drop',{dataTransfer,bubbles:true,cancelable:true}));
  });
  await p.waitForFunction(()=>document.querySelector('#contextAttachments').textContent.includes('План.txt'));
  const text=s=>p.locator(s).textContent();
  const set=locale=>p.evaluate(code=>RootedI18n.setLocale(code),locale);
  await p.focus('.image-attachment button');
  await p.evaluate(()=>window.original=document.activeElement);
  for(const locale of ['en-US','ru-RU','en-US']){
    await set(locale);
    const ru=locale==='ru-RU';
    assert.equal(await text('.context-clear'),ru?'Убрать все вложения':'Remove all attachments');
    assert.equal(await p.locator('.image-attachment button').getAttribute('aria-label'),ru?'Убрать изображение':'Remove image');
    assert.equal(await p.locator('#contextAttachments span button').first().getAttribute('aria-label'),ru?'Убрать контекст':'Remove context');
    const content=await text('#contextAttachments');
    assert.ok(content.includes((ru?'Страница':'Page')+' · Страница'));
    assert.ok(content.includes('Файл · Название · «Текст»'));
    assert.ok(content.includes((ru?'Файл':'File')+' · План.txt · «Убрать все вложения»'));
    assert.ok((await text('#contextNote')).startsWith(ru?'Пропущено файлов: 1':'Files skipped: 1'));
    assert.equal(await p.locator('.image-attachment img').getAttribute('alt'),'Убрать изображение');
    assert.equal(await p.locator('#prompt').inputValue(),'Мой черновик');
    assert.ok(await p.evaluate(()=>original===document.activeElement));
  }
  await p.waitForFunction(()=>saves.some(d=>d.draftContext?.some(x=>x.label==='Файл · План.txt'&&x.text==='Убрать все вложения')));
  await p.click('#attachMenuToggle');
  await p.click('#attachSelection');
  assert.ok((await text('#contextNote')).startsWith('Select text on a page first.'));
  await set('ru-RU');
  assert.ok((await text('#contextNote')).startsWith('Сначала выделите текст на веб-странице.'));
  await p.click('.context-clear');
  assert.equal(await text('#contextNote'),'Вложения убраны из следующего сообщения');
  await set('en-US');
  assert.equal(await text('#contextNote'),'Attachments removed from the next message.');
  await p.click('#send');
  assert.equal(await text('#contextNote'),'Add a model in connection settings first.');
  assert.equal(await p.locator('#prompt').inputValue(),'Мой черновик');
  assert.equal(await p.evaluate(()=>calls.includes('aiRequest')),false);
  assert.deepEqual(errors,[]);
  console.log('PASS synthetic attachments, selection failure, no model, EN ↔ RU, unchanged draft, file, image and saved content');
}finally{await browser.close()}
