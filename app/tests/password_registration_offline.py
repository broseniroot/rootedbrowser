#!/usr/bin/env python3
"""Compile actual registration/retry routines against CEF/V8 mocks, not Windows."""
import os, shlex, subprocess, tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
source=(ROOT/'src/password_manager.cc').read_text()
fixture=(ROOT/'tests/password_registration_native_fixture.cc').read_text()
fixture=fixture.replace('// @@CONTEXT_STATE@@',source[source.index('struct SaveContext {'):source.index('// Retry registration, NEVER')])
fixture=fixture.replace('// @@REFRESH_RETRY@@',source[source.index('bool RefreshSaveContext('):source.index('bool RunPageFill(const PreparedFill& state, const std::string& mode, const std::string& username, const std::string& password) {')])
fixture=fixture.replace('// @@CONTEXT_CREATED@@',source[source.index('void RootedPasswordManagerContextCreated('):source.index('void RootedPasswordManagerContextReleased(')])
with tempfile.TemporaryDirectory(prefix='rooted-password-registration-') as temp:
    temp=Path(temp);bridge=temp/'bridge.cc';bridge.write_text(fixture)
    subprocess.run([*shlex.split(os.environ.get('CXX','g++')),'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-I',str(ROOT/'src'),str(bridge),'-o',str(temp/'test')],check=True)
    subprocess.run([str(temp/'test')],check=True)
