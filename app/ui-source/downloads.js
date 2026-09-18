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
  function button(label,run,kind='button'){
    const b=document.createElement('button');b.type='button';b.className=kind;b.textContent=label;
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
    const copy=document.createElement('div');copy.className=popup?'copy':'row-copy';
    const name=document.createElement('div');name.className=popup?'name':'row-title';
    const info=document.createElement('div');info.className=popup?'info':'row-subtitle';
    const progress=document.createElement('progress');progress.className='download-progress';progress.max=100;
    const actions=document.createElement('div');actions.className=popup?'actions':'download-actions';
    copy.append(name,info,progress,actions);row.append(icon,copy);
    return {row,name,info,progress,actions,state:null};
  }
  function updateRow(view,d){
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
    $('folder').onclick=()=>command('downloadsOpenFolder').catch(e=>R.toast(e.message));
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
