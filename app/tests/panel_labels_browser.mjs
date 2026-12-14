// Inert snapshots of the native display data. No keystrokes, writes or real user state.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {fileURLToPath} from 'node:url';
import {test,after} from 'node:test';
const {chromium} = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const browser=await chromium.launch();
after(()=>browser.close());
const source=new URL('../ui-source/', import.meta.url);
const files=new URL('../ui/', import.meta.url);

async function open(t,path,bindings=[]){
  const page=await browser.newPage({viewport:{width:1100,height:670},reducedMotion:'reduce'});
  const errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  t.after(async()=>{await page.close();assert.deepEqual(errors,[])});
  await page.route('**/*',route=>{
    const u=new URL(route.request().url());
    if(u.origin!=='https://ui.test'||!/^\/[a-zA-Z0-9._-]+$/.test(u.pathname))return route.abort();
    return route.fulfill({path:fileURLToPath(new URL(u.pathname.slice(1),files))});
  });
  await page.addInitScript(bindings=>{
    window.calls=[];
    window.cefQuery=q=>{
      const {cmd}=JSON.parse(q.request);
      calls.push(cmd);
      const data={
        hotkeysList:{bindings},sessionInfo:{sites:[{host:'Название.invalid'},{host:'second.invalid'}]},
        designGet:{api:'rooted.design/v1',revision:1,appearance:{theme:'dark',accent:'mint'}},
        settingsData:{theme:'dark',motion:'none'}
      }[cmd]||{};
      queueMicrotask(()=>q.onSuccess?.(JSON.stringify(data)));
      return 1;
    };
    window.localize=locale=>dispatchEvent(new CustomEvent('rooted-native',{detail:{type:'settingsChanged',locale}}));
  },bindings);
  await page.goto('https://ui.test/'+path);
  return page;
}

test('all default hotkey titles and action choices follow EN→RU→EN, custom labels stay verbatim',async t=>{
  const cpp=await readFile(new URL('../src/hotkeys.cc',import.meta.url),'utf8');
  const entries=[...cpp.matchAll(/K\("([a-z0-9_]+)","([a-z0-9_]+)","([^"]+)"/g)]
    .map(([,id,action,label])=>({id,action,label,enabled:true,custom:false,keys:'—'}));
  assert.equal(entries.length,40);
  const bindings=entries.concat([
    {id:'custom1',action:'new_tab',label:'Новая вкладка',keys:'—',enabled:true,custom:true},
    {id:'custom2',action:'new_tab',label:'Заметки & {value}',keys:'—',enabled:true,custom:true}
  ]);
  const page=await open(t,'hotkeys.html',bindings);
  await page.locator('.hotkey-row strong').first().waitFor();
  for(const locale of ['en-US','ru-RU','en-US']){
    await page.evaluate(locale=>localize(locale),locale);
    const catalog=JSON.parse(await readFile(new URL('locales/shell/'+locale+'.json',source),'utf8'));
    const labels=entries.map(e=>catalog['hotkeys.builtin.'+e.id]);
    if(locale==='ru-RU')assert.deepEqual(labels,entries.map(e=>e.label));
    else assert.ok(labels.every(e=>e&&!/[А-Яа-я]/.test(e)));
    assert.deepEqual(await page.locator('.hotkey-row strong').allTextContents(),[...labels,'Новая вкладка','Заметки & {value}']);
    const choices=new Map();
    entries.forEach((entry,i)=>{if(!choices.has(entry.action))choices.set(entry.action,labels[i].replace(/ · .*/,''))});
    const options=await page.locator('select').evaluateAll(selects=>[...selects.find(s=>[...s.options].some(o=>o.value==='new_tab')).options].map(o=>[o.value,o.textContent]));
    assert.deepEqual(options,[...choices]);
  }
  assert.deepEqual(await page.evaluate(()=>calls.filter(c=>c.startsWith('hotkeys'))),['hotkeysList']);
});

test('session count and host suffix change without replacing sites or fetching a second snapshot',async t=>{
  const page=await open(t,'session.html?count=21&hosts=first.invalid,second.invalid');
  await page.waitForFunction(()=>document.querySelector('#sessionSites span')?.title==='Название.invalid');
  assert.equal(await page.locator('#countWord').textContent(),'tabs');
  await page.evaluate(()=>{window.savedDot=document.querySelector('#sessionSites span');document.querySelector('#no').focus()});
  for(const locale of ['ru-RU','en-US','ru-RU','en-US']){
    await page.evaluate(locale=>localize(locale),locale);
    const en=locale==='en-US';
    assert.equal(await page.locator('#count').textContent(),'21');
    assert.equal(await page.locator('#countWord').textContent(),en?'tabs':'вкладка');
    assert.equal(await page.locator('#sessionHosts').textContent(),en?' · first.invalid, second.invalid and 19 more':' · first.invalid, second.invalid и ещё 19');
    assert.ok(await page.evaluate(()=>savedDot===document.querySelector('#sessionSites span')&&savedDot.title==='Название.invalid'&&document.activeElement.id==='no'));
  }
  assert.deepEqual(await page.evaluate(()=>calls.filter(c=>c.startsWith('session'))),['sessionInfo']);
});

test('reused confirmation respects the current locale, tab count and download count',async t=>{
  const page=await open(t,'confirm.html?count=3&downloads=0');
  await page.evaluate(()=>document.querySelector('#no').focus());
  for(const [locale,count,downloads,title] of [['en-US',3,0,'Close the browser?'],['ru-RU',5,2,'Закрыть браузер?'],['en-US',4,1,'Close the browser?']]){
    const state=await page.evaluate(locale=>{
      localize(locale);
      return {focus:document.activeElement.id, decisions:calls.filter(c=>['closeYes','closeNo'].includes(c))};
    },locale);
    assert.deepEqual(state,{focus:'no',decisions:[]});
    await page.evaluate(({count,downloads})=>{
      window.__rootedEvent({type:'confirmClose',count,downloads});
    },{count,downloads});
    assert.equal(await page.locator('h1').textContent(),title);
    assert.equal(await page.locator('#count').textContent(),String(count));
    assert.equal(await page.locator('#downloadsNote').isVisible(),downloads>0);
    assert.deepEqual(await page.evaluate(()=>calls.filter(c=>['closeYes','closeNo'].includes(c))),[]);
    if(downloads)assert.equal(await page.locator('#downloads').textContent(),String(downloads));
  }
});
