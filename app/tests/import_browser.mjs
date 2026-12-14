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
  const html=`<!doctype html><body><div id="importBrowsers"></div><div id="importResult"></div><div id="importProgress"><progress></progress><span></span></div><div><button id="importStart">Run</button><button id="importRefresh">Scan</button><button id="importHtml">HTML</button>${optional?'<button id="importCookieTransfer">Cookies</button><button id="importPasswordsCsv">CSV</button>':''}</div><div id="importNotice"></div><div id="importSummary"></div><label><input type="checkbox" data-import-type="cookies" checked>Cookies</label></body>`;
  await context.route('**/*',r=>r.fulfill({contentType:'text/html',body:html}));
  const page=await context.newPage(),errors=[];page.on('pageerror',e=>errors.push(e.message));await page.goto('https://import.test');
  await page.evaluate(({native,section,scan})=>{
    window.calls=[];window.pending=[];window.complete=()=>({completed:true,ok:true,partial:false,bookmarks:0,history:0,cookies:0,passwords:0,unsupportedCookies:0,unsupportedPasswords:0});
    const dispatch=(d,resolve,reject)=>{
      calls.push(d.cmd);
      if(d.cmd==='setupHandoff')resolve({present:false});
      else if(d.cmd==='importScan')resolve(scan);
      else pending.push({d,resolve,reject});
    };
    if(native)window.cefQuery=q=>dispatch(JSON.parse(q.request),v=>q.onSuccess(JSON.stringify(v)),e=>q.onFailure(-1,e));
    const R={sectionActive(){},toast(){},json:(payload,args)=>new Promise((resolve,reject)=>dispatch(typeof payload==='string'?{...args,cmd:payload}:payload,resolve,reject))};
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
  console.log(`${count}/5 production import UI Chromium checks passed. Native import not executed.`);
}finally{await browser.close()}
