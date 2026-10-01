/* Shared live view for the downloads page and popup. No polling of downloadsList. */
(() => {
  'use strict';
  const R=window.RootedUI, $=id=>document.getElementById(id);
  const popup=document.body.dataset.page==='downloadsPopup';
  if (!popup && document.body.dataset.page!=='downloads') return;
  const list=$(popup?'items':'list'), summary=$(popup?'summary':'listCount');
  const activeStates=new Set(['start','progress','paused']);
  const labels={completed:'Готово',complete:'Готово',start:'Подготовка',progress:'Скачивается',paused:'На паузе',cancelled:'Отменено',interrupted:'Прервано'};
  let records=new Map(), nodes=new Map(), events=new Map(), version=0, request=0, frame=0;
  const bytes=value=>{const n=Math.max(0,Number(value)||0);return n>=2**30?(n/2**30).toFixed(1)+' ГБ':n>=2**20?(n/2**20).toFixed(1)+' МБ':n>=1024?(n/1024).toFixed(1)+' КБ':Math.round(n)+' Б'};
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
  const icons=new Map();
  async function fileIcon(view,d){
    // Real Windows file-type icon (SHGetFileInfo), cached per extension/file.
    const ext=(String(d.name||d.path||'').match(/\.[^.\\/]{1,15}$/)?.[0]||'').toLowerCase(),key=['.exe','.ico','.lnk'].includes(ext)?'id:'+d.id:ext||'none';
    if(view.iconKey===key)return;view.iconKey=key;
    let uri=icons.get(key);
    if(uri===undefined){try{uri=(await command('downloadIcon',d.id,{name:d.name||''})).icon||'';}catch{uri='';}icons.set(key,uri);}
    if(view.iconKey!==key)return;
    if(uri){const img=document.createElement('img');img.alt='';img.src=uri;view.icon.replaceChildren(img);}
  }
  function button(label,run,kind='button',iconName=''){
    const b=document.createElement('button');b.type='button';b.className=kind;
    if(iconName){b.className='act';b.innerHTML=svg(iconName);b.setAttribute('aria-label',label);b.title=label;}else b.textContent=label;
    b.onclick=async()=>{if(b.disabled)return;b.disabled=true;try{await run()}catch(e){R.toast(e.message)}finally{if(b.isConnected)b.disabled=false}};
    return b;
  }
  async function command(cmd,id,extra={}){return R.json({cmd,...(id?{id}:{}),...extra})}
  async function remove(id){
    const result=await command('downloadRemove',id,{deleteFile:false});
    if(result.removed===false)throw new Error('Активную загрузку нельзя убрать. Сначала отмените её.');
    records.delete(id);events.set(id,{version:++version,row:null});schedule();
  }
  function createRow(id){
    const row=document.createElement(popup?'article':'div');row.className=popup?'item':'download-item';row.dataset.downloadId=String(id);
    const icon=document.createElement('div');icon.className=popup?'file':'file-icon';icon.innerHTML=R.icon('file');
    if(popup){
      const copy=document.createElement('div');copy.className='copy';
      const name=document.createElement('div');name.className='name';
      const info=document.createElement('div');info.className='info';
      const progress=document.createElement('progress');progress.className='download-progress';progress.max=100;
      const actions=document.createElement('div');actions.className='actions';
      copy.append(name,info,progress);row.append(icon,copy,actions);
      const view={row,icon,name,info,progress,actions,state:null};
      row.addEventListener('click',e=>{const d=records.get(id);if(e.target.closest('button')||!d||!view.openable)return;command('openDownload',id).catch(x=>R.toast(x.message));});
      return view;
    }
    const copy=document.createElement('div');copy.className=popup?'copy':'row-copy';
    const name=document.createElement('div');name.className=popup?'name':'row-title';
    const info=document.createElement('div');info.className=popup?'info':'row-subtitle';
    const progress=document.createElement('progress');progress.className='download-progress';progress.max=100;
    const actions=document.createElement('div');actions.className=popup?'actions':'download-actions';
    copy.append(name,info,progress,actions);row.append(icon,copy);
    return {row,name,info,progress,actions,state:null};
  }
  function updatePopupRow(view,d){
    const active=activeStates.has(d.state),done=d.state==='completed'||d.state==='complete',gone=done&&d.exists===false;
    const total=Math.max(0,Number(d.total)||0),received=Math.max(0,Number(d.received)||0),speed=d.state==='progress'?Math.max(0,Number(d.speed)||0):0;
    const percent=total>0?Math.min(100,Math.max(0,Number.isFinite(Number(d.percent))&&Number(d.percent)>=0?Number(d.percent):received/total*100)):null;
    view.name.textContent=d.name||'Файл';view.name.title=d.path||d.name||'';
    let text,bad=false;
    if(gone)text='Удалено';
    else if(done)text=bytes(total||received);
    else if(d.state==='progress'){text=bytes(received)+(total>0?' из '+bytes(total):'')+' · '+bytes(speed)+'/с';if(Number(d.remaining)>0&&Number.isFinite(Number(d.remaining)))text+=' · осталось '+Math.ceil(d.remaining)+' с';}
    else if(d.state==='paused')text='На паузе · '+bytes(received)+(total>0?' из '+bytes(total):'');
    else if(d.state==='start')text='Подготовка…';
    else if(d.state==='interrupted'){text='Прервано · не удалось скачать файл';bad=true;}
    else if(d.state==='cancelled')text='Отменено';
    else text=labels[d.state]||'Неизвестный статус';
    view.info.textContent=text;view.info.classList.toggle('bad',bad);
    view.row.classList.toggle('gone',gone);view.row.classList.toggle('active',active);
    view.openable=done&&!gone;view.row.classList.toggle('openable',view.openable);view.row.title=view.openable?'Открыть файл':'';
    view.progress.hidden=!active;view.progress.setAttribute('aria-label','Прогресс: '+(d.name||'файл'));
    if(percent===null)view.progress.removeAttribute('value');else view.progress.value=percent;
    fileIcon(view,d);
    const signature=d.state+'|'+gone;if(view.state===signature)return;view.state=signature;
    const controls=[];
    if(done&&!gone)controls.push(button('Открыть',()=>command('openDownload',d.id),'button','open'),button('Показать в папке',()=>command('downloadShowInFolder',d.id),'button','folder'));
    if(d.state==='progress'||d.state==='paused')controls.push(
      button(d.state==='paused'?'Продолжить':'Пауза',()=>command('downloadControl',d.id,{action:d.state==='paused'?'resume':'pause'}),'button',d.state==='paused'?'resume':'pause'),
      button('Отменить',()=>command('downloadControl',d.id,{action:'cancel'}),'button','cancel'));
    if(!active)controls.push(button('Убрать',()=>remove(d.id),'button','remove'));
    view.actions.replaceChildren(...controls);
  }
  function updateRow(view,d){
    if(popup)return updatePopupRow(view,d);
    const active=activeStates.has(d.state), speed=d.state==='progress'?Math.max(0,Number(d.speed)||0):0;
    const total=Math.max(0,Number(d.total)||0), received=Math.max(0,Number(d.received)||0);
    const percent=total>0?Math.min(100,Math.max(0,Number.isFinite(Number(d.percent))&&Number(d.percent)>=0?Number(d.percent):received/total*100)):null;
    view.name.textContent=d.name||'Файл';view.name.title=d.path||d.name||'';
    let text=labels[d.state]||'Неизвестный статус';
    if(active)text+=' · '+(percent===null?'Размер неизвестен':Math.floor(percent)+'%');
    text+=' · '+bytes(received)+(total>0?' / '+bytes(total):'');
    if(d.state==='progress')text+=' · '+bytes(speed)+'/с';
    if(d.state==='progress' && Number(d.remaining)>0 && Number.isFinite(Number(d.remaining)))text+=' · осталось '+Math.ceil(d.remaining)+' с';
    view.info.textContent=text+(!popup&&d.path?' · '+d.path:'');
    view.progress.hidden=!active;view.progress.setAttribute('aria-label','Прогресс: '+(d.name||'файл'));
    if(percent===null)view.progress.removeAttribute('value');else view.progress.value=percent;
    // Keep the same row AND the same buttons while progress changes. A native
    // update between pointer-down/up must not eat a click or lose keyboard focus.
    if(view.state===d.state)return;
    view.state=d.state;const controls=[];
    if(d.state==='completed'||d.state==='complete')controls.push(
      button('Открыть',()=>command('openDownload',d.id)),
      button('Копировать путь',()=>command('downloadCopyPath',d.id)));
    if(d.state==='progress'||d.state==='paused')controls.push(
      button(d.state==='paused'?'Продолжить':'Пауза',()=>command('downloadControl',d.id,{action:d.state==='paused'?'resume':'pause'})),
      button('Отменить',()=>command('downloadControl',d.id,{action:'cancel'})));
    if(!active)controls.push(button('Убрать',()=>remove(d.id),'quiet-button'));
    view.actions.replaceChildren(...controls);
  }
  function render(){
    const all=[...records.values()].sort((a,b)=>b.id-a.id), q=popup?'':$('q').value.toLocaleLowerCase('ru-RU');
    let rows=all.filter(d=>(String(d.name||'')+' '+String(d.path||'')).toLocaleLowerCase('ru-RU').includes(q));
    // Never hide an active task behind 24 newer completed rows.
    if(popup)rows=[...rows.filter(d=>activeStates.has(d.state)),...rows.filter(d=>!activeStates.has(d.state)).slice(0,24)];
    const active=all.filter(d=>activeStates.has(d.state));
    const speed=active.reduce((n,d)=>n+(d.state==='progress'?Math.max(0,Number(d.speed)||0):0),0);
    summary.textContent=(popup?'':`Показано: ${rows.length} · `)+`Активно: ${active.length} · Сеть загрузок: ${bytes(speed)}/с`;
    if(popup)summary.hidden=!active.length;
    const ids=new Set(rows.map(d=>d.id));
    for(const [id,v] of nodes)if(!ids.has(id)){v.row.remove();nodes.delete(id)}
    if(!rows.length){if(!list.querySelector('[data-empty]')){list.replaceChildren();const p=document.createElement('p');p.dataset.empty='true';p.id=popup?'empty':'downloadsEmpty';p.textContent=q?'Ничего не найдено':'Загрузок пока нет';list.append(p)}return}
    list.querySelector('[data-empty]')?.remove();let cursor=list.firstElementChild;
    for(const d of rows){let view=nodes.get(d.id);if(!view){view=createRow(d.id);nodes.set(d.id,view)}updateRow(view,d);if(cursor!==view.row)list.insertBefore(view.row,cursor);cursor=view.row.nextElementSibling}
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
    }catch(e){if(serial===request){summary.textContent='Не удалось обновить загрузки: '+e.message;R.toast(e.message)}}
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
    R.sectionActive('downloads');list.className='download-list';$('q').oninput=schedule;
    const tools=document.createElement('div');tools.className='p7-toolbar';
    tools.append(button('Открыть папку',()=>command('downloadsOpenFolder')),button('Очистить завершённые',async()=>{
      if(!await R.confirm({title:'Очистить завершённые загрузки?',text:'Активные загрузки и файлы на диске останутся.',accept:'Очистить'}))return;
      await command('downloadsClear',0,{deleteFiles:false});await refresh();
    }));list.before(tools);
  }
  refresh();
})();
