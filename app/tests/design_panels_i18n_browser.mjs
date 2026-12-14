// Isolated UI only. Synthetic names, settings and method counts. No live endpoints.
import assert from "node:assert/strict";
import path from "node:path";
import {fileURLToPath} from "node:url";
import {chromium} from "playwright";

const ui = path.resolve(process.argv[2] || fileURLToPath(new URL("../ui", import.meta.url)));
const browser = await chromium.launch({headless: true});
let failures = 0;
try {
  for (const lang of ["en-US", "ru-RU"]) {
    const en = lang === "en-US";
    const context = await browser.newContext({serviceWorkers:"block"});
    await context.route("**/*", route => {
      const url = new URL(route.request().url());
      const name = url.pathname.slice(1);
      if (url.origin !== "https://ui.invalid" || !/^[\w.-]+\.(?:html|js|css)$/.test(name))
        return route.abort();
      return route.fulfill({path:path.join(ui,name)});
    });
    await context.addInitScript(locale => {
      window.__ROOTED_LOCALE__ = locale;
      window.__ROOTED_PREVIEW_RPC__ = ({cmd}) => {
        if (cmd === "modulesList") return {hostRunning:true,logTail:"Работает",modules:[{
          name:"Пользовательское имя", id:"local.demo", status:"enabled", enabled:true,
          valid:true, compatible:true, badge:"Графит", manifest:{description:"Сервер выключен", settings:[
            {key:"theme", label:"Моя подпись", type:"text", default:"Мой текст"}]}
        }]};
        if (cmd === "automationCatalog") return {methods:[],events:[]};
        return {};
      };
    },lang);
    for (const section of ["design","modules","automation","settings"]) {
      const page = await context.newPage();
      const errors = [];
      page.on("pageerror", e=>errors.push(e.message));
      page.setDefaultTimeout(5000);
      try {
        await page.goto("https://ui.invalid/"+section+".html");
        const one = s => page.locator(s).first();
        const text = s => one(s).textContent();
        assert.equal(await page.evaluate(()=>RootedI18n.locale),lang);
        if (section === "design") {
          const token = 'label[for="token-bg"]';
          const label = await text(token);
          await one('.design-navigation [data-category="background"]').click();
          const background = await one("#errorDesignCard").isVisible();
          await one('.design-navigation [data-category="layout"]').click();
          const layout = await one("#metrics").isVisible();
          console.log(lang,{label,background,layout});
          assert.equal(label,en?"Main background":"Главный фон");
          assert.ok(background && layout);
          await one('.design-navigation [data-category="advanced"]').click();
          assert.equal(await one("#elementCount").evaluate(el=>!el.closest(".design-grid > section").hidden),true);
          assert.equal(await text(".preset:nth-child(2) strong"),en?"Graphite":"Графит");
          await page.evaluate(()=>{
            document.getElementById("metaName").value="Мой графит";
            RootedI18n.setLocale(RootedI18n.locale==="en-US"?"ru-RU":"en-US");
          });
          assert.equal(await text(token),en?"Главный фон":"Main background");
          assert.equal(await one("#metaName").inputValue(),"Мой графит");
        } else if (section === "modules") {
          assert.equal(await text(".module-title h3"),"Пользовательское имя");
          assert.equal(await text(".module-description"),"Сервер выключен");
          assert.equal(await text(".module-meta .p6-chip"),(en?"Badge: ":"Значок: ")+"Графит");
          assert.equal(await text("#moduleLog"),"Работает");
          assert.equal(await text(".module-state"),en?"Running":"Работает");
          assert.equal(await one(".module-switch").getAttribute("aria-label"),
            (en?"Disable ":"Выключить ")+"Пользовательское имя");
          await page.evaluate(()=>RootedI18n.setLocale(RootedI18n.locale==="en-US"?"ru-RU":"en-US"));
          assert.equal(await text(".module-state"),en?"Работает":"Running");
          assert.equal(await text(".module-description"),"Сервер выключен");
          assert.equal(await text("#moduleLog"),"Работает");
        } else if (section === "automation") {
          assert.equal(await text("#automationState"),en?"Server off":"Сервер выключен");
          assert.equal(await text("#catalogCount"),en?"0 methods · 0 events":"0 методов · 0 событий");
          await page.evaluate(()=>{
            document.getElementById("automationPort").value = "2048";
            RootedI18n.setLocale(RootedI18n.locale==="en-US"?"ru-RU":"en-US");
          });
          assert.equal(await text("#automationState"),en?"Сервер выключен":"Server off");
          assert.equal(await one("#automationPort").inputValue(),"2048");
        } else {
          assert.equal(await text(".settings-module-head strong"),"Пользовательское имя");
          assert.equal(await text(".settings-module-head small"),"local.demo · "+(en?"enabled":"включён"));
          await page.evaluate(()=>{
            document.querySelector(".settings-module-controls input").value="Графит";
            RootedI18n.setLocale(RootedI18n.locale==="en-US"?"ru-RU":"en-US");
          });
          assert.equal(await text(".settings-module-head small"),"local.demo · "+(en?"включён":"enabled"));
          assert.equal(await one(".settings-module-controls input").inputValue(),"Графит");
        }
        assert.deepEqual(errors,[]);
        console.log("PASS",lang,section);
      } catch (e) {
        failures++;
        console.error("FAIL",lang,section,e.message,errors);
      }
      await page.close();
    }
    await context.close();
  }
} finally { await browser.close(); }
if (failures) process.exitCode = 1;
