// Generated pages, an inert CEF stub and fictional display data only.
// No profile access, imports, downloads, system dialogs or external requests.
import assert from "node:assert/strict";
import fs from "node:fs/promises";
import path from "node:path";
import {fileURLToPath} from "node:url";
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE || "playwright");
const app=path.resolve(path.dirname(fileURLToPath(import.meta.url)),"..");
const ui=process.env.ROOTED_TEST_UI || path.join(app,"ui");
const source=await fs.readFile(path.join(app,"src/import_wizard.cc"),"utf8");
const notice=source.match(/SetString\("cookieNotice", "([^"]+)"\)/)?.[1];
assert.ok(notice,"Missing native scan notice");
const inactive="Импорт доступен только на активной странице импорта.";
const missing="Файл не найден на диске";
const finished="Загрузка уже завершена или действие недоступно.";
const folder=String.raw`D:\Пример <&> {path}\Demo`;
const blocked="Неизвестная ошибка <b>demo</b>";
const browser=await chromium.launch({headless:true,args:["--no-sandbox"]});
let passed=0;
const failures=[];

async function check(name,lang,run){
  const ctx=await browser.newContext({serviceWorkers:"block"});
  const errors=[];
  try{
    await ctx.route("**/*",async route=>{
      const url=new URL(route.request().url());
      if(url.origin!=="https://ui.test"){
        errors.push("Unexpected request: "+url.origin);
        return route.abort();
      }
      const asset=path.basename(url.pathname);
      const raw=await fs.readFile(path.join(ui,asset),"utf8");
      const body=asset.endsWith(".html")?raw.replaceAll('src="rooted://app/','src="/'):raw;
      await route.fulfill({body,contentType:asset.endsWith(".js")?"text/javascript":asset.endsWith(".css")?"text/css":"text/html"});
    });
    await ctx.addInitScript(({lang,notice,inactive,missing,finished,folder,blocked})=>{
      window.__ROOTED_LOCALE__=lang;
      window.calls=[];
      const profile={id:"sample",name:"Chrome · Образец",kind:"chromium",profile:folder,
                     bookmarks:1,history:null,historyError:"database_count_invalid",cookies:0,passwords:0};
      const scan={browsers:[profile],cookieNotice:notice,dbErrors:1};
      const downloads={d:[{id:1,name:missing,path:folder,state:"completed"}],
                       live:[{id:2,name:"Демо",state:"progress",percent:14}]};
      window.cefQuery=q=>{
        const request=JSON.parse(q.request);
        const {cmd}=request;
        calls.push(request);
        const reply=data=>q.onSuccess?.(JSON.stringify(data));
        const fail=message=>q.onFailure?.(-2,message);
        switch(cmd){
          case "settingsData": return reply({locale:lang,motion:"none"});
          case "setupHandoff": return reply({present:true,importFrom:"chrome",transferExtension:true,extensionDir:folder});
          case "importScan": {
            const count=calls.filter(c=>c.cmd===cmd).length;
            if(count===2)return fail(inactive);
            if(count===3)return fail(blocked);
            return reply(count===1?scan:{...scan,cookieNotice:notice+"!"});
          }
          case "importRun": return reply({completed:true,ok:false,partial:true,bookmarks:1,
            errors:["unknown_or_stale_profile","unsupported_selection","empty_selection_scan_first",
                    "source_read_failed","html_bookmarks_skipped:3","bookmarks_file_too_large",
                    "too_many_bookmarks","html_bookmarks_skipped:3x","constructor",blocked]
              .map(code=>({type:"bookmarks",code}))});
          case "downloadsList": return reply(downloads);
          case "downloadShowInFolder": return fail(calls.filter(c=>c.cmd===cmd).length===1?missing:missing+": "+folder);
          case "downloadControl": return fail(finished);
          default: return reply({});
        }
      };
    },{lang,notice,inactive,missing,finished,folder,blocked});
    const p=await ctx.newPage();
    p.setDefaultTimeout(4000);
    p.on("pageerror",e=>errors.push(e.message));
    await p.goto("https://ui.test/"+name+".html");
    await run(p,lang==="ru-RU");
    assert.deepEqual(errors,[]);
    console.log("PASS",name,lang,run.name);
    passed++;
  }catch(e){
    failures.push([name,lang,run.name,e.message,errors]);
    console.log("FAIL",name,lang,run.name,e.message,errors);
  }finally{await ctx.close()}
}

