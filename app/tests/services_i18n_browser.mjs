// Synthetic CEF bridge only. All pages and assets are served from the generated tree.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const ui=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'../ui');
const browser=await chromium.launch({headless:true,args:['--no-sandbox']});
const locales=['en-US','ru-RU'];
const failures=[];
async function test(name,locale,invalid=false) {
  const ctx=await browser.newContext();
  const errors=[];
  try {
    await ctx.route('**/*', async route=>{
      const url=new URL(route.request().url()),asset=path.basename(url.pathname);
      if(url.origin!=='https://ui.test') return route.abort();
      try {
        const source=await fs.readFile(path.join(ui,asset),'utf8');
        const body=asset.endsWith('.html')?source.replaceAll('src="rooted://app/','src="/'):source;
        await route.fulfill({body,contentType:asset.endsWith('.js')?'text/javascript':asset.endsWith('.css')?'text/css':'text/html'});
      } catch { await route.fulfill({status:404,body:''}); }
    });
    await ctx.addInitScript(({lang,invalid})=>{
      window.__ROOTED_LOCALE__=lang;
      window.commands=[];
      window.cefQuery=q=>{
        const {cmd}=JSON.parse(q.request);
        window.commands.push(cmd);
        const counters={total:2,blocked:2,ads:2};
        const results={
          settingsData:{theme:'dark',accent:'mint',motion:'none',locale:lang},
          downloadsList:{live:[{id:1,name:'Пауза.zip',state:'progress',percent:50,received:512,total:1024,speed:128,remaining:4}]},
          shieldsState:invalid?(location.pathname.endsWith('popup.html')?{host:'fixture.test'}:{}):{site:{},global:{},host:'fixture.test',counters,session:counters,lifetime:counters,sites:[],lists:{network:18,cosmetic:3}},
          aiConfigGet:{providers:[{id:'test',name:'Новое подключение',models:['Моя модель']}]},
          notificationsGet:{},mcpList:{presets:[],servers:[{id:'test',name:'Проверить',enabled:true,status:'idle',transport:'stdio',args:[],confirm:'all'}]}
        };
        queueMicrotask(()=>q.onSuccess?.(JSON.stringify(results[cmd]||{})));
      };
    },{lang:locale,invalid});
    const p=await ctx.newPage();
    p.setDefaultTimeout(4000);
    p.on('pageerror',e=>errors.push(e.message));
    await p.goto('https://ui.test/'+name+'.html');
    const text=sel=>p.locator(sel).first().textContent();
    for(const lang of [locale, ...locales.filter(l=>l!==locale)]) {
      const ru=lang==='ru-RU';
      assert.equal(await p.evaluate(()=>RootedI18n.locale),lang);
      if(invalid) {
        const error = p.locator(name==='shields'?'#shieldsStatus':'#status');
        assert.equal(await error.isVisible(),true);
        assert.ok((await error.textContent()).includes(ru?'Откройте':'Open'));
      } else if(name.startsWith('downloads')){
        const pause=p.locator('[data-download-id] .actions button').first();
        assert.equal(await pause.getAttribute('aria-label'),ru?'Пауза':'Pause');
        assert.equal(await text('[data-download-id] .name'),'Пауза.zip');
        const info=await text('[data-download-id] .info');
        assert.ok(info.includes(ru?'осталось 4 с':'4 s left'),info);
        assert.ok(info.includes(ru?'1.0 КБ':'1.0 KB'),info);
      } else if(name==='shields'){
        assert.equal(await text('#global-ads-label strong'),ru?'Блокировать рекламу':'Block ads');
        assert.equal(await text('#countSiteLabel'),ru?'запроса на этом сайте':'requests on this site');
      } else if(name==='shields-popup'){
        assert.equal(await text('#row-ads'),ru?'Блокировать рекламу':'Block ads');
        assert.equal(await text('#countLabel'),ru?'запроса заблокировано здесь':'requests blocked here');
        assert.equal(await text('#host'),'fixture.test');
      } else if(name==='settings'){
        assert.equal(await text('#mcpList .mcp-row-info strong'),'Проверить');
        assert.equal(await text('#mcpList .mcp-accounts-title'),ru?'Аккаунты':'Accounts');
        assert.equal(await text('#notify-discord-state'),ru?'Не подключён':'Not connected');
        assert.equal(await text('#notify-telegram-saved'),ru?'Токен не задан':'No token set');
      } else if(name==='providers'){
        assert.equal(await text('.provider-label'),'Новое подключение');
        assert.equal(await text('#pEnabled'),ru?'Включено':'Enabled');
        assert.equal(await text('.model-id'),'Моя модель');
        assert.equal(await text('#fallbackChoice option'),ru?'Не выбрана':'Not selected');
      }
      if (name==='providers') {
        const field=p.locator('.model-edit input[type="text"]').first();
        if(lang===locale) {
          await field.evaluate(node=>{node.closest('details').open=true;node.value='未保存 · Черновик';});
        }
        assert.equal(await field.inputValue(),'未保存 · Черновик');
        assert.equal(await field.evaluate(node=>node.closest('details').open),true);
        assert.equal(await text('.model-edit button.remove-model'),ru?'Удалить модель':'Remove model');
      }
      if (name==='settings') {
        if(lang===locale) await p.evaluate(()=>{
          document.getElementById('mcpAddCustom').click();
          document.getElementById('mcpName').value='Свой MCP-сервер';
          document.getElementById('mcpAddEnv').click();
        });
        assert.equal(await p.locator('#mcpName').inputValue(),'Свой MCP-сервер');
        assert.equal(await text('#mcpFormTitle'),ru?'Свой MCP-сервер':'Custom MCP server');
        assert.equal(await p.locator('#mcpForm .mcp-kv button').first().getAttribute('aria-label'),ru?'Удалить строку':'Remove row');
        assert.ok((await text('#mcpConsentText')).includes(ru?'Разрешаю ROOTED':'I allow ROOTED'));
      }
      if (lang===locale) {
        const before=await p.evaluate(()=>commands.length);
        await p.evaluate(next=>{ RootedI18n.setLocale(next);return new Promise(r=>requestAnimationFrame(()=>requestAnimationFrame(r)));},locales.find(l=>l!==locale));
        const calls=await p.evaluate(n=>commands.slice(n),before);
        assert.ok(!calls.some(c=>/Save|Set$|Test|Call|Open|Control|Reveal|Login/.test(c)),calls.join(','));
      }
    }
    assert.deepEqual(errors,[]);
    console.log('PASS',name,locale,invalid?'incomplete state and live switch':'and live switch');
  } catch(e) { failures.push(name+' '+locale+' invalid='+invalid); console.log('FAIL',name,locale,'invalid='+invalid, e.message,errors); }
  finally {await ctx.close();}
}
try {
  for(const name of ['downloads','downloads-popup','shields','shields-popup','settings','providers'])
    for(const lang of locales)await test(name,lang);
  for(const name of ['shields','shields-popup'])
    for(const lang of locales)await test(name,lang,true);
} finally { await browser.close(); }
assert.deepEqual(failures,[]);
