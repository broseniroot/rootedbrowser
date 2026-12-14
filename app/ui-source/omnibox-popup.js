(() => {
  'use strict';
  const R=window.RootedUI,card=document.getElementById('suggestion-card'),list=document.getElementById('suggestions'),status=document.getElementById('suggestion-status');
  const getKinds=()=>({search:['search',(globalThis.RootedI18n?.t('omnibox.search') ?? "Поиск")],url:['globe',(globalThis.RootedI18n?.t('omnibox.address') ?? "Адрес")],history:['history',(globalThis.RootedI18n?.t('omnibox.history') ?? "История")],bookmark:['bookmark',(globalThis.RootedI18n?.t('omnibox.bookmark') ?? "Закладка")],tab:['window',(globalThis.RootedI18n?.t('omnibox.tab') ?? "Вкладка")],suggestion:['search',(globalThis.RootedI18n?.t('omnibox.search') ?? "Поиск")],ai:['',globalThis.RootedI18n?.t("omnibox.ai") ?? "ИИ"]});
  let kinds = getKinds();
  addEventListener("rooted-locale", () => {
    kinds = getKinds();
    for (const row of list.children) {
      const label = row.querySelector(".suggestion-kind");
      if (label) label.textContent = (kinds[row.dataset.kind] || kinds.history)[1];
    }
  });
  let model=null,signature='',frame=0,pressed=-1,folded=true,openTimer=0,statusText='';
  let lastFrame=null,localChoice=false;
  // Older models lack a cursor stamp. Bound their outstanding echoes by row count.
  const legacyHovers=new Set();
  function motion(){
    const d=window.RootedDesign?.get?.()||{},scope=d.scopes?.chrome||{};
    const m={...d.motion,...scope.motion},elements={...d.elements,...scope.elements};
    const reduced=m.reducedMotion==='reduce'||(m.reducedMotion!=='allow'&&matchMedia('(prefers-reduced-motion: reduce)').matches);
    const disabled=m.enabled===false||reduced||elements['chrome.omnibox.suggestions']?.motion==='none';
    const css=getComputedStyle(card),duration=disabled?0:parseFloat(css.getPropertyValue('--rooted-motion-duration'));
    return {duration:Number.isFinite(duration)?Math.min(1500,Math.max(0,duration)):180,radius:parseFloat(css.borderTopLeftRadius)||0};
  }
  function fold(duration){
    // Native уже начал смыкать окно: гасим содержимое за тот же интервал,
    // чтобы потеря фокуса читалась одним сворачиванием, а не обрывом.
    const ms=Math.min(1500,Math.max(0,Number(duration)||0));
    if(!model)return;
    folded=true;clearTimeout(openTimer);card.classList.remove('opening');
    if(!ms)return;
    card.style.setProperty('--rooted-fold-duration',ms+'ms');card.classList.add('folding');
  }
  function measure(){
    frame=0;if(!model||folded||getComputedStyle(document.documentElement).visibility==='hidden')return;
    R.json({cmd:'omniboxMeasure',model:model.model,height:Math.ceil(card.getBoundingClientRect().height),...motion()}).catch(()=>{});
  }
  function scheduleMeasure(){if(!frame)frame=requestAnimationFrame(measure);}
  // 8.9.10.11: on a fresh open the native window only starts unfolding after
  // omniboxMeasure. Waiting one more frame lets Chromium paint the new rows
  // first, so the card never grows over stale or empty pixels.
  function schedulePaintedMeasure(){cancelAnimationFrame(frame);frame=requestAnimationFrame(()=>{frame=requestAnimationFrame(measure);});}
  function textWithMatch(target,value,query){
    const text=String(value||''),q=String(query||'').trim().toLocaleLowerCase(),at=q?text.toLocaleLowerCase().indexOf(q):-1;
    if(at<0){target.textContent=text;return;}
    target.append(document.createTextNode(text.slice(0,at)));const mark=document.createElement('mark');mark.textContent=text.slice(at,at+q.length);target.append(mark,document.createTextNode(text.slice(at+q.length)));
  }
  function select(index){[...list.children].forEach((el,j)=>{const on=String(j===index);if(el.getAttribute('aria-selected')!==on)el.setAttribute('aria-selected',on);});}
  function choose(index,event){if(!model)return;event.preventDefault();R.json({cmd:'omniboxChoose',model:model.model,index,newTab:event.ctrlKey||event.metaKey||event.button===1}).catch(()=>{});}
  function render(data){
    const stamp=data.cursor;
    if(stamp&&lastFrame){
      if(stamp.owner<lastFrame.owner)return;
      if(stamp.owner===lastFrame.owner&&(stamp.frame<=lastFrame.frame||(folded&&data.model===lastFrame.model)))return;
    }
    if(stamp)lastFrame={owner:stamp.owner,frame:stamp.frame,model:data.model};
    // Первый кадр после сворачивания — раскрытие: строки заезжают каскадом.
    // Пока карточка открыта, перерисовки по вводу идут без повторной анимации.
    const reopening=folded;folded=false;
    card.classList.remove('folding');card.style.removeProperty('--rooted-fold-duration');
    const next=JSON.stringify([data.rows,data.query]),rowsChanged=next!==signature||reopening;
    const sameList=!rowsChanged&&data.model===model?.model&&stamp?.owner===model.cursor?.owner;
    // A hover echo (also a coalesced one) never owns the pointer. Only a new
    // keyboard selection may move it and scroll this same set of suggestions.
    const keep=sameList&&localChoice&&(stamp?stamp.key===model.cursor.key:legacyHovers.delete(data.selected));
    if(!keep){localChoice=false;legacyHovers.clear();}
    if(!sameList)pressed=-1;
    model={...data,selected:keep?model.selected:data.selected};
    if(next!==signature){
      signature=next;list.replaceChildren();
      (data.rows||[]).forEach((row,i)=>{
        const el=document.createElement('div');el.className='suggestion-row';el.dataset.kind=row.kind;el.setAttribute('role','option');el.id='visual-option-'+i;el.style.setProperty('--row',String(i));
        const icon=document.createElement('span');icon.className='suggestion-icon';icon.setAttribute('aria-hidden','true');
        const [name,label]=kinds[row.kind]||kinds.history;if(row.kind==='ai')icon.textContent='AI';else icon.innerHTML=R.icon(name);
        const copy=document.createElement('span');copy.className='suggestion-copy';const title=document.createElement('span');title.className='suggestion-title';textWithMatch(title,row.title,data.query);
        const detail=document.createElement('span');detail.className='suggestion-detail';detail.textContent=row.detail||'';copy.append(title,detail);
        const type=document.createElement('span');type.className='suggestion-kind';type.textContent=label;el.append(icon,copy,type);
        // Pressing this window takes native focus, which hides the popup before
        // a click can be delivered: commit on press and ignore the later click.
        el.addEventListener('pointerdown',event=>{if(event.button!==0&&event.button!==1){event.preventDefault();return;}pressed=i;choose(i,event);});
        el.addEventListener('click',event=>{if(pressed===i){pressed=-1;event.preventDefault();return;}choose(i,event);});
        el.addEventListener('auxclick',event=>{if(event.button!==1)return;if(pressed===i){pressed=-1;event.preventDefault();return;}choose(i,event);});
        // 8.9.10.18 (owner: «наводка отстаёт от курсора на полсекунды-секунду»): every
        // pointermove sent omniboxHover until the round trip through the toolbar page
        // came back, so a moving mouse queued dozens of requests (each answered by a
        // full model + re-measure). Now: the row lights up here at once, one request
        // per row change, and a selection-only model does not re-measure the card.
        el.addEventListener('pointermove',()=>{
          // The visible choice is the dedupe key. An arrow can change it
          // without the pointer leaving this row.
          if(!model||folded||model.selected===i)return;
          localChoice=true;
          if(!model.cursor)legacyHovers.add(i);
          model.selected=i;select(i);
          R.json({cmd:'omniboxHover',model:model.model,index:i}).catch(()=>{});
        });
        list.append(el);
      });
    }
    if(!keep){
      select(model.selected);
      const selected=list.children[model.selected];
      if(selected){
        const top=selected.offsetTop-list.offsetTop,bottom=top+selected.offsetHeight;
        if(top<list.scrollTop)list.scrollTop=top;
        else if(bottom>list.scrollTop+list.clientHeight)list.scrollTop=bottom-list.clientHeight;
      }
    }
    if(reopening){
      card.classList.remove('opening');void card.offsetWidth;card.classList.add('opening');
      clearTimeout(openTimer);openTimer=setTimeout(()=>card.classList.remove('opening'),700);
    }
    const nextStatus=data.status==='loading'?(globalThis.RootedI18n?.t('omnibox.loadingSearchSuggestions') ?? "Поисковые подсказки…"):data.status==='unavailable'?(globalThis.RootedI18n?.t('omnibox.searchEngineUnavailableLocalResults') ?? "Поисковик не ответил · локальные результаты"):data.status==='unsupported'?(globalThis.RootedI18n?.t('omnibox.localSuggestionsForThisSearchEngine') ?? "Для этого поисковика — локальные подсказки"):data.online?(globalThis.RootedI18n?.t('omnibox.historyBookmarksAndSearch') ?? "История, закладки и поиск"):(globalThis.RootedI18n?.t('omnibox.localResultsOnlineSuggestionsOff') ?? "Локально · сетевые подсказки выключены");
    const statusChanged=nextStatus!==statusText;statusText=nextStatus;if(statusChanged)status.textContent=nextStatus;
    if(reopening)schedulePaintedMeasure();else if(rowsChanged||statusChanged)scheduleMeasure();
  }
  addEventListener('rooted-native',({detail})=>{
    if(detail?.type==='omniboxModel')render(detail);
    else if(detail?.type==='omniboxClosing')fold(detail.duration);
    else if(detail?.type==='omniboxHidden'){folded=true;model=null;signature='';pressed=-1;localChoice=false;legacyHovers.clear();statusText='';clearTimeout(openTimer);card.classList.remove('folding','opening');card.style.removeProperty('--rooted-fold-duration');list.replaceChildren();}
    else if(detail?.type==='settingsChanged')scheduleMeasure();
  });
  addEventListener('rooted-design',scheduleMeasure);addEventListener('resize',scheduleMeasure);
  matchMedia('(prefers-reduced-motion: reduce)').addEventListener('change',scheduleMeasure);
  new ResizeObserver(scheduleMeasure).observe(card);document.fonts?.ready.then(scheduleMeasure);
  R.json({cmd:'omniboxReady'}).catch(()=>{});
})();
