// Generated file:// preview, built-in local demo, no user profile or model.
import assert from 'node:assert/strict';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE||'playwright');
const browser=await chromium.launch({headless:true});
try {
  const p=await browser.newPage({viewport:{width:360,height:600},reducedMotion:'reduce',offline:true});
  const errors=[];
  p.on('pageerror',e=>errors.push(e.message));
  await p.route(/^https?:/,r=>{errors.push('unexpected network request');return r.abort()});
  p.setDefaultTimeout(6000);
  await p.goto(new URL('../preview.html?page=newtab',import.meta.url).href,{timeout:18000});
  const frame=p.frameLocator('#aiFrame'), $=s=>frame.locator(s), body=$('body');
  const navigation=$('.vw-drawers button').first(), history=$('.vw-drawers button').last();
  const dialog=$('.vw-drawer[open]'), prompt=$('#prompt'), access=$('#mode+.rooted-select-trigger');
  const active=n=>n.evaluate(el=>el===document.activeElement);
  const set=(k,v)=>p.evaluate(([k,v])=>RootedPreview.request({cmd:'setSetting',k,v}),[k,v]);
  const style=async value=>{await set('aiChatStyle',value);await body.evaluate(()=>RootedUI.refreshPreferences())};
  const resize=async width=>{
    await p.setViewportSize({width,height:600});
    await body.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))));
  };
  await body.waitFor();
  await p.evaluate(()=>{
    RootedPreview.aiDemo='dialog';
    const demo=RootedPreview.aiRequest;
    window.writes=[];
    RootedPreview.aiRequest=async q=>{
      const result=await demo(q);
      if(['aiChatPut','aiChatDraft','aiRequest','aiChatDelete','aiChatRename'].includes(q.cmd))
        writes.push([q.cmd,q.id,q.revision,q.draft??null]);
      if(q.cmd==='aiChatGet')result.document.messages=[
        {role:'user',text:'Local sample'},
        {role:'assistant',text:'Текст ответа сохраняется без изменений.'}
      ];
      return result;
    };
  });
  await style('studio');
  await history.click();
  assert.deepEqual(await p.evaluate(()=>writes),[]);
  await dialog.locator('.studio-chat').first().click();
  await $('#conversation .message').first().waitFor();
  // The existing chat restore path schedules a write through showAttachments()
  // before any user input. Keep it distinct from the draft and UI-only actions.
  await p.waitForFunction(()=>writes.length>0);
  const restored=await p.evaluate(()=>writes);
  assert.deepEqual(restored,[['aiChatPut','demo-dialog',1,null]]);
  const draft='Draft № 17 / Черновик';
  await prompt.fill(draft);
  await p.waitForFunction(()=>writes.length>1);
  const afterInput=await p.evaluate(()=>writes);
  assert.deepEqual(afterInput,[...restored,['aiChatDraft','demo-dialog',2,draft]]);
  await body.evaluate(()=>{
    window.sameControls=['prompt','mode','studioNew','attachMenuToggle','configOpen','studioChats']
      .map(id=>document.getElementById(id));
  });
  for(const locale of ['en-US','ru-RU']){
    const ru=locale==='ru-RU';
    await set('locale',locale);
    await history.press('Enter');
    await dialog.waitFor();
    assert.equal(await dialog.getAttribute('aria-label'),ru?'Диалоги':'Chats');
    assert.equal(await dialog.locator('#studioNew svg').count(),1);
    assert.equal(await dialog.locator('.studio-chat').count(),5);
    for(const key of ['Tab','Shift+Tab','Shift+Tab','Tab']){
      await p.keyboard.press(key);
      assert.ok(await dialog.evaluate(n=>n.contains(document.activeElement)));
    }
    await set('locale',ru?'en-US':'ru-RU');
    assert.equal(await dialog.getAttribute('aria-label'),ru?'Chats':'Диалоги');
    assert.equal(await dialog.locator('#studioNew').innerText(),ru?'New':'Новый');
    await p.keyboard.press('Escape');
    await dialog.waitFor({state:'detached'});
    assert.ok(await active(history));
    await set('locale',locale);
    await navigation.click();
    assert.equal(await dialog.getAttribute('aria-label'),ru?'Меню':'Menu');
    await dialog.locator('#agentOptions').click();
    await $('#agentSettings[open]').waitFor();
    assert.equal(await dialog.count(),0);
    await $('#agentSettingsClose').click();
    await navigation.click();
    await dialog.locator('.vw-drawer-close').click();
    assert.ok(await active(navigation));
    assert.equal(await $('#attachMenuToggle svg').count(),1);
    await $('#attachMenuToggle').click();
    await $('#attachImage').click({trial:true});
    await $('#attachMenuToggle').click();
    for(const width of [360,460,530,760]){
      await resize(width);
      const geometry=await body.evaluate(()=>{
        const rect=s=>document.querySelector(s).getBoundingClientRect();
        const read=rect('#conversation'),input=rect('#prompt'),mode=rect('#mode+.rooted-select-trigger');
        return {read:read.height,input:input.height,clear:read.bottom<=input.top&&mode.right<=innerWidth&&mode.bottom<=innerHeight};
      });
      console.log(locale,width,JSON.stringify(geometry));
      assert.ok(geometry.read>=150 && geometry.input>=32 && geometry.clear);
      await access.click();
      const pop=$('.rooted-select-pop.open');
      await pop.waitFor();
      assert.ok(await pop.evaluate(n=>{
        const r=n.getBoundingClientRect();
        return r.x>=0 && r.right<=innerWidth && r.y>=0 && r.bottom<=innerHeight;
      }));
      await p.keyboard.press('Escape');
      assert.ok(await active(access));
      assert.equal(await prompt.inputValue(),draft);
    }
    for(const width of [761,800]){
      await history.click();
      await dialog.waitFor();
      await resize(width);
      assert.equal(await $('.vw-drawer').count(),0);
      assert.ok(await active($('#studioNew')));
      assert.equal(await $('.vw-drawers').count(),0);
      assert.equal(await $('#studioNew svg').count(),0);
      assert.equal(await $('#attachMenuToggle').textContent(),'＋');
      await $('.vw-split>.vw-right .studio-chat').first().waitFor();
      await resize(530);
      assert.equal(await $('.vw-drawers button').count(),2);
      assert.ok(await active(history));
      assert.equal(await $('.vw-drawer').count(),2);
      assert.equal(await $('#studioNew svg').count(),1);
      assert.equal(await prompt.inputValue(),draft);
    }
    await resize(360);
  }
  // A preview tab switches content, not the AI frame or its conversation.
  await history.click();
  const prev=await p.evaluate(()=>RootedPreview.getState().active);
  await p.evaluate(()=>RootedPreview.request({cmd:'newTab',url:'rooted://app/newtab.html'}));
  assert.notEqual(await p.evaluate(()=>RootedPreview.getState().active),prev);
  assert.equal(await dialog.count(),1);
  await p.evaluate(id=>RootedPreview.request({cmd:'activateTab',id}),prev);
  await p.keyboard.press('Escape');
  await dialog.waitFor({state:'detached'});
  await navigation.click();
  await body.evaluate(()=>dispatchEvent(new CustomEvent('rooted-native',{detail:{type:'panelMotion',show:false,active:false}})));
  assert.equal(await dialog.count(),0);
  await history.click();
  await style('base');
  assert.equal(await $('.vw-drawer').count(),0);
  assert.equal(await $('#attachMenuToggle').textContent(),'＋');
  await style('studio');
  await history.click();
  await dialog.locator('.studio-chat').first().waitFor();
  await p.keyboard.press('Escape');
  assert.ok(await body.evaluate(()=>sameControls.every(n=>document.getElementById(n.id)===n)));
  assert.equal(await prompt.inputValue(),draft);
  assert.ok((await $('#conversation').innerText()).includes('Текст ответа сохраняется без изменений.'));
  assert.deepEqual(await p.evaluate(()=>writes),afterInput);
  await $('#closeAI').click();
  await p.locator('#aiFrame').waitFor({state:'hidden'});
  assert.deepEqual(errors,[]);
  console.log('PASS compact Studio: dialogs, input, focus, locale, history and resize');
} finally {await browser.close()}
