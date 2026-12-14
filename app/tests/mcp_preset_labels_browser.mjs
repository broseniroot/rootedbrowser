// Public picker only: inert labels, no configured servers or real endpoints.
import assert from "node:assert/strict";
import path from "node:path";
import {fileURLToPath} from "node:url";
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||"playwright");
const ui=process.env.ROOTED_TEST_UI||fileURLToPath(new URL("../ui",import.meta.url));
const presets=[
  {"id":"github","name":"GitHub","description":"Официальный удалённый GitHub MCP: репозитории, issues, PR, коммиты, файлы, ревью, Actions."},
  {"id":"gmail","name":"Gmail","description":"Почта Gmail через IMAP/SMTP: поиск, чтение, отправка, ответы, пересылка, черновики, вложения, папки и метки."},
  {"id":"mailru","name":"Mail.ru","description":"Почта Mail.ru через IMAP/SMTP: поиск, чтение, отправка, ответы, пересылка, черновики, вложения, папки."},
  {"id":"telegram","name":"Telegram","description":"Ваш аккаунт Telegram (MTProto, не бот): чаты, поиск, медиа, отправка файлов, реакции, ответы, пересылка, папки, топики, истории."},
  {"id":"discord","name":"Discord","description":"Discord через вашего бота: серверы, каналы, сообщения, вложения, упоминания, реакции, треды, роли."},
  {"id":"steam","name":"Steam","description":"Steam: локальный клиент (игры, запуск/установка/закрытие игры, загрузки, место), Web API (профиль, библиотека, друзья, достижения, обмены) и действия аккаунта через вход в браузере ROOTED (комментарии, профиль, приватность, инвентарь, маркет, трейды, друзья, желаемое)."},
  {"id":"zcode","name":"ZCode","description":"Задачи для агента ZCode (GLM): написать модуль, код, исправление — и получить результат и изменённые файлы."}
];
const english={
  "github": "Repositories, issues, pull requests and Actions.",
  "gmail": "Search and send email. Manage drafts and labels.",
  "mailru": "Search and send email. Manage drafts and folders.",
  "telegram": "Chats, files and reactions via your Telegram account.",
  "discord": "Channels, messages and roles via your Discord bot.",
  "steam": "Manage games, downloads, trades and the Market.",
  "zcode": "Ask the ZCode agent to write or fix code."
};
const all=[...presets,
  {id:"github",name:"Название <b>тест</b>",description:presets[0].description+"!"},
  {id:"custom",name:"GitHub",description:presets[0].description},
  {id:"gmail",name:"Моя почта",description:presets[0].description},
  {id:"other",name:"Другое",description:"<b>Моё описание</b>"},
  {...presets[0],name:"Мой GitHub"},
  {id:"constructor",name:"Example"}
];
const browser=await chromium.launch({headless:true,args:["--no-sandbox"]});
let failed=0;
try {
  for(const [initial,width] of [["en-US",1280],["ru-RU",1440],["en-US",960]]){
    const ctx=await browser.newContext({serviceWorkers:"block",viewport:{width,height:900}});
    const errors=[];
    try{
      await ctx.route("**/*",route=>{
        const url=new URL(route.request().url()), name=url.pathname.slice(1);
        if(url.origin!=="https://ui.invalid"||!(/^[\w.-]+\.(?:html|js|css)$/.test(name)))return route.abort();
        return route.fulfill({path:path.join(ui,name)});
      });
      await ctx.addInitScript(({initial,presets})=>{
        window.__ROOTED_LOCALE__=initial;
        window.requests=[];
        window.__ROOTED_PREVIEW_RPC__=({cmd})=>{
          if(cmd.startsWith("mcp"))window.requests.push(cmd);
          if(cmd==="mcpList")return {presets,servers:[]};
          if(cmd==="settingsData")return {locale:initial,motion:"none"};
          return {};
        };
      },{initial,presets:all});
      const p=await ctx.newPage();
      p.setDefaultTimeout(5000);
      p.on("pageerror",e=>errors.push(e.message));
      await p.goto("https://ui.invalid/settings.html#s-mcp");
      const cards=p.locator("#mcpPresets .mcp-preset");
      await cards.first().waitFor({state:"visible"});
      const steam=cards.nth(presets.findIndex(p=>p.id==="steam"));
      await steam.focus();
      for(const locale of [initial,initial==="ru-RU"?"en-US":"ru-RU",initial]){
        await p.evaluate(lang=>RootedI18n.setLocale(lang),locale);
        const rows=await cards.evaluateAll(buttons=>buttons.map(b=>{
          const small=b.querySelector("small");
          return {name:b.querySelector("strong").textContent,description:small.textContent,title:b.getAttribute("title"),
            oversize:b.scrollWidth>b.clientWidth+1,extraLines:small.scrollHeight>small.clientHeight+1};
        }));
        const expected=all.map(p=>locale==="en-US"&&presets.some(ref=>ref.id===p.id&&ref.description===p.description)
          ?english[p.id]:p.description||"");
        const mismatch=rows.flatMap((r,i)=>r.description===expected[i]?[]:[all[i].id]);
        console.log(width,initial,"→",locale,"count",rows.length,"mismatches",mismatch,
          "clamped",rows.slice(0,presets.length).flatMap((r,i)=>r.extraLines?[all[i].id]:[]));
        assert.deepEqual(rows.map(r=>r.name),all.map(p=>p.name));
        assert.deepEqual(mismatch,[]);
        assert.deepEqual(rows.map(r=>r.title),expected.map((desc,i)=>i<presets.length?desc:null));
        assert.ok(await steam.evaluate(b=>b===document.activeElement));
        assert.ok(!rows.some(r=>r.oversize));
        assert.equal(await cards.locator("b").count(),0);
        for(const [i,preset] of presets.entries()) {
          const name=preset.name+" "+expected[i];
          assert.equal(await cards.nth(i).and(p.getByRole("button",{name,exact:true})).count(),1);
        }
        assert.deepEqual(await p.evaluate(()=>requests),["mcpList"]);
      }
      assert.deepEqual(errors,[]);
      console.log("PASS",width,initial);
    }catch(e){
      console.log("FAIL",initial,e.message,errors);
      failed++;
    }finally{await ctx.close()}
  }
}finally{await browser.close()}
assert.equal(failed,0);
