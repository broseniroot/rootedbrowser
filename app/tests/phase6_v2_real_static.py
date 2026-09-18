#!/usr/bin/env python3
from pathlib import Path
R=Path(__file__).resolve().parents[1]
def has(path,*needles):
 s=(R/path).read_text(encoding='utf-8')
 for n in needles: assert n in s,f'{path}: missing {n}'
 return s
v2=has('src/module_api_v2.cc','media.list','media.control','__rootedMediaControl','querySelectorAll(\'video,audio\')','RootedModuleV2MediaReport','RootedModuleV2Emit(event,d)','RootedModuleV2BeforeRequest','request->SetURL(to)','request->SetHeaderMap(h)','At most 64 hooks per module','hooks.unregister','hooks.list')
assert 'method.rfind("media.",0)==0){auto d=CefDictionaryValue::Create();d->SetList("items",CefListValue::Create())' not in v2
host=has('src/module_host_main.cc','MemoryCall','ReadProcessMemory','WriteProcessMemory','VirtualProtectEx','CreateToolhelp32Snapshot','memory permission was not granted',"rootedNative.memory('memory.read'",'memoryAllowed')
modules=has('src/modules.cc','grantMemory','moduleGrantMemory','memoryAllowed','Memory access requires the separate red user grant','MB_ICONERROR|MB_YESNO|MB_DEFBUTTON2')
shields=has('src/shields.cc','RootedModuleV2BeforeRequest(request','return new ShieldsRequestHandler(shell,tab_id,is_navigation&&frame&&frame->IsMain())')
shell=has('src/shell.cc','RootedModuleV2MediaReport','RootedModuleV2InjectFrame(f)','TabIdForBrowser')
design=has('src/design.cc','previous_root=root->Copy(false)','WriteProfiles(previous_root,&ignored)')
ui=has('ui-source/design-page.js','name:"macOS"','name:"Liquid Glass"','clearTimeout(saveTimer); saveTimer = 0')
has('ui-source/phase6.js','module-memory-grant','moduleGrantMemory')
print('Module API v2 real-path static: 31 passed, 0 failed')
