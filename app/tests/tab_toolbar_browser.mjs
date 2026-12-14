// Local chrome resources only. No network, real profiles or window-system IPC.
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
import {after, test} from 'node:test';
const {chromium} = await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const browser = await chromium.launch();
after(() => browser.close());
const files = new URL('../ui/',import.meta.url);
async function fixture(t, position, lang, query="") {
  const page = await browser.newPage({viewport:{width:1024,height:620}, reducedMotion:'reduce'});
  const errors = [];
  page.on('pageerror', e=>errors.push(e.message));
  t.after(async()=>{await page.close();assert.deepEqual(errors,[]);});
  await page.route('**/*', route=>{
    const url=new URL(route.request().url());
    if (url.origin!=='https://ui.test' || !/^\/(index\.html|app\.(js|css)|omnibox(-core)?\.js)$/.test(url.pathname)) return route.abort();
    return route.fulfill({path:fileURLToPath(new URL(url.pathname.slice(1),files))});
  });
  await page.addInitScript(({position,lang})=>{
    window.__ROOTED_LOCALE__=lang;
    window.badge={count:3,shields:true};
    window.calls=[];
    window.cefQuery=q=>{
      const d=JSON.parse(q.request);
      calls.push(d);
      const data={
        designGet:{api:'rooted.design/v1', revision:1, appearance:{theme:'light', accent:'lilac'}, layout:{tabsPosition:position}},
        settingsData:{theme:'light', locale:lang, motion:'none'},
        shieldsBadge:window.badge
      }[d.cmd]||{};
      queueMicrotask(()=>q.onSuccess?.(JSON.stringify(data)));
      return calls.length;
    };
    window.snapshot={type:'tabs',active:1,tabs:Array.from({length:30},(_,i)=>({
      id:i+1,title:i===0?'Настройки':'Tab '+(i+1),url:'https://tab'+i+'.invalid/',canBack:false,canForward:false,star:true
    })),bookmarks:[{t:'История',u:'https://example.invalid/'}],showBar:true};
    window.frame=()=>new Promise(done=>requestAnimationFrame(done));
    window.sendSnapshot=async()=>{
      __rootedEvent(JSON.stringify(snapshot));await frame();await frame();await frame();
    };
    window.changeLanguage=async locale=>{
      dispatchEvent(new CustomEvent('rooted-native',{detail:{type:'settingsChanged',locale}}));
      await frame();await frame();
    };
  },{position,lang});
  await page.goto('https://ui.test/index.html'+query);
  await page.evaluate(async()=>{await sendSnapshot();await frame();await frame();});
  return page;
}
for(const [position,lang] of [['left','ru-RU'],['top','en-US'],['right','en-US'],['bottom','ru-RU']]){
  test(position+': unchanged snapshots keep toolbar DOM, focus, scroll and current badge',async t=>{
    const p=await fixture(t,position,lang);
    const result=await p.evaluate(async()=>{
      const strip=document.querySelector('#tabs');
      const current=strip.querySelector('.tab .x');
      current.focus();
      strip.scrollTop=120;strip.scrollLeft=140;
      await frame();await frame();await frame();
      const x=strip.scrollLeft,y=strip.scrollTop;
      const roots=['back','forward','star','security-icon','shieldsbtn'].map(id=>document.getElementById(id));
      const writes=[];
      const observer=new MutationObserver(rows=>writes.push(...rows.map(r=>r.target.id+':'+(r.attributeName||r.type))));
      for(const root of roots)observer.observe(root,{childList:true,subtree:true,attributes:true});
      const lock=roots[3].firstElementChild,star=roots[2].firstElementChild;
      const start=calls.length;
      for(let i=0;i<4;i++)await sendSnapshot();
      observer.disconnect();
      return {position:document.documentElement.dataset.rootedTabs,focus:current===document.activeElement,
        x,y,scroll:[strip.scrollLeft,strip.scrollTop],writes,
        lock:lock===roots[3].firstElementChild,star:star===roots[2].firstElementChild,
        polls:calls.slice(start).filter(d=>d.cmd==='shieldsBadge').length};
    });
    assert.equal(result.position,position);
    assert.equal(result.focus,true);
    assert.ok(result.x > 0 || result.y > 0,'manual scroll should exercise overflow');
    assert.deepEqual(result.scroll,[result.x,result.y]);
    assert.ok(result.polls>=4,'do not skip native badge refresh');
    assert.deepEqual(result.writes,[]);
    assert.equal(result.star,true);
    assert.equal(result.lock,true);
  });
}

