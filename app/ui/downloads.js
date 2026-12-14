/* Shared live view for the downloads page and popup. No polling of downloadsList. */
(() => {
  'use strict';
  const R=window.RootedUI, $=id=>document.getElementById(id);
  const popup=document.body.dataset.page==='downloadsPopup';
  if (!popup && document.body.dataset.page!=='downloads') return;
  const tr = (key, fallback, params) => window.RootedI18n?.t(key, params) ??
    (params ? fallback.replace(/\{(\w+)\}/g, (_, name) => params[name]) : fallback);
  const list=$(popup?'items':'list'), summary=$(popup?'summary':'listCount');
  const activeStates=new Set(['start','progress','paused']);

  // Interrupt reasons from panels.cc DownloadReasonKey / storage «reason».
  const reasons={network:'Прервано: проблема с сетью',server:'Прервано: ошибка сервера','disk-full':'Прервано: нет места на диске',access:'Прервано: нет доступа к папке загрузок',file:'Прервано: ошибка записи файла',blocked:'Заблокировано системой безопасности',expired:'Ссылка истекла',detached:'Вкладка закрылась до конца загрузки',shutdown:'Прервано при закрытии браузера',restart:'Прервано: браузер был закрыт',crash:'Прервано: сбой загрузки'};
  // Watchdog: «updated» is when bytes last moved (native ms timestamp).
  const STALL_MS=30000;
  const stalled=d=>d.state==='progress'&&Number(d.updated)>0&&Date.now()-Number(d.updated)>STALL_MS;
  let records=new Map(), nodes=new Map(), events=new Map(), version=0, request=0, frame=0;
  const bytes=value=>{const n=Math.max(0,Number(value)||0);return n>=2**30?(n/2**30).toFixed(1)+' '+tr("downloads.units.gb", "ГБ"):n>=2**20?(n/2**20).toFixed(1)+' '+tr("downloads.units.mb", "МБ"):n>=1024?(n/1024).toFixed(1)+' '+tr("downloads.units.kb", "КБ"):Math.round(n)+' '+tr("downloads.units.bytes", "Б")};
  const valid=d=>d && Number.isInteger(Number(d.id)) && Number(d.id)>0 && (String(d.name||'').trim() || String(d.path||'').trim());
  const normalize=d=>({...d,id:Number(d.id),state:d.state||d.status||'completed'});
  function schedule(){if(!frame)frame=requestAnimationFrame(()=>{frame=0;render()})}
  const SVG={
    open:'<path d="M14 3h7v7m0-7L10 14M10 5H4v15h15v-6"/>',
    folder:'<path d="M3 6.5A1.5 1.5 0 0 1 4.5 5H9l2 2h8.5A1.5 1.5 0 0 1 21 8.5v9a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 1.5 0 0 1 3 17.5Z"/>',
    pause:'<path d="M9 6v12M15 6v12"/>',resume:'<path d="M8 5v14l11-7Z"/>',
    cancel:'<circle cx="12" cy="12" r="8.5"/><path d="m9 9 6 6m0-6-6 6"/>',remove:'<path d="m7 7 10 10M7 17 17 7"/>',
    copy:'<rect x="8" y="8" width="12" height="12" rx="2"/><path d="M16 8V5a1 1 0 0 0-1-1H5a1 1 0 0 0-1 1v10a1 1 0 0 0 1 1h3"/>'};
  const svg=name=>'<svg class="icon" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">'+SVG[name]+'</svg>';
  const icons=new Map(),pendingIcons=new Map(),ownIcon=new Set(['.exe','.ico','.lnk']);
  const ICON_LIMIT=256,ICON_RETRY_MS=1000;
  const extension=file=>(String(file||'').match(/\.[^.\\/]{1,15}$/)?.[0]||'').toLowerCase();
  function showIcon(view,uri){
    const img=document.createElement('img');img.alt='';img.src=uri;
    view.icon.replaceChildren(img);view.hasIcon=true;
  }
  async function requestIcon(key,id,name){
    // Keep only IDs while waiting: an old reply must not retain a removed row.
    const waiting=new Set([id]);pendingIcons.set(key,waiting);
    let uri='';
    try{
      const result=await command('downloadIcon',id,{name});
      if(typeof result.icon==='string')uri=result.icon;
    }catch{/* Keep the default icon. A later render may try again. */}
    pendingIcons.delete(key);
    if(icons.size>=ICON_LIMIT)icons.delete(icons.keys().next().value);
    icons.set(key,{uri,retryAt:uri?0:Date.now()+ICON_RETRY_MS});
    if(!uri)return;
    for(const rowId of waiting){
      const view=nodes.get(rowId);
      if(view?.iconKey===key)showIcon(view,uri);
    }
  }
  function fileIcon(view,d){
    // Native prefers the stored path to the name. Never share a custom icon
    // or a provisional path whose extension disagrees with the display name.
    const ext=extension(d.name||d.path);
    const individual=ownIcon.has(ext)||(d.path && extension(d.path)!==ext);
    const key=individual?JSON.stringify([d.id,d.path,d.name]):ext||'none';
    if(view.iconKey!==key){
      if(view.hasIcon){view.icon.innerHTML=R.icon('file');view.hasIcon=false;}
      view.iconKey=key;
    }else if(view.hasIcon)return;
    const cached=icons.get(key);
    if(cached?.uri)return showIcon(view,cached.uri);
    if(cached && cached.retryAt>Date.now())return;
    if(cached)icons.delete(key);
    const waiting=pendingIcons.get(key);
    if(waiting)waiting.add(d.id);
    else requestIcon(key,d.id,d.name||'');
  }
  function actionError(text){
    for(const key of ["downloads.missingOnDisk","downloads.controlUnavailable"])
      if(window.RootedI18n?.sourceMatches?.(key,text))return tr(key,text);
    return text;
  }
  function button(label,run,kind='button',iconName=''){
    const b=document.createElement('button');b.type='button';b.className=kind;
    if(iconName){b.className='act';b.innerHTML=svg(iconName);b.setAttribute('aria-label',label);b.title=label;}else b.textContent=label;
    b.onclick=async()=>{if(b.disabled)return;b.disabled=true;try{await run()}catch(e){R.toast(actionError(e.message))}finally{if(b.isConnected)b.disabled=false}};
    return b;
  }
  async function command(cmd,id,extra={}){return R.json({cmd,...(id?{id}:{}),...extra})}
  async function remove(id){
    const result=await command('downloadRemove',id,{deleteFile:false});
    if(result.removed===false&&result.active)throw new Error(tr("downloads.activeError", "Активную загрузку нельзя убрать. Сначала отмените её."));
    records.delete(id);events.set(id,{version:++version,row:null});schedule();
  }
  function createRow(id){
    // Hotfix 5: the rooted://downloads page uses the same Brave-like row as
    // the popup (native file icon, one-line info, round hover actions); the
    // page adds the folder path and a few more actions.
    const row=document.createElement('article');row.className=popup?'item':'item dl-row';row.dataset.downloadId=String(id);
    const icon=document.createElement('div');icon.className='file';icon.innerHTML=R.icon('file');
    const copy=document.createElement('div');copy.className='copy';
    const name=document.createElement('div');name.className='name';
    const info=document.createElement('div');info.className='info';
    const progress=document.createElement('progress');progress.className='download-progress';progress.max=100;
    const actions=document.createElement('div');actions.className='actions';
    copy.append(name,info,progress);
    let where=null;if(!popup){where=document.createElement('div');where.className='where';copy.insertBefore(where,progress);}
    row.append(icon,copy,actions);
    const view={row,icon,name,info,where,progress,actions,state:null};
    row.addEventListener('click',e=>{const d=records.get(id);if(e.target.closest('button')||!d||!view.openable)return;command('openDownload',id).catch(x=>R.toast(x.message));});
    if(!popup){row.tabIndex=0;row.addEventListener('keydown',e=>{if((e.key==='Enter'||e.key===' ')&&e.target===row&&view.openable){e.preventDefault();command('openDownload',id).catch(x=>R.toast(x.message));}});}
    return view;
  }
  const folderOf=path=>{const p=String(path||'');const i=Math.max(p.lastIndexOf('\\'),p.lastIndexOf('/'));return i>0?p.slice(0,i):'';};
  const stamp=at=>{const n=Number(at)||0;if(!n)return 0;return n>1e12?n:n*1000;};
  function dayLabel(ms){
    if(!ms)return tr("downloads.earlier", "Ранее");const d=new Date(ms),t=new Date();const day=x=>new Date(x.getFullYear(),x.getMonth(),x.getDate()).getTime();
    const diff=Math.round((day(t)-day(d))/864e5);if(diff===0)return tr("downloads.today", "Сегодня");if(diff===1)return tr("downloads.yesterday", "Вчера");
    return d.toLocaleDateString(window.RootedI18n?.locale ?? 'ru-RU',{day:'numeric',month:'long',...(d.getFullYear()!==t.getFullYear()?{year:'numeric'}:{})});
  }
  // «осталось 1 ч 5 мин» / «3 мин 20 с» / «45 с» — short enough to fit the popup row.
  const eta=sec=>{const n=Math.ceil(Number(sec)||0);if(n<60)return n+' '+tr("downloads.units.sec", "с");const m=Math.floor(n/60);if(m<60){const s=n%60;return m+' '+tr("downloads.units.min", "мин")+(s&&m<10?' '+s+' '+tr("downloads.units.sec", "с"):'');}const h=Math.floor(m/60);return h+' '+tr("downloads.units.hours", "ч")+(m%60?' '+m%60+' '+tr("downloads.units.min", "мин"):'');};
  function updatePopupRow(view,d){
    const active=activeStates.has(d.state),done=d.state==='completed'||d.state==='complete',gone=done&&d.exists===false;
    const total=Math.max(0,Number(d.total)||0),received=Math.max(0,Number(d.received)||0),speed=d.state==='progress'?Math.max(0,Number(d.speed)||0):0;
    const percent=total>0?Math.min(100,Math.max(0,Number.isFinite(Number(d.percent))&&Number(d.percent)>=0?Number(d.percent):received/total*100)):null;
    view.name.textContent=d.name||tr("downloads.file", "Файл");view.name.title=d.path||d.name||'';
    let text,bad=false;const quiet=stalled(d),retry=quiet||(d.state==='interrupted'&&(d.resumable===true||d.retry===true));
    if(gone)text=tr("downloads.gone", "Удалено");
    else if(done)text=bytes(total||received);
    else if(quiet){text=(window.RootedI18n?.t("downloads.stalled") ?? 'Нет ответа · ')+bytes(received)+(total>0?tr("downloads.of", " из ")+bytes(total):'');bad=true;}
    else if(d.state==='progress'){text=bytes(received)+(total>0?tr("downloads.of", " из ")+bytes(total):'')+' · '+bytes(speed)+tr("downloads.perSecond", "/с");if(Number(d.remaining)>0&&Number.isFinite(Number(d.remaining)))text+=' · '+tr("downloads.eta", "осталось {duration}", {duration:eta(d.remaining)});}
    else if(d.state==='paused')text=tr("downloads.paused", "На паузе · ")+bytes(received)+(total>0?tr("downloads.of", " из ")+bytes(total):'');
    else if(d.state==='start')text=tr("downloads.preparing", "Подготовка…");
    else if(d.state==='interrupted'){text=Object.hasOwn(reasons,d.reason)?tr("downloads.reason."+d.reason, reasons[d.reason]):tr("downloads.failed", "Прервано · не удалось скачать файл");if(!retry&&(d.reason==='expired'||d.reason==='detached'||d.reason==='restart'))text+=' — '+tr("downloads.restart", "скачайте заново");bad=true;}
    else if(d.state==='cancelled')text=tr("downloads.cancelled", "Отменено");
    else text=tr("downloads.unknown", "Неизвестный статус");
    if(!popup){const ms=stamp(d.at);if(ms&&!active)text+=' · '+new Date(ms).toLocaleTimeString(window.RootedI18n?.locale ?? 'ru-RU',{hour:'2-digit',minute:'2-digit'});if(active&&percent!==null)text=Math.floor(percent)+'% · '+text;const folder=folderOf(d.path);view.where.textContent=folder;view.where.title=d.path||'';view.where.hidden=!folder;}
    view.info.textContent=text;view.info.classList.toggle('bad',bad);
    view.row.classList.toggle('gone',gone);view.row.classList.toggle('active',active);
    view.openable=done&&!gone;view.row.classList.toggle('openable',view.openable);view.row.title=view.openable?tr("downloads.openFile", "Открыть файл"):'';
    view.progress.hidden=!active;view.progress.setAttribute('aria-label',tr("downloads.progress", "Прогресс: {file}", {file:d.name||tr("downloads.unnamed", "файл")}));
    if(percent===null)view.progress.removeAttribute('value');else view.progress.value=percent;
    fileIcon(view,d);
    const signature=d.state+'|'+gone+'|'+quiet+'|'+retry;if(view.state===d.state+'|'+gone+'|'+quiet+'|'+retry)return;view.state=signature;
    const controls=[];
    if(done&&!gone)controls.push(button(tr("downloads.open", "Открыть"),()=>command('openDownload',d.id),'button','open'),button(tr("downloads.folder", "Показать в папке"),()=>command('downloadShowInFolder',d.id),'button','folder'));
    if(retry)controls.push(button(tr("downloads.retry", "Повторить"),()=>command('downloadControl',d.id,{action:'retry'}),'button','resume'));
    if(quiet)controls.push(button(tr("downloads.cancel", "Отменить"),()=>command('downloadControl',d.id,{action:'cancel'}),'button','cancel'));
    else if(d.state==='progress'||d.state==='paused')controls.push(
      button(d.state==='paused'?tr("downloads.resume", "Продолжить"):tr("downloads.pause", "Пауза"),()=>command('downloadControl',d.id,{action:d.state==='paused'?'resume':'pause'}),'button',d.state==='paused'?'resume':'pause'),
      button(tr("downloads.cancel", "Отменить"),()=>command('downloadControl',d.id,{action:'cancel'}),'button','cancel'));
    if(!popup&&!gone&&(done||active))controls.push(button(tr("downloads.copy", "Копировать путь"),()=>command('downloadCopyPath',d.id),'button','copy'));
    if(!active)controls.push(button(tr("downloads.remove", "Убрать"),()=>remove(d.id),'button','remove'));
    view.actions.replaceChildren(...controls);
  }
  function updateRow(view,d){return updatePopupRow(view,d);}
  function render(){
    const all=[...records.values()].sort((a,b)=>b.id-a.id), q=popup?'':$('q').value.toLocaleLowerCase('ru-RU');
    let rows=all.filter(d=>(String(d.name||'')+' '+String(d.path||'')).toLocaleLowerCase('ru-RU').includes(q));
    // Never hide an active task behind 24 newer completed rows.
    if(popup)rows=[...rows.filter(d=>activeStates.has(d.state)),...rows.filter(d=>!activeStates.has(d.state)).slice(0,24)];
    else rows=[...rows.filter(d=>activeStates.has(d.state)),...rows.filter(d=>!activeStates.has(d.state))];
    const active=all.filter(d=>activeStates.has(d.state));
    const speed=active.reduce((n,d)=>n+(d.state==='progress'?Math.max(0,Number(d.speed)||0):0),0);
    const totals={shown:rows.length,active:active.length,speed:bytes(speed)};
    summary.textContent=popup
      ? tr("downloads.popupSummary", "Активно: {active} · Сеть загрузок: {speed}/с", totals)
      : tr("downloads.summary", "Показано: {shown} · Активно: {active} · Сеть загрузок: {speed}/с", totals);
    if(popup)summary.hidden=!active.length;
    const ids=new Set(rows.map(d=>d.id));
    for(const [id,v] of nodes)if(!ids.has(id)){v.row.remove();nodes.delete(id)}
    if(!rows.length){
      let empty=list.querySelector('[data-empty]');
      if(!empty){
        empty=document.createElement('p');empty.dataset.empty='true';empty.id=popup?'empty':'downloadsEmpty';
        list.replaceChildren(empty);
      }
      empty.textContent=q?tr("downloads.nothing", "Ничего не найдено"):tr("downloads.empty", "Загрузок пока нет");
      return;
    }
    list.querySelector('[data-empty]')?.remove();let cursor=list.firstElementChild;
    if(!popup)for(const h of list.querySelectorAll(':scope > .dl-day'))h.remove();
    cursor=list.firstElementChild;
    for(const d of rows){let view=nodes.get(d.id);if(!view){view=createRow(d.id);nodes.set(d.id,view)}updateRow(view,d);if(cursor!==view.row)list.insertBefore(view.row,cursor);cursor=view.row.nextElementSibling}
    if(!popup){
      // Day headers («Сегодня», «Вчера», дата); active downloads go first.
      let last=null;
      for(const d of rows){const label=activeStates.has(d.state)?tr("downloads.now", "Сейчас скачивается"):dayLabel(stamp(d.at));if(label===last)continue;last=label;const h=document.createElement('h3');h.className='dl-day';h.textContent=label;list.insertBefore(h,nodes.get(d.id).row);}
    }
  }
  async function refresh(){
    const serial=++request, startVersion=version;
    try{
      const d=await command('downloadsList');if(serial!==request)return;
      const next=new Map((Array.isArray(d.d)?d.d:[]).filter(valid).map(x=>{const row=normalize(x);if(activeStates.has(row.state))row.state='interrupted';return[row.id,row]}));
      for(const x of Array.isArray(d.live)?d.live:[])if(valid(x)){const row=normalize(x);next.set(row.id,{...next.get(row.id),...row})}
      // An older snapshot must not roll back progress received while it loaded.
      for(const [id,e] of events)if(e.version>startVersion){if(e.row)next.set(id,{...next.get(id),...e.row});else next.delete(id)}
      records=next;for(const [id,e]of events)if(e.version<=startVersion)events.delete(id);schedule();
    }catch(e){if(serial===request){summary.textContent=tr("downloads.refreshFailed", "Не удалось обновить загрузки: {error}", {error:e.message});R.toast(e.message)}}
  }
  addEventListener('rooted-native',event=>{
    const d=event.detail;if(d?.type!=='download')return;
    if(!Number.isInteger(Number(d.id))||Number(d.id)<=0||!d.state){refresh();return}
    const id=Number(d.id),row=normalize({...records.get(id),...d});if(!valid(row))return;
    records.set(id,row);events.set(id,{version:++version,row});schedule();
  });
  if(popup){
    $('all').onclick=()=>{R.send({cmd:'downloadsClose'});R.go('downloads')};
    $('close').onclick=()=>R.send({cmd:'downloadsClose'});
    addEventListener('keydown',e=>{if(e.key==='Escape')R.send({cmd:'downloadsClose'})});
  }else{
    R.sectionActive('downloads');list.className='download-list dl-page-list';$('q').oninput=schedule;
    const tools=document.createElement('div');tools.className='p7-toolbar dl-page-tools';
    const open=button('',()=>command('downloadsOpenFolder'),'button dl-tool');
    const clear=button('',async()=>{
      if(!await R.confirm({title:tr("downloads.clearTitle", "Очистить завершённые загрузки?"),text:tr("downloads.clearText", "Активные загрузки и файлы на диске останутся."),accept:tr("downloads.clear", "Очистить")}))return;
      await command('downloadsClear',0,{deleteFiles:false});await refresh();
    },'button dl-tool');
    const updateTools=()=>{
      open.textContent=tr("downloads.openFolder", "Открыть папку");
      clear.textContent=tr("downloads.clearCompleted", "Очистить завершённые");
    };
    updateTools();addEventListener('rooted-locale', updateTools);
    tools.append(open,clear);list.before(tools);
  }
  addEventListener('rooted-locale',()=>{
    for(const view of nodes.values())view.state=null;
    schedule();
  });
  // Repaint stalled rows without polling the native side.
  setInterval(()=>{for(const d of records.values())if(d.state==='progress'&&Number(d.updated)>0){schedule();break}},5000);
  refresh();
})();
