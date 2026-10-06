"""Legacy appearance checks plus current shared download-view wiring.
The old source-string assertions required duplicate inline renderers and path-based
record deduplication. r8933 uses one renderer keyed by download ID instead; real
progress/click/deduplication behavior is exercised by downloads_browser.mjs.
"""
from pathlib import Path
root=Path(__file__).resolve().parents[1]
def has(file,*terms):
 s=(root/file).read_text(errors='ignore');return all(x in s for x in terms)
checks={
'download broadcast to every live shell':has('src/shell.cc','for(const auto& [hwnd,shell]:g_shells)','shell->PushEventTo(tab.browser,eventJson)','rooted://downloads','rooted://app/downloads.html'),
'full download shared view':has('ui-source/build.py',"page=='downloads'",'rooted://app/downloads.js') and has('ui-source/downloads.js','records=new Map()','next.set(row.id','nodes.get(d.id)','view.state===d.state','e.version>startVersion'),
'popup uses the same ID-keyed view':has('ui-source/downloads-popup.html','src="downloads.js"') and has('ui-source/downloads.js',"dataset.page==='downloadsPopup'",'rows.filter(d=>activeStates.has(d.state))'),
'exact design scopes':has('ui-source/design-api.js','"import", "hotkeys", "passwords", "automation", "modules", "history", "bookmarks", "menu", "downloadsPopup"','return "downloadsPopup"','return "import"','? "bookmarks" : "history"'),
'per-surface backgrounds':has('ui-source/design.html','surfaceBackgroundScope','surfaceBackgroundMode','surfaceBackgroundFile') and has('ui-source/design-page.js','setSurfaceBackgroundMode','clearSurfaceBackground'),
'import redesign':has('ui-source/phase6.css','import-intro','import-command','import-browser-mark') and 'import-trust' not in (root/'ui-source/build.py').read_text(errors='ignore')}
for k,v in checks.items():print(('PASS' if v else 'FAIL')+': '+k)
raise SystemExit(not all(checks.values()))