async function firstRun(p,ru){
  const note=p.locator(".import-setup-note");
  const text=await note.textContent();
  assert.ok(text.includes(folder));
  assert.ok(text.includes(ru?"Расширение переноса":"Transfer extension"));
  const banner=await p.locator("#importNotice").textContent();
  if(ru)assert.equal(banner,notice);
  else assert.match(banner,/^The counts/);
  assert.ok(banner.includes("App-Bound v20"));
  const label=p.locator(".import-count.has-issue");
  assert.equal(await label.getAttribute("title"),ru?"Некорректное количество записей в базе.":"The database returned an invalid record count.");
  assert.equal(await p.locator(".import-profile").isChecked(),true);
  assert.equal(await p.locator(".import-profile-head strong").textContent(),"Chrome · Образец");
  assert.equal(await p.locator(".import-card footer").getAttribute("title"),folder);
  assert.deepEqual(await p.evaluate(()=>calls.map(c=>c.cmd).filter(c=>/^import|^setupHandoff/.test(c))),
                   ["setupHandoff","importScan","setupHandoffDone"]);
}

async function scanErrors(p,ru){
  const refresh=p.locator("#importRefresh"),box=p.locator("#importBrowsers");
  await refresh.click();
  assert.equal(await box.textContent(),ru?inactive:"Switch to the Import tab to continue.");
  await refresh.click();
  assert.equal(await box.textContent(),blocked);
  await refresh.click();
  assert.equal(await p.locator("#importNotice").textContent(),notice+"!");
  assert.equal(await box.locator("b").count(),0);
}

async function result(p,ru){
  await p.locator("[data-import-type]:checked:not([data-import-type=bookmarks])").evaluateAll(
    fields=>fields.forEach(f=>f.checked=false));
  await p.locator("#importStart").click();
  const report=p.locator("#importResult");
  const text=await report.textContent();
  assert.deepEqual(await p.evaluate(()=>calls.filter(c=>c.cmd==="importRun")),
                   [{cmd:"importRun",profiles:["sample"],types:["bookmarks"]}]);
  assert.doesNotMatch(text,/unknown_or_stale_profile|unsupported_selection|empty_selection_scan_first|source_read_failed|bookmarks_file_too_large|too_many_bookmarks/);
  assert.ok(text.includes(ru?"Пропущено HTML-закладок: 3.":"HTML bookmarks skipped: 3."));
  for(const original of ["html_bookmarks_skipped:3x","constructor",blocked])assert.ok(text.includes(original));
  assert.equal(await report.locator("b").count(),0);
  assert.equal(await p.locator("#importStart").isDisabled(),false);
}

async function actions(p,ru){
  const row=p.locator('[data-download-id="1"]');
  const folderButton=row.locator(".actions button").nth(1);
  const pause=p.locator('[data-download-id="2"] .actions button').first();
  const toast=p.locator("#uiToast");
  await folderButton.click({force:true});
  assert.equal(await toast.textContent(),ru?missing:"File not found on disk.");
  await pause.click({force:true});
  assert.equal(await toast.textContent(),ru?finished:"The download has already finished or this action is unavailable.");
  await folderButton.click({force:true});
  assert.equal(await toast.textContent(),missing+": "+folder);
  assert.equal(await row.locator(".name").textContent(),missing);
  assert.equal(await row.locator(".name").getAttribute("title"),folder);
  assert.deepEqual(await p.evaluate(()=>calls.filter(c=>["downloadControl","downloadShowInFolder"].includes(c.cmd))),[
    {cmd:"downloadShowInFolder",id:1},{cmd:"downloadControl",id:2,action:"pause"},{cmd:"downloadShowInFolder",id:1}]);
}

try{
  for(const lang of ["en-US","ru-RU"]){
    for(const run of [firstRun,scanErrors,result])await check("import",lang,run);
    for(const page of ["downloads","downloads-popup"])await check(page,lang,actions);
  }
}finally{await browser.close()}
console.log(passed+" passed, "+failures.length+" failed");
if(failures.length)process.exitCode=1;
