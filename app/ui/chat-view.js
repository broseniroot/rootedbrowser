/* Persistent DOM, safe rich text and a display buffer independent of provider transport. */
(function (root) {
  "use strict";
  // Only controls created here are bound. Neither the text nor attributes
  // of a provider reply are ever interpreted as translation instructions.
  const messageFallback = {
    copy: "Копировать",
    copyReply: "Копировать ответ",
    copied: "Скопировано",
    failed: "Не удалось",
    manual: "Выделите код вручную",
    csv: "Скачать CSV",
    save: "Сохранить",
    saved: "Сохранено",
    saving: "Скачиваю…",
    notSaved: "Не сохранено",
    expired: "Медиа больше 2 МБ не хранится в истории.",
    image: "Изображение",
    attached: "Прикреплённое изображение",
    screenshot: "Результат: снимок страницы",
    video: "Видео",
    audio: "Аудио",
    openTab: "Открыть во вкладке",
    zoom: "Открыть в полном размере",
    showFile: "Показать в папке",
    sources: "Источники",
    suggestions: "Подсказки следующего вопроса",
    showTranscript: "Показать текст",
    hideTranscript: "Скрыть текст",
    play: "Слушать голосовое",
    pause: "Пауза",
    user: "Вы",
    thinking: "Thinking",
    thought: "Thinking · завершено",
    waitingModel: "Ожидаю ответ модели…",
    paused: "Задача приостановлена",
  };
  const messageText = key => root.RootedI18n?.t("ai.message." + key) ?? messageFallback[key];
  const labels = new WeakMap();
  function bindLabel(node, key, attribute = "") {
    let slots = labels.get(node);
    if (!slots) {
      slots = Object.create(null);
      labels.set(node, slots);
      node.dataset.aiLabel = "";
    }
    if (slots[attribute] === key) return;
    slots[attribute] = key;
    writeLabel(node, key, attribute);
  }
  function writeLabel(node, key, attribute) {
    if (attribute) node.setAttribute(attribute, messageText(key));
    else node.textContent = messageText(key);
  }
  // Card bindings are created only by this renderer. Locales change the
  // presentation, not task records, quoted tool events, or provider data.
  const act = (key, fallback, params) => root.RootedI18n?.t("ai.activity." + key, params) ?? fallback;
  const cardLabels = new WeakMap();
  function bindCard(node, paint) {
    if (!cardLabels.has(node)) node.dataset.aiLabel = "";
    cardLabels.set(node, paint);
    paint(node);
  }
  function cardLabel(node, key, fallback) {
    bindCard(node, el => { el.textContent = act(key, fallback); });
  }
// Tool group titles: browser actions vs MCP services vs background tasks.
const MCP_TITLES = { telegram: "Telegram", gmail: "Gmail", mailru: "Mail.ru", discord: "Discord", steam: "Steam", github: "GitHub", zcode: "Z Code" };
function toolKind(name) {
  const n = String(name || "");
  if (n.startsWith("mcp_")) return "mcp:" + (n.slice(4).split("_")[0] || "");
  if (n === "mcpServers" || n === "mcpSetup") return "mcp:";
  if (n.startsWith("bgTask")) return "bg";
  if (n.startsWith("file") || n === "archive") return "files";
  return "browser";
}
function toolKindTitle(kind) {
  if (kind === "bg") return act("bg","Фоновые задачи");
  if (kind === "files") return act("files","Файлы");
  if (kind?.startsWith("mcp:")) { const id = kind.slice(4); return id ? (MCP_TITLES[id] || id.replace(/^custom-.*/, act("mcp","MCP-сервер"))) + " · MCP" : "MCP"; }
  return act("browser","Действия в браузере");
}
  const md = markdownit({
    html: true,
    linkify: true,
    breaks: true,
    typographer: false,
  });
  const allowed = new Set(
    "P BR STRONG B EM I U S DEL CODE PRE BLOCKQUOTE UL OL LI H1 H2 H3 H4 H5 H6 TABLE THEAD TBODY TR TH TD HR A DETAILS SUMMARY".split(
      " ",
    ),
  );
  const discard = new Set(
    "SCRIPT STYLE IFRAME OBJECT EMBED SVG MATH FORM INPUT BUTTON TEXTAREA SELECT LINK META BASE".split(
      " ",
    ),
  );
  const safeURL = (v) => {
    try {
      const u = new URL(v);
      return ["https:", "http:", "mailto:"].includes(u.protocol)
        ? u.href
        : null;
    } catch {
      return null;
    }
  };
  // ---- F2 (8.9.9.9): media in chat -------------------------------------
  const MEDIA_DATA_RE = /^data:(image\/(?:png|jpeg|gif|webp|avif|bmp)|video\/[a-z0-9.+-]+|audio\/[a-z0-9.+-]+);base64,[A-Za-z0-9+/=]+$/i;
  function mediaURL(v) {
    const value = String(v || "").trim();
    if (value.startsWith("data:")) return MEDIA_DATA_RE.test(value) && value.length <= 22400000 ? value : null;
    try { const u = new URL(value); return u.protocol === "https:" && !u.username && !u.password ? u.href : null; } catch { return null; }
  }
  function mediaKindOf(src) {
    const data = /^data:([a-z]+)\/([a-z0-9.+-]+)/i.exec(src);
    if (data) return data[1].toLowerCase() === "image" ? (data[2].toLowerCase() === "gif" ? "gif" : "image") : data[1].toLowerCase();
    let path = "";
    try { path = new URL(src).pathname.toLowerCase(); } catch {}
    if (/\.(mp4|webm|mov|m4v|ogv)$/.test(path)) return "video";
    if (/\.(mp3|m4a|aac|wav|flac|oga|ogg|opus)$/.test(path)) return "audio";
    if (/\.gif$/.test(path)) return "gif";
    return "image";
  }
  const MEDIA_EXT = { image: "png", gif: "gif", video: "mp4", audio: "mp3" };
  function mediaFileName(item, src) {
    const mime = /^data:[a-z]+\/([a-z0-9.+-]+)/i.exec(src || "");
    let ext = mime ? mime[1].toLowerCase().replace("jpeg", "jpg").replace("quicktime", "mov").replace("mpeg", "mp3").replace(/^x-/, "") : "";
    let base = "";
    try { const u = new URL(item.source || src); base = decodeURIComponent(u.pathname.split("/").pop() || ""); } catch {}
    base = base.replace(/[\\/:*?"<>|]+/g, "_").slice(0, 80);
    if (!ext) ext = (/\.([a-z0-9]{2,5})$/i.exec(base) || [])[1] || MEDIA_EXT[item.kind] || "bin";
    if (!base || !base.toLowerCase().endsWith("." + ext)) base = (base.replace(/\.[a-z0-9]{2,5}$/i, "") || "rooted-media") + "." + ext;
    return base;
  }
  async function downloadMedia(item, src, button) {
    let href = src;
    try {
      if (!href.startsWith("data:")) {
        const R = root.RootedUI;
        if (!R?.query) throw Error("Сохранение доступно в браузере ROOTED");
        button.disabled = true; bindLabel(button,"saving");
        let target = href;
        for (let hop = 0; hop < 4; hop++) {
          const r = JSON.parse(await R.query({ cmd: "aiMediaFetch", url: target }, 30000) || "{}");
          if (r.redirect) { target = new URL(r.redirect, target).href; if (!target.startsWith("https:")) throw Error("Перенаправление не на https"); continue; }
          href = r.dataUrl || ""; break;
        }
        if (!href.startsWith("data:")) throw Error("Не удалось скачать медиа");
      }
      const a = document.createElement("a");
      a.href = href; a.download = mediaFileName(item, href); a.rel = "noopener";
      document.body.append(a); a.click(); a.remove();
      bindLabel(button,"saved");
    } catch (e) {
      bindLabel(button,"notSaved");
      button.title = e?.message || String(e);
    } finally {
      button.disabled = false;
      setTimeout(() => { bindLabel(button,"save"); }, 2400);
    }
  }
  function mediaFigure(item, inline) {
    const fig = document.createElement("figure");
    const kind = ["image", "gif", "video", "audio"].includes(item.kind) ? item.kind : "image";
    fig.className = "chat-media chat-media-" + kind + (inline ? " chat-media-inline" : "");
    const src = item.dataUrl || item.src || "";
    const caption = String(item.caption || "").slice(0, 300);
    if (!src) {
      const p = document.createElement("p");
      p.className = "chat-media-expired";
      bindLabel(p,"expired");
      fig.append(p);
    } else if (kind === "video" || kind === "audio") {
      const player = document.createElement(kind);
      player.controls = true; player.preload = "metadata"; player.autoplay = false;
      if (kind === "video") player.playsInline = true;
      player.setAttribute("controlsList", "nodownload");
      player.src = src;
      if (caption) player.setAttribute("aria-label", caption);
      fig.append(player);
    } else {
      const img = document.createElement("img");
      img.referrerPolicy = "no-referrer"; img.loading = "lazy"; img.decoding = "async";
      if (caption || kind === "gif") img.alt = caption || "GIF"; else bindLabel(img,"image","alt");
      img.dataset.zoomable = "1"; img.tabIndex = 0; bindLabel(img,"zoom","title");
      img.src = src;
      img.addEventListener("error", () => { fig.classList.add("is-broken"); }, { once: true });
      fig.append(img);
    }
    const bar = document.createElement("figcaption");
    bar.className = "chat-media-bar";
    const text = document.createElement("span");
    text.className = "chat-media-caption";
    if (caption || kind === "gif") text.textContent = caption || "GIF"; else bindLabel(text,kind);
    bar.append(text);
    const source = mediaURL(item.source || "");
    if (source && source.startsWith("https:")) {
      const open = document.createElement("a");
      open.className = "chat-media-action"; open.href = source; open.target = "_blank"; open.rel = "noopener noreferrer";
      bindLabel(open,"openTab");
      bar.append(open);
    }
    if (src) {
      const save = document.createElement("button");
      save.type = "button"; save.className = "chat-media-action"; bindLabel(save,"save");
      save.addEventListener("click", (e) => { e.preventDefault(); downloadMedia(item, src, save); });
      bar.append(save);
    }
    fig.append(bar);
    return fig;
  }
  // Never insert provider-generated HTML into the live document directly.
  function clean(node) {
    const f = document.createDocumentFragment();
    for (const n of node.childNodes) {
      if (n.nodeType === 3) {
        f.append(document.createTextNode(n.data));
        continue;
      }
      if (n.nodeType !== 1 || discard.has(n.tagName)) continue;
      // F2 (8.9.9.9): images and players instead of «Изображение» links.
      // https:/data: only, no referrer, lazy; video/audio never autoplay.
      if (n.tagName === "IMG" || n.tagName === "VIDEO" || n.tagName === "AUDIO") {
        const raw = n.getAttribute("src") || n.querySelector?.("source[src]")?.getAttribute("src") || "";
        const src = mediaURL(raw);
        const label = n.getAttribute("alt") || n.getAttribute("title") || "";
        if (src) {
          const kind = n.tagName === "VIDEO" ? "video" : n.tagName === "AUDIO" ? "audio" : mediaKindOf(src);
          f.append(mediaFigure({ kind, src, caption: label, source: src.startsWith("https:") ? src : "" }, true));
        } else {
          const url = safeURL(raw);
          if (url) {
            const a = document.createElement("a");
            a.href = url;
            a.textContent = label || (n.tagName === "IMG" ? "Изображение" : "Медиа");
            a.rel = "noopener noreferrer";
            a.target = "_blank";
            f.append(a);
          }
        }
        continue;
      }
      if (!allowed.has(n.tagName)) {
        f.append(clean(n));
        continue;
      }
      const el = document.createElement(n.tagName.toLowerCase());
      if (n.tagName === "A") {
        const href = safeURL(n.getAttribute("href"));
        if (href) {
          el.href = href;
          el.target = "_blank";
          el.rel = "noopener noreferrer";
        }
      }
      if (n.tagName === "OL" && /^\d+$/.test(n.getAttribute("start") || ""))
        el.start = Number(n.getAttribute("start"));
      // Fence language only (rooted-card, followups, code labels): one safe token.
      if (n.tagName === "CODE" && n.parentNode?.tagName === "PRE") {
        const lang = /(?:^|\s)language-([a-z0-9_+-]{1,32})(?:\s|$)/i.exec(n.getAttribute("class") || "");
        if (lang) el.className = "language-" + lang[1].toLowerCase();
      }
      el.append(clean(n));
      f.append(el);
    }
    return f;
  }
  // AI-CHAT-STYLES-PLAN §5.8: tables get «Копировать» and «CSV».
  function tableRows(table){return [...table.rows].map(r=>[...r.cells].map(c=>c.textContent.replace(/\s+/g," ").trim()));}
  function tableTools(table){
    const bar=document.createElement("div");bar.className="table-tools";
    const copy=document.createElement("button");copy.type="button";copy.className="table-tool";bindLabel(copy,"copy");
    copy.onclick=async()=>{try{await navigator.clipboard.writeText(tableRows(table).map(r=>r.join("\t")).join("\n"));bindLabel(copy,"copied");}catch{bindLabel(copy,"failed");}clearTimeout(copy._t);copy._t=setTimeout(()=>{bindLabel(copy,"copy");},1600);};
    const csv=document.createElement("button");csv.type="button";csv.className="table-tool";bindLabel(csv,"csv");
    csv.onclick=()=>{const q=v=>/[",;\n]/.test(v)?'"'+v.replace(/"/g,'""')+'"':v;const text="\ufeff"+tableRows(table).map(r=>r.map(q).join(";")).join("\r\n");
      const url=URL.createObjectURL(new Blob([text],{type:"text/csv;charset=utf-8"}));const a=document.createElement("a");a.href=url;a.download="rooted-table.csv";document.body.append(a);a.click();a.remove();setTimeout(()=>URL.revokeObjectURL(url),4000);};
    bar.append(copy,csv);return bar;
  }
  // §5.8 rich blocks: ```rooted-card {json}``` → a card built with textContent
  // only. The model never supplies HTML; unknown types fall back to the code.
  const CARD_STATES={done:"Готово",working:"Выполняется",error:"Ошибка",todo:"Ожидает",active:"Выполняется"};
  function cardText(v,max){return String(v==null?"":v).replace(/\s+/g," ").trim().slice(0,max||200);}
  function richCard(json){
    let v;try{v=JSON.parse(json);}catch{return null;}
    if(!v||typeof v!=="object"||Array.isArray(v))return null;
    const el=(tag,cls,text)=>{const n=document.createElement(tag);if(cls)n.className=cls;if(text!==undefined)n.textContent=text;return n;};
    const card=el("div","rich-card rich-card-"+(["metrics","file","progress","note"].includes(v.type)?v.type:"unknown"));
    if(v.title)card.append(el("div","rich-title",cardText(v.title,120)));
    if(v.type==="metrics"&&Array.isArray(v.items)){
      const grid=el("div","rich-metrics");
      for(const x of v.items.slice(0,8)){if(!x||typeof x!=="object")continue;const m=el("div","rich-metric");
        m.append(el("span","rich-metric-label",cardText(x.label,60)),el("strong","rich-metric-value",cardText(x.value,40)));
        if(x.delta!==undefined&&x.delta!==""){const t=["up","down","flat"].includes(x.trend)?x.trend:/^[-−–]/.test(String(x.delta))?"down":"up";const d=el("span","rich-metric-delta",(t==="up"?"↑ ":t==="down"?"↓ ":"")+cardText(x.delta,24));d.dataset.trend=t;m.append(d);}
        grid.append(m);}
      card.append(grid);return card;
    }
    if(v.type==="file"){
      const state=["done","working","error"].includes(v.status)?v.status:"working";card.dataset.state=state;
      const row=el("div","rich-file");row.append(el("span","rich-file-icon",(cardText(v.name,80).split(".").pop()||"файл").slice(0,4).toUpperCase()));
      const copy=el("div","rich-file-copy");copy.append(el("strong","",cardText(v.name||"Файл",120)),el("span","rich-file-state",(state==="working"?"Создаю файл…":CARD_STATES[state])+(v.note?" · "+cardText(v.note,140):"")));row.append(copy);
      if(state==="done"){const open=el("button","rich-action");bindLabel(open,"showFile");open.type="button";open.onclick=()=>open.dispatchEvent(new CustomEvent("rooted-card-action",{bubbles:true,detail:{action:"openChatFolder",name:cardText(v.name,200)}}));row.append(open);}
      card.append(row);return card;
    }
    if(v.type==="progress"&&Array.isArray(v.steps)){
      const steps=v.steps.slice(0,20).filter(x=>x&&typeof x==="object");const done=steps.filter(x=>x.state==="done").length;
      const bar=el("div","rich-progress");const fill=el("span");fill.style.width=(steps.length?Math.round(done*100/steps.length):0)+"%";bar.append(fill);
      const list=el("ol","rich-steps");for(const x of steps){const li=el("li","",cardText(x.title,140));li.dataset.state=["done","active","error"].includes(x.state)?x.state:"todo";list.append(li);}
      card.append(el("span","rich-progress-count",done+" из "+steps.length),bar,list);return card;
    }
    if(v.type==="note"){card.dataset.tone=["info","warn","success","error"].includes(v.tone)?v.tone:"info";card.append(el("p","rich-note",cardText(v.text,800)));return card;}
    return null;
  }
  function decorate(block) {
    for (const code of block.querySelectorAll("pre > code.language-rooted-card")) {
      const pre=code.parentNode,card=richCard(code.textContent);
      if(card)pre.replaceWith(card);
      else{const wait=document.createElement("div");wait.className="rich-card rich-pending";wait.textContent="Готовлю карточку…";pre.replaceWith(wait);}
    }
    for (const table of block.querySelectorAll("table")) {
      const wrap=document.createElement("div");wrap.className="table-scroll";
      const box=document.createElement("div");box.className="table-block";
      table.replaceWith(box);wrap.append(table);box.append(tableTools(table),wrap);
    }
    // §5.9: two or more images in one paragraph become a scrollable gallery.
    for (const p of block.querySelectorAll("p")) {
      const media=[...p.children].filter(n=>n.matches("figure.chat-media-image,figure.chat-media-gif"));
      if(media.length>=2&&[...p.childNodes].every(n=>n.nodeType===1?(media.includes(n)||n.tagName==="BR"):!n.textContent.trim()))p.classList.add("media-gallery");
    }
    for (const pre of block.querySelectorAll("pre")) {
      const wrap=document.createElement("div");wrap.className="code-block";pre.replaceWith(wrap);
      const bar=document.createElement("div");bar.className="code-bar";
      const name=document.createElement("span");name.textContent=(/^language-([a-z0-9_+-]+)$/.exec(pre.querySelector("code")?.className||"")||[])[1]||"Code";
      const copy=document.createElement("button");copy.type="button";bindLabel(copy,"copy");
      copy.onclick=async()=>{try{await navigator.clipboard.writeText(pre.textContent);bindLabel(copy,"copied");}catch{bindLabel(copy,"manual");}};
      bar.append(name,copy);wrap.append(bar,pre);
    }
  }
  // r8955: blocks appended while a reply streams fade in once. A block that
  // is re-rendered with more text inherits its birth time, so the animation
  // continues instead of restarting (that restart was the old flicker).
  const BLOCK_IN_MS=260;
  function motionOff(){return matchMedia("(prefers-reduced-motion: reduce)").matches||document.documentElement.dataset.motion==="none";}
  function blockIn(nodes,born){
    const age=performance.now()-born;if(age>=BLOCK_IN_MS)return;
    for(const n of nodes)if(n.nodeType===1){
      n.classList.add("md-in");n.style.animationDelay=(-Math.round(age))+"ms";
      // Drop the class afterwards: a later DOM move must not replay it.
      n.addEventListener("animationend",()=>{n.classList.remove("md-in");n.style.animationDelay="";},{once:true});
    }
  }
  // AI-CHAT-STYLES-PLAN §5.1: new words fade in one by one (CSS only). A word
  // keeps its birth time across re-renders, so the fade never restarts.
  const WORD_MS=180;
  function smoothWords(){try{return root.RootedUI?.getPreferences?.().aiSmoothText!==false;}catch{return true;}}
  function wrapWords(nodes,prevLen,prevWords,now){
    const words=new Map();let offset=0,fresh=0;
    const walk=(node)=>{
      if(node.nodeType===3){
        const text=node.data,start=offset;offset+=text.length;
        if(offset<=prevLen&&!prevWords?.size)return;
        const parts=text.split(/(\s+)/),out=[];let pos=start,changed=false;
        for(const part of parts){
          if(!part)continue;
          if(/^\s+$/.test(part)){out.push(part);pos+=part.length;continue;}
          const born=pos>=prevLen?now:prevWords?.get(pos);
          if(born!==undefined&&now-born<WORD_MS){words.set(pos,born);out.push({w:part,born});changed=true;if(pos>=prevLen)fresh++;}
          else out.push(part);
          pos+=part.length;
        }
        if(!changed)return;
        const f=document.createDocumentFragment();let buf="";
        for(const x of out){if(typeof x==="string"){buf+=x;continue;}if(buf){f.append(buf);buf="";}
          const w=document.createElement("span");w.className="w-in";w.textContent=x.w;w.style.animationDelay=(-Math.round(now-x.born))+"ms";f.append(w);}
        if(buf)f.append(buf);
        node.replaceWith(f);return;
      }
      if(node.nodeType!==1)return;
      // Code, copy bars and cards are counted but not split into words.
      if(node.tagName==="PRE"||node.matches?.(".code-bar,.table-tools,.rich-card")){offset+=node.textContent.length;return;}
      for(const c of [...node.childNodes])walk(c);
    };
    for(const n of nodes)walk(n);
    return {textLen:offset,words,fresh};
  }
  function applyHTML(el,html) {
    const template=document.createElement("template");template.innerHTML=html;
    const raw=[...template.content.childNodes];
    let cursor=el.firstChild;
    const signatures=[];
    const animate=!!el._animateBlocks&&!motionOff(),now=performance.now();
    for(let i=0;i<raw.length;i++){
      const n=raw[i],signature=n.nodeType===3?"text:"+n.data:n.outerHTML||"";
      // Sanitization is required only for changed blocks. Unchanged blocks
      // are already sanitized; never compare against provider HTML in live DOM.
      const old=el._blocks?.[i];
      if(old?.signature===signature&&old.nodes.every(x=>x.parentNode===el)){
        for(const child of old.nodes){if(child!==cursor)el.insertBefore(child,cursor);cursor=child.nextSibling;}
        signatures.push(old);continue;
      }
      // Keep raw nodes in the inert template. Moving an unsanitized IMG to
      // a normal DocumentFragment can start loads and fire its event handler.
      const safe=clean({childNodes:[n]});decorate(safe);
      const nodes=[...safe.childNodes];
      const born=old?old.born??0:(animate?now:0);
      let reveal=null;
      if(animate&&smoothWords()){
        const tmp=document.createDocumentFragment();tmp.append(...nodes);
        reveal=wrapWords([...tmp.childNodes],old?old.textLen||0:0,old?.words,now);
        nodes.length=0;nodes.push(...tmp.childNodes);
      }
      // Blocks without words (code, rules, cards) keep the one-time block fade.
      if(animate&&(!reveal||(!old&&!reveal.fresh)))blockIn(nodes,born);
      for(const child of nodes)el.insertBefore(child,cursor);
      // Remove the old block at this index, preserving later unchanged blocks.
      if(old)for(const child of old.nodes)if(child.parentNode===el){if(child===cursor)cursor=child.nextSibling;child.remove();}
      signatures.push({signature,nodes,born,textLen:reveal?reveal.textLen:undefined,words:reveal?.words});
    }
    while(cursor){const next=cursor.nextSibling;cursor.remove();cursor=next;}
    el._blocks=signatures;
  }
  // 8.9.10.1 (owner notes 8.9.9.9 §2): «Thinking» text reveals smoothly too.
  // Only the appended part is wrapped (word spans fade in, CSS .w-in); the
  // same setting and reduced motion apply. A finished block becomes plain text.
  function fillThinking(box,live){
    const body=box.lastChild,text=box._text||"";if(!box.open||!body)return;
    const had=body._thinkingText;
    if(had===text)return;
    if(!live||motionOff()||!smoothWords()||had===undefined||!text.startsWith(had)){body.textContent=text;body._thinkingText=text;return;}
    const parts=text.slice(had.length).split(/(\s+)/),f=document.createDocumentFragment();
    for(const part of parts){if(!part)continue;if(/^\s+$/.test(part)){f.append(part);continue;}
      const w=document.createElement("span");w.className="w-in";w.textContent=part;f.append(w);}
    body.append(f);body._thinkingText=text;
  }
  const jobs=new Map();let worker=null,workerFailed=false,serial=0;
  function fallback(el,text,done){
    const run=()=>{if(el._proseWanted!==text)return;applyHTML(el,md.render(text));done?.();};
    if(root.requestIdleCallback)requestIdleCallback(run,{timeout:120});else setTimeout(run,0);
  }
  function ensureWorker(){
    if(worker||workerFailed)return worker;
    try{
      worker=new Worker(new URL("markdown-worker.js",document.baseURI));
      worker.onmessage=({data})=>{
        const job=jobs.get(data.id);if(!job)return;jobs.delete(data.id);
        const {el,text,done}=job;el._proseBusy=false;
        if(data.error){fallback(el,el._proseWanted,el._proseDone);worker.onerror();return;}
        // Apply current work even when more text has arrived, then coalesce
        // the next parse. Skipping every stale result would starve long streams.
        if(el.isConnected&&(el._proseEpoch||0)===job.epoch){applyHTML(el,data.html);done?.();}
        if(el.isConnected&&el._proseWanted!==text)proseAsync(el,el._proseWanted,el._proseDone);
      };
      worker.onerror=()=>{
        worker?.terminate();worker=null;workerFailed=true;
        for(const {el} of jobs.values()){el._proseBusy=false;fallback(el,el._proseWanted,el._proseDone);}jobs.clear();
      };
    }catch{workerFailed=true;worker=null;}
    return worker;
  }
  function proseAsync(el,text,done){
    text=String(text||"");el._proseWanted=text;el._proseDone=done;
    if(el._proseBusy)return;
    const w=ensureWorker();if(!w){fallback(el,text,done);return;}
    el._proseBusy=true;const id=++serial;
    jobs.set(id,{el,text,done,epoch:el._proseEpoch||0});
    try{w.postMessage({id,text});}catch{worker.onerror();}
  }
  function prose(el,text){
    text=String(text||"");el._proseEpoch=(el._proseEpoch||0)+1;
    el._proseWanted=text;applyHTML(el,md.render(text));
  }
  function arrive(node){
    // One soft entrance per node. Completion is a CSS state change, never a
    // second entrance (tool rows used to blink when they finished).
    if(motionOff()||node._arrived)return;node._arrived=true;
    requestAnimationFrame(()=>{if(node.isConnected)node.animate([{opacity:0,transform:"translateY(6px)"},{opacity:1,transform:"none"}],{duration:240,easing:"cubic-bezier(.2,.8,.2,1)"});});
  }
  const names = {
    askUser:"Уточнение у пользователя",openTab:"Открываю вкладку",closeTab:"Закрываю вкладки",memoryList:"Файлы памяти",memoryRead:"Читаю память",memoryWrite:"Сохраняю память",
    browserHelp:"Справка ROOTED",selection:"Читаю выделение",
    snapshot: "Читаю страницу",
    source: "Читаю HTML",
    query: "Ищу элементы",
    inspect: "Читаю элемент",
    findText: "Ищу текст на странице",
    waitFor: "Ожидаю состояние страницы",
    extract: "Читаю текст",
    scroll: "Прокрутка",
    click: "Нажатие",
    fill: "Ввод текста",
    select: "Выбор значения",
    setHTML: "Изменение HTML",
    setStyles: "Изменение стилей",
    injectCSS: "Применение CSS",
    removeElement: "Удаление элемента",
    removeAds: "Удаление рекламы",
    evaluate: "JavaScript",
    cdp: "DevTools",
    networkStart: "Наблюдение за сетью",
    networkLog: "Сетевые запросы",
    responseBody: "Ответ сервера",
    cookies: "Cookies страницы",
    setCookie: "Изменение cookie",
    deleteCookie: "Удаление cookie",
    consoleLog: "Консоль",
    sourceResources: "Скрипты страницы",
    scriptSource: "Исходный код JS",
    screenshot: "Снимок страницы",
    plan: "План задачи",
    navigate: "Переход на страницу",
    back: "Назад",
    reload: "Перезагрузка",
    devtools: "Открытие DevTools",
  };
  // Present a bounded, plain-language view first. Raw JSON is opt-in diagnostics.
  const toolGlyphs={memory:'M4 4h16v16H4zM8 4v16M11 8h5M11 12h5',read:'M3 5h18v14H3zM7 9h10M7 13h6',act:'m9 3 9 10-5 1-2 5z',ask:'M5 4h14v12H9l-4 4zM9 8h6M9 12h3'};
  function glyph(name){const ns='http://www.w3.org/2000/svg',svg=document.createElementNS(ns,'svg'),p=document.createElementNS(ns,'path');svg.setAttribute('viewBox','0 0 24 24');svg.setAttribute('aria-hidden','true');p.setAttribute('d',toolGlyphs[name.startsWith('memory')?'memory':name==='askUser'?'ask':['click','fill','select','navigate','openTab','removeElement','setStyles'].includes(name)?'act':'read']);svg.append(p);return svg;}
  function toolHeading(row,name,records){
    const last=records.at(-1),pending=records.some(m=>m.pending),failed=records.some(m=>m.error||closeTabRefusedAll(m)),sum=row.querySelector('summary');
    row.classList.toggle('failed',failed);sum.replaceChildren();
    const icon=document.createElement('span'),title=document.createElement('span'),meta=document.createElement('span'),state=document.createElement('span');
    icon.className='tool-icon';icon.append(glyph(name));title.className='tool-title';
    const arg=argumentsLabel(name,last?.args),hasError=records.some(m=>m.error);
    meta.className='tool-meta';state.className='tool-state';
    const ask=document.createElement('button');ask.type='button';ask.className='tool-ask';
    bindCard(sum,()=>{
      const caption=Object.hasOwn(names,name) ? act("tool."+name,names[name]) : name;
      title.textContent=caption;
      sum.title=caption+(arg?' · '+arg:'');
      meta.textContent=pending ? act("busy","В работе") : failed
        ? (hasError ? act("error","Ошибка") : act("kept","Не закрыто")) : duration(last?.durationMs||0);
      state.setAttribute('aria-label',pending ? act("running","Выполняется")
        : failed ? act("error","Ошибка") : act("done","Завершено"));
      ask.textContent=act("ask","Спросить");
      ask.title=act("hint","Спросить про этот вызов");
      ask.setAttribute('aria-label',act("askLabel","Спросить про вызов: "+caption,{name:caption}));
    });
    // Keep the original quote title and raw records independent of display language.
    ask.onclick=e=>{e.preventDefault();e.stopPropagation();row.dispatchEvent(new CustomEvent('rooted-ask-tool',{bubbles:true,detail:{name,title:names[name]||name,records:row.records?.length?row.records:records}}));};
    sum.append(icon,title,meta,state,ask);
  }
  // 8.9.10.1 (owner notes 8.9.9.9 §4): closeTab refusals are shown as refusals
  // with the reason, never as «Результат получен».
  const CLOSE_REASONS=[[/^missing/,'вкладки уже нет'],[/^not opened by the agent/,'вкладку открыли вы, а не агент; закрыть можно по вашей прямой просьбе'],[/^opened by another chat/,'вкладку открыла задача другого чата; закрыть можно по вашей прямой просьбе'],[/^opened by another task/,'вкладка другой задачи (подагента)'],[/handoff/,'вкладка передана вам: агент её не закрывает'],[/marked keep/,'вкладка отмечена «оставить»'],[/modified locally/,'на странице есть ваши изменения'],[/agent acted/,'на вкладке заполненная форма, корзина или результат']];
  function closeReason(r){const t=String(r||'');for(const [re,ru] of CLOSE_REASONS)if(re.test(t))return ru;return t||'причина не указана';}
  function closeTabRefusedAll(m){const d=m&&m.name==='closeTab'&&!m.pending&&!m.error&&m.data;return !!d&&typeof d==='object'&&!(d.closed||[]).length&&((d.refused||[]).length+(d.kept||[]).length)>0;}
  function closeTabSummary(d){
    const out=[],closed=d.closed||[],refused=d.refused||[],kept=d.kept||[];
    if(closed.length)out.push((closed.length===1?'Закрыта вкладка ':'Закрыты вкладки ')+closed.join(', ')+'.');
    for(const x of refused)out.push('Вкладка '+x.tabId+' не закрыта: '+closeReason(x.reason)+'.');
    for(const x of kept)out.push('Вкладка '+x.tabId+' оставлена открытой: '+closeReason(x.reason)+'.');
    if(!out.length)out.push(d.note==='This task has no open agent tabs'?'У задачи нет открытых вкладок.':'Ни одна вкладка не закрыта.');
    return out;
  }
  function friendlyTool(m){
    const box=document.createElement('div');box.className='tool-friendly';const a=m.args||{},d=m.data||{};
    const cut=(v,n=700)=>String(v??'').slice(0,n)+(String(v??'').length>n?'…':'');
    const line=(text,cls)=>{const p=document.createElement('p');p.textContent=text;if(cls)p.className=cls;box.append(p);};
    const status=(key,fallback,cls)=>{
      const p=document.createElement('p');
      cardLabel(p,key,fallback);
      if(cls)p.className=cls;
      box.append(p);
    };
    if(m.pending){
      if(m.name==='askUser')status("pendingReply","Агент ждёт ваш ответ. Действия приостановлены.");
      else status("pending","Инструмент выполняется. Результат появится здесь.");
      return box;
    }
    if(m.error){
      const detail=d.error?.message||d.error||d.message;
      if(detail)line(cut(detail));else status("failed","Не удалось завершить действие.");
    }
    else {
      const confirmations={memoryWrite:'Заметка сохранена в памяти диалога.',memoryRead:'Получено содержимое заметки.',memoryList:'Доступные файлы памяти.',askUser:'Ответ получен. Задача может продолжаться.',click:'Инструмент нажатия завершён.',fill:'Инструмент ввода завершён.',navigate:'Переход запрошен.',openTab:'Новая вкладка открыта; загрузка может продолжаться.',screenshot:'Получен снимок страницы.',scroll:'Прокрутка выполнена.',plan:'План задачи обновлён.'};
      if(m.name==='closeTab'&&d&&typeof d==='object'){for(const t of closeTabSummary(d))line(t,closeTabRefusedAll(m)?'result-refused':'');}
      else if(Object.hasOwn(confirmations,m.name))status("result."+m.name,confirmations[m.name]);
      else if(typeof d==='string')status("reply","Получен ответ инструмента.");
      else status("result","Результат получен.");
    }
    const dl=document.createElement('dl'),field=(key,label,value)=>{if(value===undefined||value===null||value==='')return;const dt=document.createElement('dt'),dd=document.createElement('dd');cardLabel(dt,"field."+key,label);dd.textContent=cut(value,300);dl.append(dt,dd);};
    if(a.name)field('file','Файл',a.name);if(a.url||d.url)field('address','Адрес',a.url||d.url);if(a.selector)field('element','Элемент',a.selector);else if(a.id!==undefined)field('element','Элемент','№ '+a.id);
    if(a.question)field('question','Вопрос',a.question);if(m.name==='askUser')field('answer','Ответ',d.answer||d.text);if(d.title)field('page','Страница',d.title);
    if(m.name==='fill'&&a.text)field('input','Введено',String(a.text).length+' символов');
    if(d.truncated)field('size','Объём','Показана часть данных. Полный результат может быть больше.');
    const keys=[['elements','Элементов'],['links','Ссылок'],['requests','Запросов'],['cookies','Cookie'],['files','Файлов'],['tabs','Вкладок']];
    for(const [key,label]of keys)if(Array.isArray(d[key]))field(key,label,d[key].length);
    for(const [key,label]of [['count','Количество'],['total','Всего'],['status','Статус'],['statusCode','Код ответа']])if(typeof d[key]==='number'||typeof d[key]==='string')field(key,label,d[key]);
    if(dl.childNodes.length)box.append(dl);
    const plan=a.steps||a.items||d.plan;
    if(m.name==='plan'&&Array.isArray(plan)){const list=document.createElement('ul');list.className='timeline-checklist';for(const item of plan.slice(0,40)){const li=document.createElement('li');li.textContent=(["done","completed"].includes(item.status)?'✓ ':'○ ')+cut(item.text||item.title||item.step||item,180);list.append(li);}box.append(list);}
    else if(Array.isArray(d.files)){const list=document.createElement('ul');for(const f of d.files.slice(0,8)){const li=document.createElement('li');li.textContent=cut(typeof f==='string'?f:f.name||f.filename||'Файл',120)+(Number.isFinite(f.bytes)?' · '+f.bytes.toLocaleString('ru-RU')+' байт':'');list.append(li);}box.append(list);}
    let text=typeof d==='string'?d:d.text||d.content||d.answer||(m.name==='closeTab'?'':d.note);
    if(typeof text==='string'&&text&&!m.error&&m.name!=='askUser')line(cut(text,900),'result-text');
    if(!m.error&&!text&&!dl.childNodes.length&&m.name!=='plan'&&m.name!=='closeTab')status("below","Технические данные доступны ниже.","result-text");
    if(m.image&&/^image\/(png|jpeg|webp)$/.test(m.mime||'')){const img=document.createElement('img');img.className='shot';bindLabel(img,"screenshot","alt");img.src='data:'+m.mime+';base64,'+m.image;img.tabIndex=0;bindLabel(img,"zoom","title");box.append(img);}
    return box;
  }
  function toolDiagnostics(m){
    const d=document.createElement('details');d.className='tool-diagnostic';const heading=document.createElement('summary');cardLabel(heading,"diagnostics","Технические данные · JSON");d.append(heading);
    d.addEventListener('toggle',()=>{if(!d.open||d.querySelector('pre'))return;const pre=document.createElement('pre');
      const val=JSON.stringify({arguments:m.args,result:m.pending?'Выполняется…':m.data,durationMs:m.durationMs},(key,v)=>/^(image|dataUrl)$/i.test(key)?'[изображение]':/^(password|token|authorization|api[_-]?key|secret)$/i.test(key)?'[скрыто]':v,2)||'';
      pre.textContent=val.length>20000?val.slice(0,20000)+'\n… Только отображение сокращено.':val;d.append(pre);
    });return d;
  }

  function details(label, data) {
    const d = document.createElement("details");
    d.className = "context-details";
    const title = document.createElement("summary");
    title.textContent = label;
    d.append(title);
    d.addEventListener("toggle", () => {
      if (d.open && !d.querySelector("pre")) {
        const pre = document.createElement("pre");
        const str =
          typeof data === "string" ? data : JSON.stringify(data, null, 2);
        pre.textContent =
          str.length > 60000
            ? str.slice(0, 60000) + "\n… Только отображение сокращено."
            : str;
        d.append(pre);
      }
    });
    return d;
  }
  function plural(n,one,few,many){return n%100>=11&&n%100<=14?many:n%10===1?one:n%10>=2&&n%10<=4?few:many;}
  function duration(ms) {
    if (ms < 1000) return Math.round(ms) + act("millis"," мс");
    const sec = Math.round(ms / 1000);
    return sec < 60
      ? sec + act("seconds"," с")
      : Math.floor(sec / 60) + act("minutes"," мин ") + (sec % 60) + act("seconds"," с");
  }
  function contextDetails(data) {
    const d = document.createElement("details");
    d.className = "context-details context-overview";
    const sum = document.createElement("summary");
    sum.textContent = data.unavailable
      ? "Контекст страницы недоступен"
      : "Контекст страницы" +
        (data.attachments?.length
          ? " · +" + data.attachments.length + " фрагм."
          : "");
    const card = document.createElement("div");
    card.className = "context-card";
    const title = document.createElement("strong");
    title.textContent = data.title || "Страница";
    const url = document.createElement("p");
    url.textContent = data.url || "";
    url.className = "context-url";
    const stats = document.createElement("p");
    stats.textContent = data.unavailable
      ? String(data.unavailable).slice(0, 250)
      : [
          data.text?.length
            ? data.text.length.toLocaleString("ru-RU") + " символов текста"
            : "",
          data.html?.length
            ? data.html.length.toLocaleString("ru-RU") + " символов HTML"
            : "",
          data.elements?.length ? data.elements.length + " элементов" : "",
        ]
          .filter(Boolean)
          .join(" · ");
    card.append(
      title,
      url,
      stats,
      details("Диагностика · исходные данные", data),
    );
    d.append(sum, card);
    return d;
  }
  function argumentsLabel(name, a = {}) {
    let value =
      a.selector ||
      a.id ||
      a.url ||
      a.direction ||
      a.method ||
      a.requestId ||
      "";
    if (name === "scroll")
      value = [a.direction, a.x, a.y, a.deltaY]
        .filter((x) => x !== undefined)
        .join(" ");
    if (name === "evaluate") value = String(a.expression || "").split("\n")[0];
    return String(value).slice(0, 75);
  }
  // §5.4: the model may end a reply with ```followups ["…","…"]```. It is
  // never shown as text; the questions become buttons under the last answer.
  function splitFollowups(text){
    const s=String(text||"");const i=s.search(/```(?:rooted-)?followups\b/);
    if(i<0)return {text:s,items:[]};
    const body=s.slice(i).replace(/^```[^\n]*\n?/,"").replace(/```[\s\S]*$/,"");
    let items=[];
    try{const v=JSON.parse(body);if(Array.isArray(v))items=v;}
    catch{items=body.split("\n").map(x=>x.replace(/^\s*(?:[-*•]|\d+[.)])\s*/,"").replace(/^"|",?$/g,"").trim());}
    items=items.map(x=>String(x||"").replace(/\s+/g," ").trim().slice(0,160)).filter(Boolean).slice(0,3);
    return {text:s.slice(0,i).replace(/\s+$/,""),items};
  }
  function visibleText(m){return m.role==="assistant"?splitFollowups(m.text||"").text:(m.text||"");}
  // §5.7: sources of a turn — pages the agent opened or read, one per host.
  function turnSources(tools){
    const seen=new Map();
    for(const m of tools){
      for(const raw of [m.args?.url,m.data?.url,m.data?.finalUrl]){
        if(typeof raw!=="string")continue;let u;try{u=new URL(raw);}catch{continue;}
        if(!["http:","https:"].includes(u.protocol))continue;
        const host=u.hostname.replace(/^www\./,"");if(!host||seen.has(host))continue;
        seen.set(host,{host,url:u.href,title:typeof m.data?.title==="string"?m.data.title.slice(0,120):""});
      }
      if(seen.size>=8)break;
    }
    return [...seen.values()];
  }
  function sourcesBox(list){
    const box=document.createElement("div");box.className="message-sources";
    const head=document.createElement("span");head.className="sources-head";bindLabel(head,"sources");box.append(head);
    for(const x of list){
      const a=document.createElement("a");a.className="source-chip";a.href=x.url;a.target="_blank";a.rel="noopener noreferrer";a.title=x.title?x.title+"\n"+x.url:x.url;
      const fav=document.createElement("span");fav.className="source-fav";fav.textContent=x.host[0].toUpperCase();fav.setAttribute("aria-hidden","true");
      fav.style.setProperty("--fav-h",String([...x.host].reduce((h,c)=>(h*31+c.charCodeAt(0))%360,7)));
      const name=document.createElement("span");name.textContent=x.host;a.append(fav,name);box.append(a);
    }
    return box;
  }
  // §5.7 live step ribbon: what the agent is doing right now, in words.
  function stepLabel(m){
    const a=m.args||{};let host="";for(const raw of [a.url,m.data?.url]){try{if(raw)host=new URL(raw).hostname.replace(/^www\./,"");}catch{}if(host)break;}
    const n=String(m.name||"");
    if(n==="navigate"||n==="openTab")return host?act("step.open","Открывает ")+host:act("step.openPage","Открывает страницу");
    if(["snapshot","extract","findText","query","inspect","source","styles","frames"].includes(n))return host?act("step.read","Читает ")+host:act("step.readPage","Читает страницу");
    if(n==="screenshot")return act("step.look","Смотрит на страницу");
    if(["click","fill","select","removeElement","setStyles"].includes(n))return act("step.act","Действует на странице");
    if(n==="runSubagent")return act("step.helper","Запускает помощника");
    if(n==="askUser")return act("step.reply","Ждёт вашего ответа");
    if(n.startsWith("memory"))return act("step.memory","Работает с памятью");
    if(n.startsWith("mcp_"))return act("step.call","Обращается к ")+(MCP_TITLES[n.slice(4).split("_")[0]]||act("step.service","сервису"));
    if(n.startsWith("file")||n==="archive")return act("step.files","Работает с файлами");
    return act("step.run","Выполняет ")+n;
  }
  function paintCount(el) {
    const {running, fail, total}=el.counts;
    el.textContent=running ? act("busy","В работе") : fail
      ? total+" · "+act("errors","ошибок "+fail,{count:fail})
      : act("actionCount",total+" "+plural(total,"действие","действия","действий"),{count:total});
  }
  const turnLabels={paused:"Приостановлено",completed:"Завершено за",waiting:"Ожидаю ответ",
    working:"Работаю",stopped:"Прервано",actions:"Действия"};
  function paintTurn(wrap) {
    const {state,elapsed,count,failures,runningTool}=wrap.turnLabel;
    const prefix=act(state,turnLabels[state])+(state==="completed" ? " " : " · ");
    const suffix=" · "+act("calls",count+" "+plural(count,"вызов","вызова","вызовов"),{count})
      +(failures ? " · "+act("errors","ошибок "+failures,{count:failures}) : "");
    const time=wrap.liveStart ? Math.max(0,Date.now()-wrap.liveStart) : elapsed;
    wrap.labelEl.textContent=prefix+duration(time)+suffix;
    wrap.livePrefix=prefix; wrap.liveSuffix=suffix;
    const step=runningTool ? stepLabel(runningTool) : "";
    if(wrap.stepEl.textContent!==step)wrap.stepEl.textContent=step;
    wrap.stepEl.hidden=!step;
  }
  function fmtClock(sec){sec=Math.max(0,Math.round(sec||0));return Math.floor(sec/60)+":"+String(sec%60).padStart(2,"0");}
  // §5.13: a voice message is shown like in Telegram: player, waveform,
  // duration and «Показать текст» for the local transcription.
  function voiceBubble(node,m){
    const v=m.voice;let box=node.querySelector(":scope > .voice-message");
    if(!v||!mediaURL(v.dataUrl||"")){box?.remove();node.classList.remove("has-voice");return;}
    node.classList.add("has-voice");
    if(box&&box._src===v.dataUrl)return;
    box?.remove();box=document.createElement("div");box.className="voice-message";box._src=v.dataUrl;
    const audio=document.createElement("audio");audio.preload="metadata";audio.src=v.dataUrl;
    const play=document.createElement("button");play.type="button";play.className="voice-play";bindLabel(play,"play","aria-label");
    const wave=document.createElement("div");wave.className="voice-peaks";wave.setAttribute("aria-hidden","true");
    const peaks=Array.isArray(v.peaks)&&v.peaks.length?v.peaks.slice(0,48):Array.from({length:32},()=>0.3);
    for(const p of peaks){const i=document.createElement("i");i.style.height=Math.round(14+Math.max(0,Math.min(1,Number(p)||0))*86)+"%";wave.append(i);}
    const time=document.createElement("span");time.className="voice-duration";time.textContent=fmtClock(v.duration);
    const toggle=document.createElement("button");toggle.type="button";toggle.className="voice-text-toggle";bindLabel(toggle,"showTranscript");toggle.setAttribute("aria-expanded","false");
    toggle.onclick=()=>{const open=!node.classList.contains("voice-open");node.classList.toggle("voice-open",open);bindLabel(toggle,open?"hideTranscript":"showTranscript");toggle.setAttribute("aria-expanded",String(open));};
    const sync=()=>{const on=!audio.paused;play.dataset.playing=String(on);bindLabel(play,on?"pause":"play","aria-label");const r=audio.duration?audio.currentTime/audio.duration:0;
      [...wave.children].forEach((x,i)=>x.classList.toggle("played",i/wave.children.length<r));time.textContent=fmtClock(on||audio.currentTime?audio.currentTime:v.duration);};
    play.onclick=()=>{if(audio.paused)audio.play().catch(()=>{});else audio.pause();};
    for(const e of ["play","pause","timeupdate","ended"])audio.addEventListener(e,sync);
    box.append(play,wave,time,toggle,audio);node.insertBefore(box,node.body);
  }
  class View {
    constructor(container, welcome) {
      this.el = container;
      this.welcome = welcome;
      this.nodes = new Map();
      this.reduced = matchMedia("(prefers-reduced-motion: reduce)").matches;
      this.timer = null;
      this.dirty = new Set();
      this.pinned = true;
      // r8955: "jump to latest" pill, shown only when the reader scrolled away.
      this.jump=document.createElement("div");this.jump.className="chat-jump";
      const jumpButton=document.createElement("button");jumpButton.type="button";jumpButton.className="chat-jump-button";
      this.labelJump = () => {
        jumpButton.title = root.RootedI18n?.t("ai.history.jump") ?? "К последнему сообщению";
        jumpButton.setAttribute("aria-label", jumpButton.title);
      };
      this.labelJump();jumpButton.tabIndex=-1;
      jumpButton.innerHTML='<svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M12 5v14M6 13l6 6 6-6"/></svg>';
      jumpButton.onclick=()=>{this.pinned=true;this.el.scrollTo({top:this.el.scrollHeight,behavior:motionOff()?"auto":"smooth"});this.syncJump();};
      this.jump.append(jumpButton);this.el.append(this.jump);
      this.el.addEventListener("scroll",()=>{this.pinned=this.el.scrollHeight-this.el.scrollTop-this.el.clientHeight<90;this.syncJump();},{passive:true});
      this.follow = () => {if(this.pinned)this.el.scrollTop=this.el.scrollHeight;};
      // Growth of any message (streamed text, an expanding step) keeps a pinned
      // reader at the bottom in the same frame instead of after the next chunk.
      this.resize=root.ResizeObserver?new ResizeObserver(()=>{this.follow();this.syncJump();}):null;
    }
    refreshLabels() {
      this.labelJump();
      // Only on a language change; no observer, first-paint or frame scan.
      for (const node of this.el.querySelectorAll("[data-ai-label]")) {
        cardLabels.get(node)?.(node);
        const slots = labels.get(node);
        if (slots) for (const attr in slots) writeLabel(node, slots[attr], attr);
      }
      for (const header of this.el.querySelectorAll(".message.user > header, .message.error > header"))
        header.textContent = messageText(header.parentNode.classList.contains("user") ? "user" : "paused");
    }
    syncJump(){
      const away=!this.pinned&&this.el.scrollHeight-this.el.scrollTop-this.el.clientHeight>160;
      if(this.jump.classList.contains("visible")!==away){this.jump.classList.toggle("visible",away);this.jump.firstChild.tabIndex=away?0:-1;}
    }
    track(node){if(this.resize&&!node._tracked){node._tracked=true;this.resize.observe(node);}}
    streamState(node,m){
      const streaming=m.role==="assistant"&&!!m.incomplete;
      node.classList.toggle("streaming",streaming);
      node.classList.toggle("is-waiting",streaming&&!m.text&&!m.reasoningText);
      if(node.body)node.body._animateBlocks=streaming;
      if(node.thinkingBox)node.thinkingBox.dataset.state=m.thinking&&m.incomplete?"thinking":m.reasoningText?"done":"waiting";
    }
    actions(node,m){
      // Copy the final answer as written (markdown source), not the rendered DOM.
      const final=m.role==="assistant"&&!m.incomplete&&!node.activity&&!!m.text;
      let bar=node.querySelector(":scope > .message-actions");
      if(!final){bar?.remove();return;}
      if(!bar){
        bar=document.createElement("div");bar.className="message-actions";
        const copy=document.createElement("button");copy.type="button";copy.className="message-action";bindLabel(copy,"copyReply","title");bindLabel(copy,"copyReply","aria-label");
        copy.innerHTML='<svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" aria-hidden="true"><rect x="8" y="8" width="12" height="12" rx="2.5"/><path d="M16 8V6a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v8a2 2 0 0 0 2 2h2"/></svg><span></span>';
        bindLabel(copy.querySelector("span"),"copy");
        copy.onclick=async()=>{const text=copy.querySelector("span");try{await navigator.clipboard.writeText(node.target||"");bindLabel(text,"copied");copy.classList.add("done");}catch{bindLabel(text,"failed");}clearTimeout(copy._reset);copy._reset=setTimeout(()=>{bindLabel(text,"copy");copy.classList.remove("done");},1600);};
        bar.append(copy);node.append(bar);
      }
    }
    updateStreaming(m,{display="smooth"}={}) {
      const node=this.nodes.get(m.uiId);if(!node)return;
      this.display=display;const next=visibleText(m);
      // §5.1: measure how fast text arrives, so the reveal runs at that pace.
      const nowT=performance.now();if(next.length>(node.target||"").length&&node.lastArrive){const dt=Math.max(16,nowT-node.lastArrive),rate=(next.length-node.target.length)*1000/dt;node.inRate=node.inRate?node.inRate*0.7+rate*0.3:rate;}
      if(next.length!==(node.target||"").length)node.lastArrive=nowT;
      node.target=next;node.incomplete=!!m.incomplete;
      node.classList.toggle("is-thinking",!!m.thinking&&!!m.incomplete);
      this.streamState(node,m);
      const box=node.thinkingBox;
      if(box){
        bindLabel(box.querySelector(".thinking-label")||box.firstChild,
          m.thinking?"thinking":m.reasoningText?"thought":"waitingModel");
        box._text=m.reasoningText||act("providerWaiting","Провайдер пока не передал открытый текст thinking.");
        const live=!!m.incomplete&&!!m.reasoningText;
        box.ontoggle=()=>fillThinking(box,false);fillThinking(box,live);
      }
      if(node.painted!==node.target)this.dirty.add(node);
      this.animate();
    }
    render(messages, { display = "smooth", active = false, settle = false } = {}) {
      this.display = display;
      const bottom =
        this.el.scrollHeight - this.el.scrollTop - this.el.clientHeight < 90;
      this.pinned=bottom;
      this.welcome.hidden = !!messages.length;
      const desired = [];
      const turnInfo = new Map(),
        interim = new Set();
      let current;
      for (const m of messages) {
        m.uiId ||= crypto.randomUUID();
        if (m.role === "user") {
          current = { user: m, tools: [], assistants: [] };
          turnInfo.set(m.uiId, current);
        }
        if (!current) continue;
        if (m.role === "tool") current.tools.push(m);
        if (m.role === "assistant") current.assistants.push(m);
      }
      for (const info of turnInfo.values())
        for (const m of info.assistants)
          if (m !== info.assistants.at(-1) || m.calls?.length)
            interim.add(m.uiId);
      // F2: media attached during a turn (attachMedia runs between tool calls)
      // is shown on that turn's final answer, not inside the folded activity.
      const turnMedia = new Map();
      for (const info of turnInfo.values()) {
        const last = info.assistants.at(-1), all = info.assistants.flatMap(m => Array.isArray(m.media) ? m.media : []);
        if (last && all.length) turnMedia.set(last.uiId, all);
      }
      const sourcesFor = new Map();
      for (const info of turnInfo.values()) {
        const last = info.assistants.at(-1);
        if (last && info.tools.length && !last.incomplete) { const list = turnSources(info.tools); if (list.length) sourcesFor.set(last.uiId, list); }
      }
      let toolSegment = null;
      let turn = "start",
        turnTitle = "Действия в браузере";
      for (const m of messages) {
        m.uiId ||= crypto.randomUUID();
        if (m.role === "user") {
          turn = m.uiId;
          turnTitle = m.text.slice(0, 80);
        }
        if (m.role === "tool") {
          const stage = m.args?.task || m.task || turnTitle;
          // Owner: MCP calls are not browser actions — own group per service.
          const kind = toolKind(m.name);
          if (!toolSegment || toolSegment.turn !== turn || toolSegment.stage !== stage || toolSegment.kind !== kind)
            toolSegment = {turn, stage, kind, key: "tools:" + m.uiId};
          const key = toolSegment.key;
          let group = this.nodes.get(key);
          if (!group) {
            group = document.createElement("details");
            group.className = "task-group";
            group.open = true;
            group.activity = true;
            group.turnKey = turn;
            group.uiKey = key;
            const sum = document.createElement("summary");
            const heading = document.createElement("span");
            heading.className = "task-heading";
            // Without an explicit task title the stage is the user's own prompt;
            // repeating it above the steps read as noise.
            if (stage === turnTitle && !m.args?.task && !m.task)
              bindCard(heading, el => { el.textContent=toolKindTitle(kind); });
            else heading.textContent=stage;
            const count = document.createElement("span");
            count.className = "task-count";
            sum.append(heading, count);
            group.append(sum);
            group.rows = new Map();
            this.nodes.set(key, group);
          }
          if (!desired.includes(group)) desired.push(group);
          let row = group.rows.get(m.callId||m.uiId);
          if (!row) {
            row = document.createElement("details");
            row.className = "tool-row";
            arrive(row);
            row.append(document.createElement("summary"));
            row.records = [];
            group.rows.set(m.callId||m.uiId, row);
            group.append(row);
          }
          row.nextRecords ||= [];
          row.nextRecords.push(m);
          continue;
        }
        toolSegment = null;
        const shownMedia = m.role !== "assistant" ? null : turnMedia.has(m.uiId) ? turnMedia.get(m.uiId) : interim.has(m.uiId) ? null : m.media;
        if (m.role === "assistant" && !m.text && !m.reasoningText && !m.incomplete && !shownMedia?.length) continue;
        if (m.role === "assistant" && !m.text && !m.reasoningText && m.calls?.length && !shownMedia?.length) continue;
        let node = this.nodes.get(m.uiId);
        if (!node) {
          node = document.createElement("article");
          node.className = "message " + m.role;
          arrive(node);
          this.track(node);
          node.append(document.createElement("header"));
          node.body = document.createElement("div");
          node.body.className = "reply";
          node.append(node.body);
          node.painted = "";
          node.target = "";
          node.uiKey=m.uiId;
          this.nodes.set(m.uiId, node);
        }
        node.turnKey = turn;
        node.dataset.status=m.status||"";
        node.classList.toggle("is-thinking",!!m.thinking&&!!m.incomplete);
        if(m.role==="assistant"){
          if(!node.thinkingBox){
            const box=document.createElement("details");box.className="model-thinking";
            const sum=document.createElement("summary"),body=document.createElement("div");body.className="thinking-content";
            // Icon + label spans: the label shimmers while the model thinks.
            const icon=document.createElement("span"),label=document.createElement("span");icon.className="thinking-icon";icon.setAttribute("aria-hidden","true");label.className="thinking-label";sum.append(icon,label);
            box.append(sum,body);node.insertBefore(box,node.body);node.thinkingBox=box;
          }
          const box=node.thinkingBox;box.hidden=!m.reasoningText&&!m.incomplete;
          bindLabel(box.querySelector(".thinking-label")||box.firstChild,
            m.thinking?"thinking":m.reasoningText?"thought":"waitingModel");
          // Only provider-supplied visible text. Encrypted/redacted reasoning never enters the UI.
          box._text=m.reasoningText||act("providerWaiting","Провайдер пока не передал открытый текст thinking.");
          box.ontoggle=()=>fillThinking(box,false);
          fillThinking(box,!!m.incomplete&&!!m.reasoningText);
        }
        // §23: the compaction note belongs to the running turn. As a top-level
        // node it split the turn into two «Работаю» rows (15 → 3 calls).
        node.activity = interim.has(m.uiId) || (m.role === "event" && m.event === "summary" && turn !== "start");
        this.streamState(node,m);
        node.querySelector("header").textContent =
          m.role === "event"
            ? ({summary:"Context",model_changed:"Model",model_selected:"Model",waiting:"Needs input",clarified:"Resumed"}[m.event]||"Agent")
            : m.role === "user"
            ? messageText("user")
            : m.role === "error"
              ? messageText("paused")
              : (m.modelLabel || m.model || "ROOTED AI"); // §12: live status lives only in the composer pill
        // §12 (s12): while a reply streams, the composer pill is the only status;
        // the model line appears once there is actual reply text.
        node.querySelector("header").hidden = m.role === "assistant" && !!m.incomplete && !m.text;
        node.target = visibleText(m);
        node.incomplete = !!m.incomplete;
        if(node.painted!==node.target)this.dirty.add(node);
        if(m.role==="user")voiceBubble(node,m);
        // settle: an opened (restored) chat paints finished replies at once —
        // re-typing every old answer made switching chats slow and jumpy.
        if (m.role !== "assistant" || display === "instant" || this.reduced || (settle && !m.incomplete)) {
          if (node.painted !== node.target) {
            prose(node.body, node.target);
            node.painted = node.target;
          }
        } else if (display === "buffered" && m.incomplete) {
          node.body.textContent = "Получаю полный ответ…";
          node.painted = "";
        }
        if (m.context && node.context !== m.context) {
          node.querySelector(".context-details")?.remove();
          node.append(contextDetails(m.context));
          node.context = m.context;
        }
        if(m.images?.length && node.images!==m.images){
          node.querySelector(".message-images")?.remove();const box=document.createElement("div");box.className="message-images";
          for(const x of m.images){if(!root.RootedAIRuntime.validImage(x))continue;const img=document.createElement("img");img.src=x.dataUrl;if(x.name)img.alt=x.name;else bindLabel(img,"attached","alt");img.loading="lazy";img.tabIndex=0;bindLabel(img,"zoom","title");box.append(img);}node.append(box);node.images=m.images;
        }
        // F2: media the model attached with attachMedia (bytes, never hot links).
        const mediaSig=shownMedia?.length?shownMedia.map(x=>(x?.kind||"")+":"+(x?.dataUrl?.length||0)+":"+(x?.source||"")).join("|"):"";
        if(node.mediaSig!==mediaSig){
          node.querySelector(":scope > .message-media")?.remove();
          if(mediaSig){const box=document.createElement("div");box.className="message-media"+(shownMedia.filter(x=>x&&["image","gif"].includes(x.kind||"image")).length>=2?" media-gallery":"");for(const x of shownMedia)if(x)box.append(mediaFigure(x,false));node.body.after(box);}
          node.mediaSig=mediaSig;
        }
        const srcSig=sourcesFor.has(m.uiId)?sourcesFor.get(m.uiId).map(x=>x.host).join("|"):"";
        if(node.srcSig!==srcSig){node.querySelector(":scope > .message-sources")?.remove();if(srcSig){const box=sourcesBox(sourcesFor.get(m.uiId));(node.querySelector(":scope > .message-media")||node.body).after(box);}node.srcSig=srcSig;}
        this.actions(node,m);
        desired.push(node);
      }
      for (const group of desired.filter((n) => n.rows)) {
        let total = 0,
          fail = 0,
          running = 0;
        for (const [key, row] of group.rows) {
          if(!row.nextRecords?.length){row.remove();group.rows.delete(key);continue;}
          const name=(row.nextRecords||[])[0]?.name||row.records?.[0]?.name||key;
          const records = row.nextRecords || [];
          delete row.nextRecords;
          total += records.length;
          fail += records.filter((m) => m.error).length;
          running += records.filter((m) => m.pending).length;
          const signature = records
            .map((m) => m.uiId + ":" + !!m.pending + ":" + !!m.error)
            .join("|");
          if (signature !== row.signature) {
            row.classList.toggle("running",records.some(m=>m.pending));
            row.classList.toggle("done",!records.some(m=>m.pending)&&!records.some(m=>m.error));
            row.signature = signature;
            row.records = records;
            toolHeading(row,name,records);
            row.querySelectorAll(".tool-result").forEach((n) => n.remove());
            const fill = () => {
              if (!row.open || row.querySelector(".tool-result")) return;
              for (const m of row.records) {
                const block = document.createElement("div");
                block.className = "tool-result";
                block.append(friendlyTool(m),toolDiagnostics(m));
                row.append(block);
              }
            };
            row.ontoggle = fill;
            fill();
          }
        }
        const countEl=group.querySelector(".task-count");
        countEl.counts={running,fail,total};
        bindCard(countEl,paintCount);
        group.classList.toggle("failed", !!fail);
      }
      const top = [],
        wrappers = new Map();
      let segment = null;
      for (const node of desired) {
        if (!node.activity) {
          segment = null;
          top.push(node);
          continue;
        }
        if (!segment || segment.turn !== node.turnKey)
          segment = {turn: node.turnKey, key: "activity:" + node.uiKey};
        const key = segment.key;
        let wrap = wrappers.get(key);
        if (!wrap) {
          wrap = this.nodes.get(key);
          if (!wrap) {
            wrap = document.createElement("details");
            wrap.className = "activity-turn";
            const sum = document.createElement("summary");
            wrap.labelEl = document.createElement("span"); wrap.labelEl.className = "turn-label";
            wrap.stepEl = document.createElement("span"); wrap.stepEl.className = "step-live"; wrap.stepEl.hidden = true;
            sum.append(wrap.labelEl, wrap.stepEl);
            wrap.append(sum);
            wrap.content = document.createElement("div");
            wrap.content.className = "activity-content";
            wrap.append(wrap.content);
            wrap.firstChild.onclick = () => {
              wrap.userTouched = true;
            };
            this.nodes.set(key, wrap);
            this.track(wrap);
            wrap.open = active;
          }
          wrap.turnKey = node.turnKey;
          wrap.next = [];
          wrappers.set(key, wrap);
          top.push(wrap);
        }
        wrap.next.push(node);
      }
      for (const [key, wrap] of wrappers) {
        const info = turnInfo.get(wrap.turnKey);
        const tools = wrap.next.flatMap(n => n.rows ? [...n.rows.values()].flatMap(r => r.records || []) : []);
        const elapsed = info?.user.startedAt
          ? Math.max(
              0,
              (info.user.completedAt || Date.now()) - info.user.startedAt,
            )
          : tools.reduce((v, m) => v + (m.durationMs || 0), 0);
        const done = !!info?.user.completedAt;
        const failures = tools.filter((m) => m.error).length;
        const state = info?.user.startedAt
          ? done
            ? (["error","stopped"].includes(info?.user.outcome) ? "paused" : "completed")
            : active ? (tools.some(m=>m.name==="askUser"&&m.pending) ? "waiting" : "working") : "stopped"
          : "actions";
        // Refresh only the label and the two pieces reused by the 1s clock.
        wrap.liveStart = !done && active && info?.user.startedAt ? info.user.startedAt : 0;
        const runningTool = !done && active ? [...tools].reverse().find(m => m.pending) : null;
        wrap.turnLabel={state,elapsed,count:tools.length,failures,runningTool};
        bindCard(wrap,paintTurn);
        if (done && !wrap.userTouched) wrap.open = false;
        wrap.dataset.state = done ? (["error","stopped"].includes(info?.user.outcome) ? "paused" : "done") : active ? "running" : "stopped";
        let previous = null;
        for (const n of wrap.next) {
          if (previous) {
            if (previous.nextElementSibling !== n) previous.after(n);
          } else if (wrap.content.firstElementChild !== n)
            wrap.content.prepend(n);
          previous = n;
        }
      }
      const keep = new Set([...desired, ...wrappers.values()]);
      for (const [k, node] of this.nodes)
        if (!keep.has(node)) {
          node.remove();
          this.nodes.delete(k);this.dirty.delete(node);
          // Chat switches drop whole node sets; keep the observer from pinning them.
          if(node._tracked){this.resize?.unobserve(node);node._tracked=false;}
        }
      let prev = this.welcome;
      for (const node of top) {
        if (prev.nextElementSibling !== node) prev.after(node);
        prev = node;
      }
      this.followups(messages, active);
      if (bottom) this.el.scrollTop = this.el.scrollHeight;
      this.animate();
      this.syncClock();
    }
    // §5.4: 2–3 follow-up questions under the last finished answer.
    followups(messages, active) {
      let enabled=true;try{enabled=root.RootedUI?.getPreferences?.().aiFollowups!==false;}catch{}
      const last=messages.at(-1);
      const items=enabled&&!active&&last?.role==="assistant"&&!last.incomplete&&!last.calls?.length?splitFollowups(last.text).items:[];
      const node=items.length?this.nodes.get(last.uiId):null;
      const sig=node?last.uiId+":"+items.join("|"):"";
      if(this.followSig===sig)return;
      this.followSig=sig;this.followBox?.remove();this.followBox=null;
      if(!node)return;
      const box=document.createElement("div");box.className="followups";box.setAttribute("role","group");bindLabel(box,"suggestions","aria-label");
      items.forEach((q,i)=>{const b=document.createElement("button");b.type="button";b.className="followup";b.textContent=q;b.dataset.index=String(i);
        b.onclick=()=>this.onFollowup?.(q);
        b.onkeydown=e=>{const all=[...box.querySelectorAll(".followup")];const k=all.indexOf(b);
          if(e.key==="ArrowDown"||e.key==="ArrowRight"){e.preventDefault();all[(k+1)%all.length].focus();}
          else if(e.key==="ArrowUp"||e.key==="ArrowLeft"){e.preventDefault();if(k===0&&e.key==="ArrowDown")return;all[(k-1+all.length)%all.length].focus();}
          else if(e.key==="Escape"){e.preventDefault();this.onFollowupEscape?.();}};
        box.append(b);});
      node.append(box);this.followBox=box;arrive(box);
    }
    focusFollowups(){const b=this.followBox?.querySelector(".followup:last-child");if(b){b.focus();return true;}return false;}
    syncClock() {
      const live = () => [...this.nodes.values()].filter(w => w.liveStart && w.isConnected && w.dataset.state === "running");
      if (!live().length) { if (this.clock) { clearInterval(this.clock); this.clock = 0; } return; }
      if (this.clock) return;
      this.clock = setInterval(() => {
        const rows = live();
        if (!rows.length) { clearInterval(this.clock); this.clock = 0; return; }
        for (const w of rows) (w.labelEl || w.firstChild).textContent = w.livePrefix + duration(Math.max(0, Date.now() - w.liveStart)) + w.liveSuffix;
      }, 1000);
    }
    animate() {
      if (this.timer) return;
      // r8955: frame-paced reveal. The old loop pasted max(24, backlog/4)
      // characters every 70 ms, so replies arrived in visible lurches. Now the
      // backlog drains at a rate proportional to its size (≈0.45 s while the
      // model streams, faster once it finished), with a 90 chars/s floor and
      // cuts snapped to the next word boundary.
      const frame = root.requestAnimationFrame ? (fn) => requestAnimationFrame(fn) : (fn) => setTimeout(() => fn(performance.now()), 16);
      let last = performance.now();
      const tick = (now = performance.now()) => {
        this.timer = null;
        const dt = Math.min(64, Math.max(4, now - last)); last = now;
        let more = false;
        for (const node of this.dirty) {
          if (
            !node.body ||
            node.painted === node.target ||
            (this.display === "buffered" && node.incomplete)
          ) {this.dirty.delete(node);continue;}
          let n = node.painted.length;
          if (!node.target.startsWith(node.painted)) {
            n = 0;node.carry = 0;node.body._proseEpoch=(node.body._proseEpoch||0)+1;
          }
          const remain = node.target.length - n;
          let count = remain;
          if (!this.reduced && this.display !== "instant") {
            // §5.1: a steady pace equal to the arrival rate; catch up when the
            // backlog exceeds ~1 s, finish the rest within ~0.25 s at the end.
            const rate = node.incomplete
              ? Math.max(40, node.inRate || 90, remain / 1.0, remain > 600 ? remain / 0.5 : 0)
              : Math.max(90, remain / 0.22);
            node.carry = (node.carry || 0) + rate * dt / 1000;
            count = Math.floor(node.carry);
            if (count < 1) { more = true; continue; }
            node.carry -= count;
            const end = n + count, space = node.target.indexOf(" ", end);
            if (space !== -1 && space - end < 10) count = space + 1 - n;
            count = Math.min(remain, count);
          }
          node.painted = node.target.slice(0, n + count);
          proseAsync(node.body, node.painted, this.follow);
          if (node.painted !== node.target) more = true;
          else this.dirty.delete(node);
        }
        if (more) this.timer = frame(tick);
      };
      this.timer = frame(tick);
    }
  }
  root.RootedChatView = { View, prose, safeURL, splitFollowups, richCard, turnSources, stepLabel };
})(globalThis);