test('toolbar updates HTTPS, HTTP, internal, star, badge, focus and both live locales',async t=>{
  const p=await fixture(t,'left','en-US');
  const view=()=>p.evaluate(()=>{
    const $=id=>document.getElementById(id);
    return {
      secure:$('security-icon').classList.contains('secure'),
      insecure:$('security-icon').classList.contains('insecure'),
      hidden:$('security-icon').hidden,lock:$('security-icon').title,
      star:$('star').getAttribute('aria-pressed'),starHidden:$('star').hidden,starTitle:$('star').title,
      count:$('shieldsbtn').dataset.count,badge:$('shieldsbtn').getAttribute('aria-label'),
      disabled:$('shieldsbtn').classList.contains('off'),back:$('back').disabled,forward:$('forward').disabled,
      name:$('tabs').querySelector('.tab .title').textContent,bar:$('bookmarksbar').textContent,
      locale:RootedI18n.locale
    };
  });
  const first=await view();
  assert.ok(first.secure && first.back && first.forward && !first.hidden);
  assert.equal(first.star,'true');assert.equal(first.count,'3');
  await p.evaluate(()=>changeLanguage('ru-RU'));
  const ru=await view();
  for(const name of ['lock','starTitle','badge']) assert.match(ru[name],/[А-Яа-я]/);
  assert.equal(ru.name,'Настройки');assert.match(ru.bar,/История/);
  await p.evaluate(()=>changeLanguage('en-US'));
  assert.deepEqual(await view(),first);
  await p.evaluate(async()=>{
    Object.assign(snapshot.tabs[1],{url:'http://plain.invalid/',star:false,canBack:true,canForward:true});
    window.badge={count:100,shields:false,host:'plain.invalid'};
    snapshot.active=2;await sendSnapshot();
  });
  const plain=await view();
  assert.ok(plain.insecure&&!plain.hidden&&!plain.secure&&!plain.back&&!plain.forward);
  assert.equal(plain.star,'false');assert.equal(plain.count,'99+');assert.ok(plain.disabled);assert.equal(plain.badge,'Protection is off for plain.invalid');
  await p.evaluate(()=>changeLanguage('ru-RU'));
  assert.equal((await view()).badge,'Защита выключена для plain.invalid');
  await p.evaluate(()=>changeLanguage('en-US'));
  await p.evaluate(async()=>{
    snapshot.tabs[2].url='rooted://app/newtab.html';snapshot.active=3;await sendSnapshot();
  });
  const empty=await view();
  assert.ok(empty.hidden&&empty.starHidden&&!empty.disabled);assert.equal(empty.count,'');
  await p.evaluate(async()=>{snapshot.active=1;window.badge={count:3,shields:true};await sendSnapshot()});
  assert.deepEqual(await view(),first);
});

for (const position of ['left','right','top','bottom']) {
  test(position+': an ordinary tabs event reveals 1 → 30 → 1 without moving button focus',async t=>{
    const p=await fixture(t,position,'en-US');
    const states=await p.evaluate(async()=>{
      const strip=document.querySelector('#tabs'), focused=strip.querySelector('.tab .x');
      const vertical=['left','right'].includes(document.documentElement.dataset.rootedTabs);
      focused.focus();
      const states=[];
      for(const id of [1,30,1]){
        snapshot.active=id;
        await sendSnapshot();
        await frame();
        const active=strip.querySelector('.tab.active'), chip=active.getBoundingClientRect(), box=strip.getBoundingClientRect();
        states.push({id:+active.dataset.id,focus:document.activeElement===focused,
          start:vertical?chip.top-box.top:chip.left-box.left,
          end:vertical?box.bottom-chip.bottom:box.right-chip.right,
          offset:vertical?strip.scrollTop:strip.scrollLeft});
      }
      return states;
    });
    assert.deepEqual(states.map(s=>s.id),[1,30,1]);
    for(const s of states){
      assert.ok(s.start>=-1 && s.end>=-1,JSON.stringify(states));
      assert.ok(s.focus);
    }
    assert.ok(states[1].offset>0 && states[2].offset<states[1].offset);
  });
}

