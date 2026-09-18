import pathlib, sys

ROOT = pathlib.Path('/data/proj/app')
applied = 0


def sub(rel, old, new, count=1):
    global applied
    p = ROOT / rel
    s = p.read_text(encoding='utf-8')
    n = s.count(old)
    if n != count:
        sys.exit('ANCHOR MISS %s: expected %d got %d\n---\n%s' % (rel, count, n, old[:200]))
    p.write_text(s.replace(old, new), encoding='utf-8')
    applied += 1


# A real mouse press must commit the highlighted row even though pressing the
# suggestion window hides it (native focus leaves the omnibox), and the press
# must never be counted twice when the click does arrive.
POPUP = (
    "await test('Popup press commits once and survives the hide it triggers',async()=>{"
    "const f=await fixture('omnibox-popup.html');try{"
    "await popupModel(f.page,{rows:3});"
    "const box=await f.page.locator('#visual-option-1').boundingBox();"
    "await f.page.mouse.move(box.x+box.width/2,box.y+box.height/2);"
    "await f.page.mouse.down();"
    "await f.page.waitForFunction(()=>calls.some(c=>c.cmd==='omniboxChoose'));"
    "await f.page.evaluate(()=>emitNative({type:'omniboxHidden'}));"
    "await f.page.mouse.up();await f.page.waitForTimeout(80);"
    "const picks=await f.page.evaluate(()=>calls.filter(c=>c.cmd==='omniboxChoose'));"
    "assert.equal(picks.length,1);assert.equal(picks[0].model,7);assert.equal(picks[0].index,1);assert.equal(picks[0].newTab,false);"
    "await popupModel(f.page,{rows:3});"
    "await f.page.locator('#visual-option-2').click();await f.page.waitForTimeout(80);"
    "const again=await f.page.evaluate(()=>calls.filter(c=>c.cmd==='omniboxChoose'));"
    "assert.equal(again.length,2);assert.equal(again[1].index,2);"
    "}finally{await f.close()}});\n"
)

sub('tests/omnibox_browser.mjs',
    "await test('Per-element Design API motion off and density survive repeated applies'",
    POPUP + "await test('Per-element Design API motion off and density survive repeated applies'")

# The press blurs the omnibox, so the chrome page closes the popup before the
# choose event arrives. The dismissed rows must still navigate, while a model
# older than the grace snapshot stays ignored.
BLURRED = (
    "await test('Choose after the click blur still navigates, stale model ignored',async()=>{"
    "const f=await fixture('index.html',{nativeNavigation:true});try{"
    "await fill(f.page,'new search words');const model=await latest(f.page);"
    "await f.page.evaluate(()=>document.querySelector('#omnibox').blur());"
    "await f.page.waitForFunction(()=>calls.some(c=>c.cmd==='omniboxHide'));"
    "await f.page.evaluate(m=>emitNative({type:'omniboxChoose',model:m-9,index:0}),model.model);"
    "await f.page.waitForTimeout(80);"
    "assert.equal(await f.page.evaluate(()=>calls.filter(c=>c.cmd==='navigate').length),0);"
    "await f.page.evaluate(m=>emitNative({type:'omniboxChoose',model:m,index:0}),model.model);"
    "await f.page.waitForFunction(()=>calls.some(c=>c.cmd==='navigate'));"
    "await f.page.waitForTimeout(60);"
    "assert.equal(await f.page.inputValue('#omnibox'),'duckduckgo.com/?q=new%20search%20words');"
    "await f.page.evaluate(m=>emitNative({type:'omniboxChoose',model:m,index:0}),model.model);"
    "await f.page.waitForTimeout(80);"
    "assert.equal(await f.page.evaluate(()=>calls.filter(c=>c.cmd==='navigate').length),1);"
    "}finally{await f.close()}});\n"
)

sub('tests/omnibox_browser.mjs',
    "await test('Initial tabs event after focus populates a missing URL'",
    BLURRED + "await test('Initial tabs event after focus populates a missing URL'")

print('patch4b applied:', applied, 'edits')
