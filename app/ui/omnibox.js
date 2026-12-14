/* Chrome controller: input stays in the chrome renderer; a focusless native
   child renders the dropdown. All navigation and AI actions need an explicit pick. */
(() => {
  'use strict';
  const C=window.RootedOmniboxCore,R=window.RootedUI,input=document.getElementById('omnibox');
  if(!C||!R||!input)return;
  let sources={history:[],bookmarks:[]},index=[],worker=null,job=0,sequence=0,model=0;
  let engine='ddg',online=false,editing=false,open=false,composing=false,locked=false,typed=false,populated=false;
  // Rows of the model dismissed last, kept for a pointer press in flight.
  let pending=null;
  let rows=[],selected=0,remote=[],status='local',timer=0,snapshot=0,escapeClosed=false;
  let tabs=[],activeId=0,activeUrl='',renderFrame=0,actionEpoch=0;
  // The bridge passes Present through unchanged, but only model/index on Hover.
  // Keep row identity separate from presentation order and keyboard ownership.
  let presentId=0,keyId=0;
  const rpc=d=>R.json(d);
  const quiet=d=>rpc(d).catch(()=>null);
  const accessible=document.createElement('div');accessible.id='omnibox-options';accessible.className='sr-only';accessible.setAttribute('role','listbox');accessible.setAttribute('aria-label',(globalThis.RootedI18n?.t('omnibox.addressBarSuggestions') ?? "Подсказки адресной строки"));document.body.append(accessible);
  const live=document.createElement('div');live.className='sr-only';live.setAttribute('role','status');live.setAttribute('aria-live','polite');document.body.append(live);
  input.setAttribute('role','combobox');input.setAttribute('aria-autocomplete','list');input.setAttribute('aria-controls',accessible.id);input.setAttribute('aria-expanded','false');
  try {
    if(R.preview)throw new Error('Preview uses the local model');
    worker=new Worker('omnibox-worker.js');
    worker.onmessage=({data})=>{if(data.id===job&&editing&&!composing&&!locked)applyRows(data.rows);};
    worker.onerror=()=>{worker?.terminate();worker=null;index=C.prepare({...sources,tabs});rank();};
  } catch (_) {}
  function refreshIndex(){
    const localTabs=tabs.map(t=>({id:t.id,url:t.url,title:t.title}));
    if(worker)worker.postMessage({type:'sources',sources:{...sources,tabs:localTabs}});
    else index=C.prepare({...sources,tabs:localTabs});
  }
  function rank(){
    if(!editing||composing||escapeClosed)return;
    const data={type:'query',id:++job,query:input.value,engine,remote,activeId};
    if(worker)worker.postMessage(data);else if(!locked)applyRows(C.suggest({...data,index}));
  }
  function a11y(){
    accessible.replaceChildren();
    rows.forEach((r,i)=>{const n=document.createElement('div');n.id='omnibox-option-'+i;n.setAttribute('role','option');n.setAttribute('aria-selected',String(i===selected));n.textContent=r.title+' — '+r.detail;accessible.append(n);});
    input.setAttribute('aria-expanded',String(open));
    if(open&&rows[selected])input.setAttribute('aria-activedescendant','omnibox-option-'+selected);else input.removeAttribute('aria-activedescendant');
  }
  function schedulePresent(){if(!renderFrame)renderFrame=requestAnimationFrame(()=>{renderFrame=0;present();});}
  function present(){
    if(!editing||!open||!rows.length||composing||escapeClosed)return;
    const box=document.getElementById('url-wrap').getBoundingClientRect();
    if(box.width<1||box.height<1){close(true);return;}
    const sent=model;
    // Keep ranking keys in rows (including pending picks), not in the visual copy.
    const cursor={owner:performance.timeOrigin,frame:++presentId,key:keyId};
    const message={cmd:'omniboxPresent',model,rows:rows.map(({key,...row})=>row),selected,query:input.value,
      engine,online,status,x:box.x,bottom:box.bottom,top:box.top,width:box.width,cursor};
    // A huge, mostly whitespace query can have very short ranking keys.
    // Keep the original 64 KiB bridge budget even in that case.
    if(message.query.length>4096&&new TextEncoder().encode(JSON.stringify(message)).length>65536)delete message.cursor;
    quiet(message).then(result=>{if(sent===model&&result?.shown===false&&open){open=false;a11y();}});
  }
  function applyRows(next){
    if(!editing||composing||locked||escapeClosed)return;
    const wasOpen=open;
    const locale=globalThis.RootedI18n;
    const list=Array.isArray(next)?next:[];
    if(locale?.locale==="en-US"){
      // Only the model's generated labels, not the user's query, URLs or titles.
      const name=(C.engines[engine]||C.engines.ddg)[0];
      for(const row of list){
        if(row.kind==="ai")row.title=locale.t("omnibox.ask");
        if(row.kind==="search")row.detail=locale.t("omnibox.searchEngine",{name});
        if(row.kind==="suggestion")row.detail=locale.t("omnibox.searchSuggestion",{name});
        if(row.kind==="tab")row.detail=locale.t("omnibox.switch",{host:new URL(row.url).hostname.replace(/^www\./,"")});
        if(row.kind==="url")row.detail=locale.t(C.destination(row.text,engine).kind==="external"?"omnibox.openExternal":"omnibox.openAddress");
      }
    }
    // Same rows (e.g. a network answer that only repeats kept suggestions):
    // keep the model id so a click in flight is not dropped as stale.
    if(wasOpen&&list.length&&list.length===rows.length&&list.every((r,i)=>r.key===rows[i].key&&r.title===rows[i].title&&r.url===rows[i].url))return;
    rows=list;selected=0;open=!!rows.length;++model;a11y();
    if(open){live.textContent=globalThis.RootedI18n?.t('omnibox.count',{count:rows.length}) ?? rows.length+' подсказок. Стрелки — выбор, Enter — открыть, Escape — закрыть.';schedulePresent();}
    else if(wasOpen)quiet({cmd:'omniboxHide',immediate:false});
  }
  function close(immediate=true,notify=true){
    // Clicking a row blurs the input, which lands here before the choose event
    // arrives: keep the dismissed rows so the click still opens its target.
    if(open&&rows.length)pending={model,rows,at:Date.now()};
    open=false;rows=[];selected=0;locked=false;escapeClosed=true;++job;++sequence;clearTimeout(timer);a11y();live.textContent='';
    if(notify)quiet({cmd:'omniboxHide',immediate});
  }
  async function loadSources(){
    const id=++snapshot;
    try {
      const data=await rpc({cmd:'omniboxSources'});
      if(id!==snapshot||!editing)return;
      sources={history:data.history||[],bookmarks:data.bookmarks||[]};engine=C.engines[data.engine]?data.engine:'ddg';online=data.online!==false;
      refreshIndex();rank();if(typed)scheduleRemote();
    } catch (_) {status='unavailable';rank();}
  }
  let remoteSeq=0;
  function keepPrefix(list){const q=C.fold(input.value).trim();return q?(Array.isArray(list)?list:[]).filter(v=>typeof v==='string'&&C.fold(v).startsWith(q)):[];}
  function scheduleRemote(){
    clearTimeout(timer);
    if(!editing||composing||escapeClosed)return;
    const q=input.value,seq=sequence;
    if(!typed||!online||!C.remoteAllowed(q)){status='local';return;}
    // Every engine now has a free completion source (Brave borrows DuckDuckGo's).
    status='loading';schedulePresent();
    timer=setTimeout(async()=>{
      // Round 8 (Brave-like): an answer for a prefix of what is typed now is
      // still useful — keep showing it instead of discarding it, so the list
      // does not stay empty while the user keeps typing.
      const live=()=>editing&&!composing&&!escapeClosed&&C.fold(input.value).startsWith(C.fold(q))&&seq>=remoteSeq;
      try {
        let result=await rpc({cmd:'omniboxRemote',text:q});
        if(!live())return;
        let items=Array.isArray(result.items)?result.items:[];
        // Some engines answer nothing for numbers or one letter: ask the shared
        // keyless fallback once before the row set stays local.
        if(!items.length&&['empty','unavailable'].includes(result.status)){
          const second=await rpc({cmd:'omniboxRemote',text:q,fallback:true});
          if(!live())return;
          if(Array.isArray(second.items)&&second.items.length){result=second;items=second.items;}
        }
        const exact=seq===sequence&&input.value===q;
        if(!items.length&&!exact)return; // cancelled/empty answer for an older prefix: keep current rows
        remoteSeq=seq;remote=keepPrefix(items);status=exact?(result.status||'unavailable'):'loading';rank();schedulePresent();
      }catch(_){if(seq===sequence&&editing){status='unavailable';schedulePresent();}}
    },120);
  }
  function changed(){
    if(composing)return;
    // Keep the previous network suggestions that still match the new text
    // until fresh ones arrive (no flicker to an empty list on every key).
    ++actionEpoch;editing=true;typed=true;escapeClosed=false;locked=false;remote=keepPrefix(remote);++sequence;++job;clearTimeout(timer);
    // Instant exact action; slow results can never turn Enter into an old URL.
    applyRows(C.suggest({query:input.value,engine,index:[]}));rank();scheduleRemote();
  }
  async function choose(row,newTab=false){
    if(!row||composing)return;
    const original=input.value,originTab=activeId,epoch=++actionEpoch;
    if(row.kind==='ai') {
      // Keep native input focus until the capability gate accepts this gesture.
      close(true,false);
      try {await rpc({cmd:'omniboxAsk',text:row.text,requestId:crypto.randomUUID()});if(epoch===actionEpoch){editing=false;input.blur();}}
      catch(e){if(epoch!==actionEpoch||activeId!==originTab)return;input.focus();input.value=original;editing=true;escapeClosed=false;changed();R.toast(e.message||(globalThis.RootedI18n?.t('omnibox.couldnTOpenAiYourTextHas') ?? "Не удалось открыть ИИ. Текст сохранён."));}
      return;
    }
    close(true);editing=false;
    const action=row.kind==='tab'&&!newTab?{cmd:'activateTab',id:row.tabId}:{cmd:newTab?'newTab':'navigate',url:row.url};
    try {await rpc(action);if(epoch===actionEpoch)input.blur();}
    catch(e){if(epoch!==actionEpoch||activeId!==originTab)return;input.focus();input.value=original;changed();R.toast(e.message||(globalThis.RootedI18n?.t('omnibox.couldnTOpenThisPage') ?? "Не удалось выполнить переход."));}
  }
  input.addEventListener('focus',()=>{++actionEpoch;pending=null;editing=true;
    // BUGS-r8955 §8: `typed` means the USER typed (set by the input event), not
    // "the field had text on focus". A focus that already shows the URL counts
    // as the first populate, so later tabs pushes never redo select-all.
    typed=false;populated=!!input.value;escapeClosed=false;locked=false;remote=[];status='local';++sequence;applyRows(C.suggest({query:input.value,engine,index:[]}));loadSources();});
  input.addEventListener('input',changed);
  input.addEventListener('compositionstart',()=>{composing=true;close(true);});
  input.addEventListener('compositionend',()=>{composing=false;changed();});
  // Потеря фокуса — не начало перехода: карточка сворачивается анимацией.
  // Выбор строки, Enter и смена вкладки по-прежнему гасят её мгновенно.
  input.addEventListener('blur',()=>{editing=false;typed=false;populated=false;++snapshot;close(false);sources={history:[],bookmarks:[]};index=[];worker?.postMessage({type:'clear'});});
  input.addEventListener('keydown',event=>{
    if(event.isComposing||composing||event.keyCode===229)return;
    if(event.key==='ArrowDown'||event.key==='ArrowUp'){
      event.preventDefault();
      if(!open){escapeClosed=false;locked=false;rank();return;}
      selected=(selected+(event.key==='ArrowDown'?1:-1)+rows.length)%rows.length;++keyId;locked=true;a11y();schedulePresent();
    }else if(event.key==='Enter'){
      event.preventDefault();
      const fallback=C.suggest({query:input.value,engine,index:[]})[0];
      choose(open?rows[selected]:fallback,event.altKey);
    }else if(event.key==='Escape'){
      event.preventDefault();
      if(open)close(false);
      else{input.value=activeUrl;editing=false;input.blur();}
    }else if(event.key==='Tab'){close(false);}
  });
  document.addEventListener('pointerdown',e=>{if(!e.target.closest('#url-wrap'))close(false);},true);
  addEventListener('resize',schedulePresent);
  addEventListener('rooted-design',schedulePresent);
  addEventListener('rooted-native',e=>{if(e.detail?.type==='settingsChanged'&&editing){++sequence;remote=[];quiet({cmd:'omniboxCancel'});loadSources();}});
  new ResizeObserver(schedulePresent).observe(document.getElementById('url-wrap'));
  window.RootedOmnibox=Object.freeze({nativeEvent(ev){
    if(ev.type==='tabs'){
      const changedTab=activeId&&activeId!==ev.active;
      tabs=Array.isArray(ev.tabs)?ev.tabs:[];activeId=ev.active;activeUrl=tabs.find(t=>t.id===activeId)?.url||'';
      if(changedTab){++actionEpoch;editing=false;close(true);input.blur();}
      else if(editing){
        // The initial tabs event may arrive AFTER native focusOmnibox. Populate
        // the URL then, but never replace a draft the user has actually typed.
        // BUGS-r8955 §8: re-assigning the same string collapsed the selection and
        // the follow-up select() re-selected it — a select-all that "flickers
        // away". Only write a value that really differs, and only select on the
        // first populate after focus (or when everything was selected anyway).
        if(!typed){
          const url=activeUrl==='rooted://app/newtab.html'?'':(activeUrl.startsWith('rooted://')&&R.cleanUiUrl?R.cleanUiUrl(activeUrl):activeUrl);
          const all=input.selectionStart===0&&input.selectionEnd===input.value.length;
          if(input.value!==url){input.value=url;if(!populated||all)input.select();}
          else if(!populated)input.select();
          populated=true;
        }
        refreshIndex();rank();
      }
    }else if(ev.type==='omniboxChoose'){
      const fresh=open&&ev.model===model,graced=!fresh&&pending&&ev.model===pending.model&&Date.now()-pending.at<2000;
      const source=fresh?rows:graced?pending.rows:null;
      if(source&&source[ev.index]){if(graced)pending=null;choose(source[ev.index],ev.newTab);}
    }
    else if(ev.type==='omniboxHover'&&open&&ev.model===model&&rows[ev.index]){selected=ev.index;locked=true;a11y();schedulePresent();}
    else if(ev.type==='omniboxDismiss'&&(ev.model===undefined||ev.model===model)){close(true,false);}
    else if(ev.type==='omniboxUnavailable'){close(true,false);R.toast((globalThis.RootedI18n?.t('omnibox.suggestionsDidnTOpenPressEnterTo') ?? "Список подсказок не открылся. Нажмите Enter, чтобы перейти по введённому адресу или выполнить поиск."));}
  }});
})();