test('stale Shields replies cannot overwrite newer sites, internal pages or a returned tab',async t=>{
  const p=await fixture(t,'left','en-US');
  const output=await p.evaluate(async()=>{
    const base=window.cefQuery,queue=[];
    window.cefQuery=q=>{
      const d=JSON.parse(q.request);
      if(d.cmd!=='shieldsBadge')return base(q);
      queue.push({url:d.url,answer:obj=>q.onSuccess(JSON.stringify(obj))});
      return 1;
    };
    const badge=document.getElementById('shieldsbtn');
    const log=[];
    const observer=new MutationObserver(()=>log.push(badge.title));
    observer.observe(badge,{attributes:true,attributeFilter:['title']});
    const settle=async()=>{await frame();await frame()};
    const change=async id=>{snapshot.active=id;await sendSnapshot()};
    const first=snapshot.tabs[0],second=snapshot.tabs[1];
    await change(1);
    await change(2);
    await changeLanguage('ru-RU');
    queue.shift().answer({shields:false,host:'stale.invalid',count:95});
    await settle();
    const follow=queue.shift();
    if(!follow)return {log,missing:'new target not requested'};
    follow.answer({shields:false,host:'current.invalid',count:4});
    await settle();
    const fresh=badge.title, url=follow.url;
    await change(2);
    second.url='https://redirect.invalid/';
    await change(2);
    await changeLanguage('en-US');
    queue.shift().answer({shields:false,host:'stale.invalid'});
    await settle();
    const redirected=queue.shift();
    if(!redirected)return {log,missing:'new URL not requested'};
    redirected.answer({shields:true,blocked:8});
    await settle();
    const current=badge.title;
    await change(1);await change(2);await change(1);
    queue.shift().answer({shields:false,host:'stale.invalid'});
    await settle();
    const again=queue.shift();
    if(!again)return {log,missing:'returned target not requested'};
    again.answer({shields:true,blocked:5});
    await settle();
    await change(1);
    first.url='rooted://app/newtab.html';
    await change(1);
    queue.shift().answer({shields:false,host:'stale.invalid'});
    await settle();
    observer.disconnect();
    return {log,url,fresh,redirect:redirected.url,current,again:again.url,
      idle:badge.title,count:badge.dataset.count,remaining:queue.length};
  });
  assert.equal(output.missing,undefined);
  assert.equal(output.url,'https://tab1.invalid/');
  assert.match(output.fresh,/[а-яА-Я].*current\.invalid/);
  assert.equal(output.redirect,'https://redirect.invalid/');
  assert.match(output.current,/Blocked on this site: 8/);
  assert.equal(output.again,'https://tab0.invalid/');
  assert.doesNotMatch(output.log.join(' '),/stale\.invalid/);
  assert.equal(output.count,'');assert.equal(output.remaining,0);
});

test('right click targets the intended chip without changing selected tab or typed input',async t=>{
  const p=await fixture(t,'left','en-US');
  const result=await p.evaluate(async()=>{
    const input=document.querySelector('#omnibox');
    input.focus();input.value='Draft & Настройки';
    input.dispatchEvent(new InputEvent('input',{bubbles:true,data:'и'}));
    const chip=document.querySelector('#tabs [data-id="4"]');
    chip.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true,button:2}));
    await sendSnapshot();
    return {id:calls.filter(c=>c.cmd==='tabContextTarget').at(-1)?.id,
      selected:document.querySelector('#tabs .active').dataset.id,
      text:input.value,focused:document.activeElement===input};
  });
  assert.deepEqual(result,{id:4,selected:'1',text:'Draft & Настройки',focused:true});
});

