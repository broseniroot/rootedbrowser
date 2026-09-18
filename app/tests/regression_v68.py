from pathlib import Path
from bs4 import BeautifulSoup

root = Path(__file__).resolve().parents[1]
design = (root/'ui-source/design.html').read_text(encoding='utf-8')
design_page = (root/'ui-source/design-page.js').read_text(encoding='utf-8')
design_api = (root/'ui-source/design-api.js').read_text(encoding='utf-8')
ai = (root/'ui-source/ai.html').read_text(encoding='utf-8')
ai_js = (root/'ui-source/ai.js').read_text(encoding='utf-8')
ai_css = (root/'ui-source/ai.css').read_text(encoding='utf-8')
host = (root/'src/module_host_main.cc').read_text(encoding='utf-8')
hello = (root/'examples/modules/hello-world/manifest.json').read_text(encoding='utf-8')
checks = {
 'internal page background selector': 'internalBackgroundMode' in design,
 'internal static color override': 'setInternalBackgroundMode' in design_page,
 'internal pages inherit newtab background': 'value.scopes?.newtab?.background' in design_api,
 'shared image applies to settings': 'geometry.scope!=="ai"&&geometry.scope!=="popup"' in ''.join(design_api.split()),
 'bare JScript JSON fallback': 'var __rootedNativeJSON' in host and 'var JSON = __rootedNativeJSON ||' in host and '__rootedJsonStringify' in host,
 'hello module explains behavior': 'Навигационные уведомления' in hello,
 'attachments under plus menu': all(x in ai for x in ('attachMenuToggle','attachMenu','contextMeter')),
 'page context moved into popover': ai.find('pageContextBar') > ai.find('contextPopover'),
 'context fill is computed': 'setContextMeter' in ai_js and '--context-progress' in ai_css,
 'composer has no old meta row': 'class="composer-meta"' not in ai,
 'recovery notice has close button': 'id="recoveryClose"' in ai,
 'recovery close clears persisted state': 'delete chat.recovery' in ai_js and '$("recoveryClose").onclick=dismissRecovery' in ai_js,
}
for name in ('design','ai'):
 soup=BeautifulSoup((root/'ui-source'/f'{name}.html').read_text(encoding='utf-8'),'html.parser')
 ids=[n.get('id') for n in soup.find_all(attrs={'id':True})]
 checks[name+' unique ids']=len(ids)==len(set(ids))
for k,v in checks.items(): print(('PASS' if v else 'FAIL')+': '+k)
raise SystemExit(0 if all(checks.values()) else 1)
