#!/usr/bin/env python3
"""Execute production C++ save policy/registry/consent with fake platform services.
This is NOT compilation/linking of the Windows/CEF app, nor real TLS/IPC/DPAPI.
Requires a C++17 compiler (CXX, default g++). All binaries stay in a temp folder.
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / 'src/password_manager.cc').read_text(encoding='utf-8')
registry = source[source.index('struct SaveDocument :'):source.index('void ScheduleSaveTimeout(')]
consent = source[source.index('bool DestinationTarget('):source.index('\nvoid RootedPasswordManagerBeforeBrowse(')].rstrip()
assert consent.endswith('\n}')
consent = consent[:-2]  # anonymous namespace closing brace; the function stays intact
fixture = (ROOT / 'tests/password_native_fixture.cc').read_text(encoding='utf-8')
fixture = fixture.replace('// @@REGISTRY@@', registry).replace('// @@CONSENT@@', consent)
with tempfile.TemporaryDirectory(prefix='rooted-password-policy-') as directory:
    directory = Path(directory)
    bridge = directory / 'bridge.cc'
    bridge.write_text(fixture, encoding='utf-8')
    for name, path in [('flow', ROOT / 'tests/password_save_flow_offline.cc'), ('bridge', bridge), ('tls', ROOT / 'tests/password_security_offline.cc')]:
        binary = directory / name
        subprocess.run([*shlex.split(os.environ.get('CXX', 'g++')), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-pedantic', '-I', str(ROOT / 'src'), str(path), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
print('C++ production policy/registry/consent fixtures passed (platform mocked).')