for (const position of ['left', 'right']) {
  test(position+': side captions, private state and focused bookmark follow EN→RU→EN',async t=>{
    const p=await fixture(t, position,'en-US','?private=1');
    await p.evaluate(()=>{
      __rootedEvent({type:'winstate',maximized:true});
      dispatchEvent(new CustomEvent('rooted-native',{detail:{type:'aiUnread',count:3}}));
      window.control=document.querySelector('.bm-x');
      control.focus();
    });
    const states=[];
    for(const locale of ['en-US','ru-RU','en-US']){
      const snapshot=await p.evaluate(async locale=>{
        await changeLanguage(locale);
        const $=id=>document.getElementById(id);
        const caption=(id,pseudo)=>getComputedStyle($(id),pseudo).content;
        const box=id=>{const b=$(id).getBoundingClientRect();return [b.x,b.y,b.width,b.height]};
        return {
          tabs:caption('tabswrap','::before'),button:caption('newtab','::after'),
          aria:$('newtab').getAttribute('aria-label'),list:$('tabs').getAttribute('aria-label'),
          arrows:[...document.querySelectorAll('.tabs-scroll')].map(b=>b.getAttribute('aria-label')),
          max:$('maxbtn').title,ai:$('aibtn').getAttribute('aria-label'),
          private:$('private-badge').querySelector('span').textContent,
          focus:document.activeElement===control,label:control.getAttribute('aria-label'),
          geometry:[box('tabswrap'),box('newtab'),box('tabs')],
          overflow:$('newtab').scrollWidth-$('newtab').clientWidth
        };
      },locale);
      states.push(snapshot);
      const en=locale==='en-US';
      assert.equal(snapshot.tabs,en?'"Tabs"':'"Вкладки"');
      assert.equal(snapshot.button,en?'"New tab"':'"Новая вкладка"');
      assert.equal(snapshot.aria,en?'New tab (Ctrl+T)':'Новая вкладка (Ctrl+T)');
      assert.equal(snapshot.list,en?'Open tabs':'Открытые вкладки');
      for(const name of [snapshot.max,snapshot.ai,snapshot.private,...snapshot.arrows]){
        assert.match(name,en?/[A-Za-z]/:/[А-Яа-я]/);
      }
      assert.ok(snapshot.focus);
      assert.equal(snapshot.label,en?'Remove bookmark: История':'Удалить закладку: История');
      assert.ok(snapshot.geometry.every(([, , w,h])=>w>0&&h>0));
      assert.ok(snapshot.overflow<=1);
    }
    assert.deepEqual(states[0].geometry,states[1].geometry);
    assert.deepEqual(states[0],states[2]);
  });
}

test('pending reveal ignores stale chips, then reveals the new one and respects manual scroll', async t=>{
  const p=await fixture(t,'top','en-US');
  const states=await p.evaluate(async()=>{
    const strip=document.getElementById('tabs');
    const sample=()=>{
      const active=strip.querySelector('.tab.active'),chip=active.getBoundingClientRect(),box=strip.getBoundingClientRect();
      return {id:Number(active.dataset.id),x:strip.scrollLeft,visible:chip.left>=box.left-1 && chip.right<=box.right+1};
    };
    const select=async id=>{
      snapshot.active=id;
      __rootedEvent(JSON.stringify(snapshot));
      await frame(); // render chips; a reveal may still be queued for the next frame
    };
    await select(30);
    strip.scrollLeft=80;
    const pending=sample();
    snapshot.tabs.splice(1,2,snapshot.tabs[2],snapshot.tabs[1]);
    await select(1);
    const before=sample();
    await frame();
    const after=sample();
    strip.scrollLeft=80;
    await sendSnapshot();
    return {pending,before,after,manual:sample()};
  });
  assert.deepEqual(states.pending,{id:30,x:80,visible:false});
  assert.deepEqual(states.before,{id:1,x:80,visible:false});
  assert.equal(states.after.id,1);
  assert.ok(states.after.visible && states.after.x<80,JSON.stringify(states));
  assert.deepEqual(states.manual,{id:1,x:80,visible:false});
});
