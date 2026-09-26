from pathlib import Path
r=Path(__file__).resolve().parents[1]
def has(f,*x):
 s=(r/f).read_text(errors="ignore");return all(v in s for v in x)
checks={
"storage include order":(r/"src/rooted_main.cc").read_text().index('#include "storage.h"')<(r/"src/rooted_main.cc").read_text().index("RootedRefreshTaskbarIcon"),
"taskbar colors":has("src/rooted_main.cc","logoForeground","logoBackground","RootedParseColor","SetOverlayIcon"),
"custom hotkeys":has("src/hotkeys.cc","RootedHotkeysAdd","custom-","zoom_in_equal","VK_ADD") and has("ui-source/pages.js",'cmd:"hotkeysAdd"','b.id||b.action'),
"Brave WAL snapshot":has("src/import_wizard.cc", 'backup_init(copy.ptr, "main", source.ptr, "main")', 'backup_step(backup, -1)', 'backup_finish(backup)', 'wal_snapshot_init_failed') and not has("src/import_wizard.cc", 'L"-wal"', 'L"-shm"'),
"single import type picker":has("ui-source/build.py","data-import-type","1. Что импортировать","2. Откуда импортировать"),
"nonoverlap bars":has("ui-source/chrome.css","#bookmarksbar{display:flex!important","overflow-x:auto!important",".tab{flex:0 1"),
# The design page sidebar comes from the single build.py sidebar() source.
"design import nav":has("ui/design.html",'href="rooted://import"','href="rooted://hotkeys"') and '<aside class="sidebar"></aside>' in (r/"ui-source/design.html").read_text(encoding="utf-8")
}
for k,v in checks.items():print(("PASS" if v else "FAIL")+": "+k)
raise SystemExit(not all(checks.values()))
