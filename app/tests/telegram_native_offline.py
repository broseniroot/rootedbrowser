#!/usr/bin/env python3
"""Compile exact production Telegram feedback/poll/reply functions in a fake host.
No real CEF, WinHTTP, Windows application or Telegram API execution.
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[1]
source = (ROOT/'src/desktop_services.cc').read_text(encoding='utf-8')
feedback = source[source.index('struct FeedbackWait {'):source.index('\nbool RootedNotificationSettings(')].rstrip()
assert feedback.endswith('\n}')
feedback = feedback[:-2]  # original anonymous namespace end
outgoing = source[source.index('void RootedNotificationsCancel()'):]
fixture = (ROOT/'tests/telegram_native_fixture.cc').read_text(encoding='utf-8')
fixture = fixture.replace('// @@FEEDBACK@@', feedback).replace('// @@OUTGOING@@', outgoing)
with tempfile.TemporaryDirectory(prefix='rooted-telegram-policy-') as directory:
    directory = Path(directory)
    path = directory/'fixture.cc';path.write_text(fixture, encoding='utf-8')
    binary = directory/'fixture'
    subprocess.run([*shlex.split(os.environ.get('CXX','g++')), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-Wno-misleading-indentation', '-pedantic', str(path), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print('C++ production Telegram routing/send fixtures passed (platform/transport mocked).')
