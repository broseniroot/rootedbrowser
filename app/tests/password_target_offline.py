#!/usr/bin/env python3
"""Compile real SafeTarget/AddressChanged and URL component policy with mock platform.
This is not a Windows/CEF build; CEF URL canonicalization itself is not mocked proof.
"""
import os, shlex, subprocess, tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
source=(ROOT/'src/password_manager.cc').read_text()
fixture=(ROOT/'tests/password_target_native_fixture.cc').read_text()
fixture=fixture.replace('// @@SAFE_TARGET@@',source[source.index('bool SafeTarget(HWND'):source.index('std::wstring Display(')])
fixture=fixture.replace('// @@ADDRESS_CHANGED@@',source[source.index('void RootedPasswordManagerAddressChanged('):source.index('void RootedPasswordManagerCancelForBrowser(')])
with tempfile.TemporaryDirectory(prefix='rooted-password-target-') as temp:
    temp=Path(temp); bridge=temp/'bridge.cc'; bridge.write_text(fixture)
    subprocess.run([*shlex.split(os.environ.get('CXX','g++')),'-std=c++17','-Wall','-Wextra','-Werror','-pedantic','-I',str(ROOT/'src'),str(bridge),'-o',str(temp/'test')],check=True)
    subprocess.run([str(temp/'test')],check=True)
# Guard the actual production parser bridge and document-bound retry wiring.
assert 'CefParseURL(url, parts)' in source and 'rooted::PasswordURLKey(origin, CefString(&parts.path)' in source
refresh=source[source.index('bool RefreshSaveContext('):source.index('bool RunPageFill(const PreparedFill& state, const std::string& mode, const std::string& username, const std::string& password) {')]
assert 'context->Eval' not in refresh and 'IsSame(current)' in refresh
assert 'CefV8Value::CreateString("activate")' in refresh
assert 'for (int delay : {100, 500, 1500})' in source
assert source.count('context->Eval(kPasswordPageAgent')==1
assert 'RootedPasswordManagerRefreshRegistration(browser, frame)' in source
assert 'RootedPasswordManagerRefreshRegistration(browser, frame)' in (ROOT/'src/shell.cc').read_text()
print('Production URL parser bridge and no-late-eval registration source contracts: PASS')
