// Generated setup only. Seek the actual CSS animations, never rely on a
// particular compositor speed or OS frame rate. No network or saved profile.
import assert from 'node:assert/strict';
const {chromium}=await import(process.env.PLAYWRIGHT_MODULE || 'playwright');
const browser=await chromium.launch({headless:true});
try {
  const p=await browser.newPage({viewport:{width:950,height:690},reducedMotion:'no-preference',colorScheme:'dark'});
  p.setDefaultTimeout(6500);
  const issues=[];
  p.on('pageerror',e=>issues.push(e.message));
  const url=new URL('../preview.html?page=welcome',import.meta.url).href;
  await p.route('**/*',r=>r.request().url()===url?r.continue():r.abort());
  await p.goto(url);
  const frame=p.frameLocator('#contentFrame');
  const wizard=frame.locator('#welcomeWizard');
  await frame.locator('#welcomeNext').waitFor();
  const metrics=()=>wizard.evaluate(el=>{
    const nodes=['.brand-word','#welcomeTitle','button.primary:not([hidden])'].map(s=>el.querySelector(s));
    return nodes.map(n=>Math.round(n.getBoundingClientRect().y));
  });
  const reference=await metrics();
  const panelAnimation=()=>frame.locator('.w-panel').evaluate(n=>getComputedStyle(n).animationName);
  let previousAnimation=await panelAnimation();
  const step=async name=>{
    await frame.locator('#welcomeWizard[data-step="'+name+'"]:not([aria-busy])').waitFor();
    assert.deepEqual(await metrics(),reference);
    const animation=await panelAnimation();
    // A repeated name on the same DOM node does not start a new animation.
    assert.notEqual(animation,'none');
    assert.notEqual(animation,previousAnimation,'Step did not restart motion: '+name);
    previousAnimation=animation;
    assert.equal(await wizard.evaluate(el=>el.ownerDocument.activeElement.id),'welcomeTitle');
    assert.ok(await frame.locator('.w-panel').evaluate(n=>Number(getComputedStyle(n).opacity)>=.49));
  };
  const colors=async()=>{
    const samples=await wizard.evaluate(el=>{
      const primary=el.querySelector('button.primary:not([hidden])');
      const rgb=(n,prop)=>getComputedStyle(n)[prop].match(/\d+/g).slice(0,3).map(Number);
      return [rgb(primary,'backgroundColor'),rgb(primary,'color'),
        rgb(el.querySelector('.w-search [data-icon=forward]'),'backgroundColor'),
        ...Array.from(el.querySelectorAll('.w-choice:has(:checked) .w-tick'),n=>rgb(n,'color'))];
    });
    for(const c of samples)assert.ok(Math.max(...c)-Math.min(...c)<=10,JSON.stringify(samples));
    assert.ok(Math.abs(samples[0][0]-samples[1][0])>150);
  };
  const slide=async(group,axis)=>{
    const samples=await frame.locator(group).evaluate((box,axis)=>{
      const choices=Array.from(box.querySelectorAll('input'));
      const read=()=>{
        const css=getComputedStyle(box,'::before');
        const m=css.transform==='none'?new DOMMatrix():new DOMMatrix(css.transform);
        return axis==='x'?m.m41:m.m42;
      };
      const animation=()=>box.getAnimations({subtree:true}).find(a=>a.transitionProperty==='transform'&&a.effect.pseudoElement==='::before');
      const start=read();
      choices.at(-1).click();
      read();
      const a=animation();
      if(!a)return {duration:0};
      a.pause();
      const duration=a.effect.getTiming().duration;
      a.currentTime=duration*.35;
      const inside=read();
      choices[0].click();
      const reversed=read();
      animation()?.finish();
      const back=read();
      choices.at(-1).click();read();animation()?.finish();
      const end=read();
      const expected=axis==='x'?choices.at(-1).parentNode.offsetLeft-choices[0].parentNode.offsetLeft
        :choices.at(-1).parentNode.offsetTop-choices[0].parentNode.offsetTop;
      choices[0].click();read();animation()?.finish();
      return {start,inside,reversed,back,end,expected,duration};
    },axis);
    console.log(group,samples);
    assert.ok(samples.duration>100&&samples.duration<400);
    assert.ok(samples.start===0&&samples.inside>0&&samples.inside<samples.end);
    assert.ok(Math.abs(samples.reversed-samples.inside)<1);
    assert.ok(Math.abs(samples.back)<1&&Math.abs(samples.expected-samples.end)<1);
  };
  await colors();
  await slide('#welcomeChoices','y');
  const en=frame.locator('input[value="en-US"]');
  await en.press('ArrowDown');
  await frame.locator('#welcomeNext').press('Enter');
  await step('theme');
  await slide('#welcomeThemes','x');
  await frame.locator('input[value=dark]').press('ArrowRight');
  await frame.locator('input[value=light]').press('Space');
  await frame.locator('html[data-theme=light]').waitFor();
  await wizard.evaluate(el=>Promise.all(el.getAnimations({subtree:true}).map(a=>a.finished.catch(()=>{}))));
  await colors();
  await frame.locator('#welcomeNext').press('Enter');
  await step('import');
  await frame.locator('#welcomeBack').press('Enter');
  await step('theme');
  await frame.locator('#welcomeBack').press('Enter');
  await step('language');
  for(const disabled of ['setting','os']){
    if(disabled==='os')await p.emulateMedia({reducedMotion:'reduce'});
    const durations=await wizard.evaluate((el,disabled)=>{
      const doc=el.ownerDocument.documentElement;
      if(disabled==='setting')doc.dataset.motion='none';
      else delete doc.dataset.motion;
      const slider=getComputedStyle(el.querySelector('#welcomeChoices'),'::before');
      const panel=getComputedStyle(el.querySelector('.w-panel'));
      return [slider.transitionDuration,panel.animationDuration].map(d=>parseFloat(d));
    },disabled);
    assert.ok(durations.every(n=>n<.01));
  }
  assert.deepEqual(issues,[]);
  console.log('PASS reversible highlights, neutral contrast, stable positions, keyboard, motion off');
}finally{await browser.close()}
