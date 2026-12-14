// Real Chromium DOM/submit events; Windows picker, vault and CEF bridge mocked.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const app=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const browser=await chromium.launch({headless:true,args:['--no-sandbox']});
let count=0;
async function fixture({native=true,optional=true,scan={browsers:[]}}={}) {
  const context=await browser.newContext();
  const source=await fs.readFile(path.join(app,'ui-source/pages.js'),'utf8');
  const section=source.slice(source.indexOf('if(page==="import"){'),source.indexOf('if(page==="hotkeys"){'));
  const html=`<!doctype html><meta charset="utf-8"><body><div id="importBrowsers"></div><div id="importResult"></div><div id="importProgress" hidden><div><span>Не закрывайте Rooted</span></div><progress></progress><span>Подготовка…</span></div><div><button id="importStart">Run</button><button id="importRefresh">Scan</button><button id="importHtml">HTML</button>${optional?'<button id="importCookieTransfer">Cookies</button><button id="importPasswordsCsv">CSV</button>':''}</div><div id="importNotice"></div><div id="importSummary"></div><label><input type="checkbox" data-import-type="cookies" checked>Cookies</label><label><input type="checkbox" data-import-type="bookmarks">Закладки</label></body>`;
  await context.route('**/*',r=>r.fulfill({contentType:'text/html',body:html}));
  const page=await context.newPage(),errors=[];page.on('pageerror',e=>errors.push(e.message));await page.goto('https://import.test');
  await page.evaluate(({native,section,scan})=>{
    window.calls=[];window.pending=[];window.notices=[];window.complete=()=>({completed:true,ok:true,partial:false,bookmarks:0,history:0,cookies:0,passwords:0,unsupportedCookies:0,unsupportedPasswords:0});
    const dispatch=(d,resolve,reject)=>{
      calls.push(d.cmd);
      if(d.cmd==='setupHandoff')resolve({present:false});
      else if(d.cmd==='importScan')resolve(scan);
      else pending.push({d,resolve,reject});
    };
    if(native)window.cefQuery=q=>dispatch(JSON.parse(q.request),v=>q.onSuccess(JSON.stringify(v)),e=>q.onFailure(-1,e));
    const R={sectionActive(){},toast:message=>notices.push(message),json:(payload,args)=>new Promise((resolve,reject)=>dispatch(typeof payload==='string'?{...args,cmd:payload}:payload,resolve,reject))};
    const $=id=>document.getElementById(id),page='import',esc=s=>String(s||'');eval(section);
  },{native,section,scan});
  assert.deepEqual(await page.evaluate(()=>calls),['setupHandoff','importScan']);
  return {context,page,errors,close:async()=>{assert.deepEqual(errors,[]);await context.close();}};
}
try {
  {
    const f=await fixture();try{
      await f.page.click('#importCookieTransfer');await f.page.locator('dialog input[type="password"]').fill('TEST_ONLY_transfer_password');
      await f.page.getByRole('button',{name:'Выбрать файл и импортировать'}).click();assert.equal(await f.page.evaluate(()=>pending.length),0,'consent required');
      assert.deepEqual(await f.page.evaluate(()=>calls),['setupHandoff','importScan']);
      await f.page.locator('dialog input[type="checkbox"]').check();await f.page.getByRole('button',{name:'Выбрать файл и импортировать'}).click();
      await f.page.locator('dialog').waitFor({state:'detached'});assert.equal(await f.page.locator('input[type="password"]').count(),0);
      assert.deepEqual(await f.page.evaluate(()=>pending[0].d),{cmd:'importCookieTransfer',consent:true,passphrase:'TEST_ONLY_transfer_password'});
      assert.equal(await f.page.locator('#importStart').isDisabled(),true);
      await f.page.evaluate(()=>pending[0].resolve({...complete(),ok:false,partial:true,readErrors:1,errors:[{type:'cookies',code:'wrong_transfer_password_or_damaged_file'}]}));
      await f.page.waitForFunction(()=>!document.querySelector('#importStart').disabled);
      assert.match(await f.page.locator('#importResult').textContent(),/Неверный пароль файла переноса или файл повреждён/);
      assert.match(await f.page.locator('#importResult').textContent(),/^Импорт завершён с пропусками или ошибками/);count++;
    }finally{await f.close()}
  }
  {
    const f=await fixture();try{
      await f.page.click('#importPasswordsCsv');assert.equal(await f.page.locator('dialog input[type="password"]').isVisible(),false);
      await f.page.getByRole('button',{name:'Выбрать файл и импортировать'}).click();
      assert.equal(await f.page.evaluate(()=>pending.length),0,'CSV also requires consent');
      await f.page.locator('dialog input[type="checkbox"]').check();await f.page.getByRole('button',{name:'Выбрать файл и импортировать'}).click();
      assert.deepEqual(await f.page.evaluate(()=>pending[0].d),{cmd:'importPasswordsCsv',consent:true,passphrase:''});
      await f.page.evaluate(()=>pending[0].resolve({...complete(),cancelled:true}));await f.page.waitForFunction(()=>!document.querySelector('#importStart').disabled);
      assert.match(await f.page.locator('#importResult').textContent(),/^Импорт отменён\./);count++;
    }finally{await f.close()}
  }
  {
    const f=await fixture({native:false});try{
      await f.page.click('#importCookieTransfer');await f.page.locator('dialog input[type="checkbox"]').check();await f.page.locator('dialog input[type="password"]').fill('TEST_ONLY_unavailable');await f.page.getByRole('button',{name:'Выбрать файл и импортировать'}).click();
      assert.match(await f.page.locator('#importResult').textContent(),/только внутри ROOTED/);await f.page.locator('dialog').waitFor({state:'detached'});assert.equal(await f.page.evaluate(()=>pending.length),0);count++;
    }finally{await f.close()}
  }
  {
    const f=await fixture({optional:false});try{assert.equal(await f.page.locator('#importStart').isDisabled(),false);await f.page.click('#importHtml');assert.equal(await f.page.evaluate(()=>pending[0].d.cmd),'importBookmarksHtml');count++;}finally{await f.close()}
  }
  {
    const f=await fixture({scan:{browsers:[{id:'fixture',name:'Chrome',kind:'chromium',version:'144.0.7559.261',profile:'Synthetic profile',bookmarks:0,bookmarksStatus:'source_missing',history:null,historyError:'database_open_failed',cookies:42,passwords:null,passwordsError:'firefox_nss_unsupported'}],dbErrors:1,cookieNotice:'Прямой импорт App-Bound v20 не поддерживается'}});try{
      await f.page.waitForSelector('.import-card');const text=await f.page.locator('#importBrowsers').textContent();
      assert.match(text,/144\.0\.7559\.261/);assert.match(text,/Файл ещё не создан/);assert.match(text,/закройте исходный браузер/);assert.match(text,/используйте CSV/);assert.doesNotMatch(text,/Unknown/);assert.match(text,/Часть данных недоступна/);
      assert.equal(await f.page.locator('.import-counts strong').nth(0).textContent(),'0');assert.equal(await f.page.locator('.import-counts strong').nth(1).textContent(),'—');assert.equal(await f.page.locator('.import-counts strong').nth(2).textContent(),'42');count++;
    }finally{await f.close()}
  }
  {
    const f=await fixture({scan:{browsers:[{id:'a',name:'Example',profile:'A',bookmarks:4,history:0,cookies:0,passwords:0}]}});try{
      const p=f.page,start=p.locator('#importStart'),result=p.locator('#importResult'),progress=p.locator('#importProgress');
      await p.uncheck('.import-profile');await start.click();
      await p.check('.import-profile');await p.uncheck('[data-import-type=cookies]');await start.click();
      assert.deepEqual(await p.evaluate(()=>notices),['Выберите хотя бы один профиль.','Выберите хотя бы один тип данных.']);
      assert.deepEqual(await p.evaluate(()=>calls),['setupHandoff','importScan']);
      await p.check('[data-import-type=bookmarks]');await start.click();
      assert.deepEqual(await p.evaluate(()=>pending[0].d),{cmd:'importRun',profiles:['a'],types:['bookmarks']});
      assert.equal(await start.isDisabled(),true);assert.equal(await progress.isVisible(),true);
      assert.equal(await progress.locator('div span').innerText(),'Не закрывайте Rooted');
      assert.match(await progress.locator('progress + span').innerText(),/^Читаем источники, переносим записи и ждём сохранения cookies/);
      for(const [phase,label] of [['selecting','выбор файла'],['reading','чтение источников'],['applying','импорт записей'],['flushing','сохранение cookies']]){
        await p.click('#importStatus');assert.equal(await p.evaluate(()=>pending.at(-1).d.cmd),'importStatus');
        await p.evaluate(phase=>pending.at(-1).resolve({phase,completed:false,cookies:0}),phase);
        assert.ok((await result.innerText()).includes(label));assert.equal(await start.isDisabled(),true);
      }
      await p.click('#importCancel');assert.equal(await p.evaluate(()=>pending.at(-1).d.cmd),'importCancel');
      await p.evaluate(()=>pending.at(-1).resolve({cancelRequested:true}));
      assert.match(await result.innerText(),/^Отмена запрошена/);assert.equal(await start.isDisabled(),true);
      await p.evaluate(()=>pending[0].resolve({...complete(),cancelled:true}));
      assert.match(await result.innerText(),/^Импорт отменён\./);assert.equal(await start.isDisabled(),false);
      assert.equal(await progress.isVisible(),false);count++;
    }finally{await f.close()}
  }
  {
    const f=await fixture();try{
      const p=f.page,start=p.locator('#importStart'),result=p.locator('#importResult');
      await p.click('#importHtml');await p.evaluate(()=>pending[0].reject(new Error('Could not start import.')));
      assert.match(await result.innerText(),/Не удалось начать импорт/);
      assert.equal(await start.isDisabled(),true);
      await p.click('#importStatus');await p.evaluate(()=>pending.at(-1).resolve({}));
      assert.match(await result.innerText(),/Не удалось узнать статус импорта/);
      await p.click('#importCancel');await p.evaluate(()=>pending.at(-1).resolve({}));
      assert.match(await result.innerText(),/Браузер не подтвердил отмену импорта/);
      await p.click('#importStatus');await p.evaluate(()=>pending.at(-1).resolve({...complete(),bookmarks:3}));
      assert.match(await result.textContent(),/^Импорт завершён\nПринято закладок: 3/);
      assert.equal(await start.isDisabled(),false);count++;
    }finally{await f.close()}
  }
  console.log(`${count}/7 production import UI Chromium checks passed. Native import not executed.`);
}finally{await browser.close()}
