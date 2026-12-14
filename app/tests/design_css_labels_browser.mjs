// Generated resources only. Exercise CSS labels against the real editor under
// the same synthetic settings bridge as the design panel tests.
import assert from "node:assert/strict";
import path from "node:path";
import {fileURLToPath} from "node:url";
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||"playwright");
const ui=process.env.ROOTED_TEST_UI||fileURLToPath(new URL("../ui",import.meta.url));
const browser=await chromium.launch({headless:true,args:["--no-sandbox"]});
const failures=[];

async function check(width,locale){
  const ctx=await browser.newContext({viewport:{width,height:900},serviceWorkers:"block"});
  const errors=[];
  try{
    await ctx.route("**/*",route=>{
      const url=new URL(route.request().url());
      const name=url.pathname.slice(1);
      if(url.origin!=="https://ui.invalid"||!/^[\w.-]+\.(?:html|js|css)$/.test(name))
        return route.abort();
      return route.fulfill({path:path.join(ui,name)});
    });
    await ctx.addInitScript(lang=>{
      window.__ROOTED_LOCALE__=lang;
      window.__ROOTED_PREVIEW_RPC__=()=>({});
    },locale);
    const p=await ctx.newPage();
    p.on("pageerror",e=>errors.push(e.message));
    p.setDefaultTimeout(5000);
    await p.goto("https://ui.invalid/design.html");
    await p.locator('.design-navigation [data-category="background"]').click();
    const name="Тест · Demo";
    // Real field's change handler marks the draft. Read it and both locale
    // transitions in a single task, before the editor's save debounce.
    const states=await p.evaluate(({name,locale})=>{
      const get=s=>document.querySelector(s);
      const title=get("#designName"),field=get("#metaName");
      const bg=get("#backgroundPreview"),surface=get("#surfaceBackgroundPreview");
      const version=get(".brand-version");
      const content=(el,pseudo)=>getComputedStyle(el,pseudo).content;
      const size=el=>[el.offsetWidth,el.offsetHeight];
      const clean=content(title,"::after");
      field.value=name;
      field.dispatchEvent(new Event("change",{bubbles:true}));
      return [locale,locale==="en-US"?"ru-RU":"en-US",locale].map(lang=>{
        RootedI18n.setLocale(lang);
        return {
          lang:document.documentElement.lang,clean,
          prefix:content(version,"::before"),version:version.textContent,title:version.title,
          name:title.textContent,dirty:content(title,"::after"),field:field.value,
          background:content(bg,"::before"),detail:content(bg,"::after"),attribute:bg.dataset.previewLabel,
          caption:content(surface,"::after"),scope:surface.dataset.previewLabel,
          layout:[size(title),size(bg),size(surface),size(version.closest(".brand"))],
          wide:version.getClientRects().length>0,
          clipped:[title,bg,surface,version].some(el=>el.scrollWidth>el.clientWidth+1)
        };
      });
    },{name,locale});
    console.log(width,locale,JSON.stringify(states.slice(0,2)));
    assert.deepEqual(states.map(s=>s.lang),[locale,locale==="en-US"?"ru-RU":"en-US",locale]);
    for(const s of states){
      const ru=s.lang==="ru-RU";
      assert.equal(s.wide,width>=1000);
      assert.equal(s.prefix,JSON.stringify(ru?"Версия ":"Version "));
      assert.equal(s.title,ru?"Версия ROOTED":"ROOTED version");
      assert.match(s.version,/^\d+(\.\d+)+$/);
      assert.equal(s.clean,"none");
      assert.equal(s.dirty,JSON.stringify(ru?" • не сохранено":" • unsaved"));
      assert.equal(s.name,name);
      assert.equal(s.field,name);
      assert.equal(s.background,JSON.stringify(ru?"Общий фон / выбранная область":"Shared background / selected area"));
      assert.equal(s.detail,JSON.stringify(s.attribute));
      assert.equal(s.caption,JSON.stringify(s.scope));
      assert.ok(s.layout.slice(0,3).every(([w,h])=>w>0&&h>0));
      assert.equal(s.clipped,false);
    }
    assert.deepEqual(states[0],states[2]);
    // The translated controls in the next grid column use a different
    // width; the heading height and preview/brand dimensions must not move.
    assert.equal(states[0].layout[0][1],states[1].layout[0][1]);
    assert.deepEqual(states[0].layout.slice(1),states[1].layout.slice(1));
    assert.deepEqual(errors,[]);
    console.log("PASS",width,locale);
  }catch(error){
    failures.push([width,locale]);
    console.log("FAIL",width,locale,error.message,errors);
  }finally{await ctx.close()}
}
try{
  for(const width of [1440,960])
    for(const locale of ["en-US","ru-RU"])await check(width,locale);
}finally{await browser.close()}
assert.deepEqual(failures,[]);
