#!/usr/bin/env python3
"""Runs production C++ multipart logic and separate labelled static wiring checks.
Does not compile Windows/CEF dialogs or make Telegram requests.
"""
import json, shutil, subprocess, tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
compiler=shutil.which('g++') or shutil.which('clang++')
if not compiler: raise SystemExit('C++17 compiler required')
with tempfile.TemporaryDirectory() as folder:
 out=str(Path(folder)/'media-test')
 subprocess.run([compiler,'-std=c++17','-Wall','-Wextra','-Werror',str(root/'tests/telegram_media_offline.cc'),'-o',out],check=True)
 subprocess.run([out],check=True)
 checks={}
 native=(root/'src/telegram_media.cc').read_text();ai=(root/'src/ai.cc').read_text();http=(root/'src/async_http.h').read_text()
 checks['native registration before browser/tab-dependent dispatch']=ai.index('if(op=="telegramSendFile")')<ai.index('if(op=="tabs")')
 handler=ai[ai.index('if(op=="telegramSendFile")'):ai.index('if(op=="memoryList"||')]
 checks['read-only rejection']='state.mode=="read"' in handler
 checks['no renderer path/recipient acceptance']='key!="kind"&&key!="caption"&&key!="task"' in native
 checks['native file selection and explicit no-default approval']=all(x in native for x in ['IFileOpenDialog','MB_DEFBUTTON2','answer!=IDYES||!current()'])
 checks['file pinned while confirming']='GENERIC_READ,FILE_SHARE_READ' in native
 checks['size and handle restrictions']='FILE_ATTRIBUTE_REPARSE_POINT' in native and 'GetFileSizeEx' in native
 checks['fixed HTTPS host + redirects disabled']='L"api.telegram.org"' in native and 'WINHTTP_FLAG_SECURE' in native and 'WINHTTP_DISABLE_REDIRECTS' in native
 checks['task + configuration cancellation']='request.SetCancellationPeer(configRun)' in native and 'request.Track(taskRun)' in native and 'cancellation_peer_?3:2' in http
 checks['strict receipt and bounded body']='GetInt("message_id")<=0' in native and 'response.size()+count>65536' in native
 checks['file/token memory cleanup']='Wipe wipeBody' in native and 'Wipe wipeBytes' in native and 'Wipe wipeToken' in native
 checks['single send; no automatic retry']=native.count('request.Send(')==1 and 'Файл мог быть доставлен' in native
 schema=json.loads((root/'api/rooted-api.source.json').read_text());tool=next(t for t in schema['aiTools'] if t['name']=='telegramSendFile')
 checks['schema has no arbitrary file/recipient fields']=set(tool['parameters']['properties'])=={'kind','caption','task'} and not tool['parameters']['additionalProperties']
 checks['read mode model schema excludes send']='"telegramSendFile"' in (root/'ui-source/ai-core.js').read_text().split('const WRITE_TOOLS = new Set(',1)[1].split(']);',1)[0]
 for name,passed in checks.items(): print(('PASS' if passed else 'FAIL')+' STATIC: '+name)
 if not all(checks.values()): raise SystemExit(1)
print(f'{len(checks)}/{len(checks)} static wiring checks; live Windows/Telegram NOT executed')
