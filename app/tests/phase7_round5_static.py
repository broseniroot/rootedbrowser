from pathlib import Path
r=Path(__file__).resolve().parents[1]
def has(f,*x):
 s=(r/f).read_text(errors='ignore');return all(v in s for v in x)
checks={
'design background no overlap':has('ui-source/design.html','design-card wide background-design-card') and has('ui-source/phase6.css','.background-design-card{grid-column:1/-1!important','grid-template-columns:repeat(2,minmax(0,1fr))'),
'tab and bookmark clipping':has('ui-source/chrome.css','.tab .title{display:block!important','text-overflow:ellipsis!important','#bookmarksbar .bm-t{display:block!important','contain:layout paint'),
'tabs always hide scrollbars; bookmarks reveal on hover':has('ui-source/chrome.css','.chrome #tabs::-webkit-scrollbar,.chrome #bookmarksbar::-webkit-scrollbar{height:0!important','.chrome #tabs::-webkit-scrollbar,.chrome #tabs:hover::-webkit-scrollbar{display:none!important;width:0!important;height:0!important','.chrome #bookmarksbar:hover::-webkit-scrollbar{height:4px!important'),
'stable initial tab layout':has('ui-source/app.js','value==="left"||value==="right"',"attributeFilter:['data-rooted-tabs','style']","addEventListener('resize'"),
'realtime native resize':has('src/rooted_main.cc','shell->PresentAfterResize()') and has('src/shell.cc','NotifyMoveOrResizeStarted()','Invalidate(PET_VIEW)'),
'real taskbar update':has('src/rooted_main.cc','SetClassLongPtrW','ITaskbarList3','SetOverlayIcon','WM_SETICON'),
'active Design palette':has('src/design.cc','RootedDesignIconPalette','tokens->GetString("accent")','tokens->GetString("bg")'),
'clear logo modes':has('ui-source/build.py','Цвета активной Design-темы','Ручные цвета лого','Как работают режимы') and has('src/shell.cc','RootedDownloadBusy','logoMode')
}
for k,v in checks.items():print(('PASS' if v else 'FAIL')+': '+k)
raise SystemExit(not all(checks.values()))
