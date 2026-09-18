from pathlib import Path
root=Path(__file__).resolve().parents[1]
def text(*names):return '\n'.join((root/n).read_text(errors='ignore') for n in names)
checks={
'Import route':(root/'ui/import.html').exists() and all(x in text('src/shell.cc','src/import_wizard.cc','src/scheme.cc') for x in ['importScan','importRun','importBookmarksHtml','/import.html']),
'Hotkey manager':(root/'ui/hotkeys.html').exists() and all(x in text('src/hotkeys.cc','src/shell.cc') for x in ['hotkeysList','hotkeysRebind','RootedHotkeysHandle','reopen_closed_tab']),
'Downloads v2':all(x in text('src/panels.cc','src/shell.cc','src/storage.cc') for x in ['downloadCollision','remaining','downloadRemove','downloadsClear','downloadCopyPath']),
'Automation API':all(x in text('src/automation.cc') for x in ['hotkeys.list','hotkeys.rebind','downloads.list','downloads.cancel','downloads.open','downloads.remove']),
'Module API':all(x in text('src/module_host_main.cc') for x in ['hotkeys:bind','downloads:bind']) and all(x in text('src/modules.cc') for x in ['PermissionFor(method)', 'RootedApi']) and 'hotkeys.write' in text('src/api_contract.generated.h'),
'Dynamic logo':all(x in text('ui-source/pages.js','ui-source/phase6.css') for x in ['logoMode','timeOfDay','logo-loading','prefers-reduced-motion']),
'GPU resize':all(x in text('src/rooted_main.cc') for x in ['RedrawWindow','RDW_NOERASE','RDW_ALLCHILDREN']),
'Adaptive tiers':all(x in text('ui-source/newtab-base.html') for x in ['max-height:620px','max-height:540px','max-height:480px','overflow-x:hidden'])}
for k,v in checks.items():print(('PASS' if v else 'FAIL')+': '+k)
raise SystemExit(not all(checks.values()))
