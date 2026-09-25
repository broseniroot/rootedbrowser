from pathlib import Path
r=Path(__file__).resolve().parents[1]
def has(f,*v):
 s=(r/f).read_text(errors='ignore');return all(x in s for x in v)
checks={
'remote media background':has('ui-source/design-api.js','bg.dataset.mediaError','video.preload="auto"','probe.onload','navigator.onLine'),
'no permanent will-change':not has('ui-source/design.css','will-change:filter,transform'),
'incremental element tagging':has('ui-source/design-api.js','const added = new Set()','record.addedNodes','tagElements(node)','batch.has(up)','ALL_ELEMENTS'),
'safe repeated-card skipping':has('ui-source/common.css','.design-card,.module-card,.hotkey-row,.import-card,.p6-method,.settings-module-card{content-visibility:auto')}
for k,v in checks.items():print(('PASS' if v else 'FAIL')+': '+k)
raise SystemExit(not all(checks.values()))
