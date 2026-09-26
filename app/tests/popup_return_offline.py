#!/usr/bin/env python3
"""Compile and execute production OnTabClosed with isolated CEF/Win32 stubs.
This checks tab selection, not a live Google/OAuth flow or native focus.
Run in a VS Developer Command Prompt, or with g++/clang++ available.
"""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

APP = Path(__file__).resolve().parents[1]
source = (APP / 'src/shell.cc').read_text(encoding='utf-8')
start = source.index('void RootedShell::OnTabClosed(')
body = source[start:source.index('\nvoid RootedShell::OnTitle(', start)]
fixture = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <list>
#include <memory>
#include <string>
#include <vector>
#define CEF_REQUIRE_UI_THREAD() ((void)0)
#define JSON_WRITER_DEFAULT 0
template<class T> using CefRefPtr = std::shared_ptr<T>;
struct CefBrowser {
 int id;
 int GetIdentifier() const { return id; }
 bool IsSame(CefRefPtr<CefBrowser> other) const { return other && other->id == id; }
};
struct CefDictionaryValue {
 static CefRefPtr<CefDictionaryValue> Create() { return std::make_shared<CefDictionaryValue>(); }
 void SetString(const char*, const char*) {}
 void SetInt(const char*, int) {}
};
struct CefValue {
 static CefRefPtr<CefValue> Create() { return std::make_shared<CefValue>(); }
 void SetDictionary(CefRefPtr<CefDictionaryValue>) {}
};
std::string CefWriteJSON(CefRefPtr<CefValue>, int) { return "{}"; }
void RootedExternalProtocolInvalidate(int) {}
struct Router { void OnBeforeClose(CefRefPtr<CefBrowser>) {} };
struct RootedShell {
 struct Tab { int64_t id, opener_id; CefRefPtr<CefBrowser> browser; };
 std::list<Tab> tabs_;
 std::vector<CefRefPtr<CefBrowser>> browser_pool_;
 std::vector<int> pool_clients_;
 int64_t active_id_ = 0;
 bool closing_ = false;
 int main_window_ = 0, activations = 0, new_tabs = 0, closed = 0, events = 0;
 Router* ui_router_ = nullptr;
 auto Find(int64_t id) { return std::find_if(tabs_.begin(), tabs_.end(), [id](const Tab& t){return t.id==id;}); }
 void CancelBrowserImports(int) {}
 void BroadcastAI(const std::string&) { ++events; }
 void NewTab(const char*) { ++new_tabs; active_id_=99; }
 void ActivateTab(int64_t id) { assert(Find(id)!=tabs_.end()); active_id_=id; ++activations; }
 void NoteBrowserClosed() { ++closed; }
 void SendTabsState() {}
 void OnTabClosed(CefRefPtr<CefBrowser> browser);
 void Add(int id, int opener=0) { tabs_.push_back({id,opener,std::make_shared<CefBrowser>(CefBrowser{id})}); }
 void Close(int id) { OnTabClosed(Find(id)->browser); }
};
@@BODY@@
int main() {
 { RootedShell s; s.Add(1);s.Add(2);s.Add(3,2);s.active_id_=3;s.Close(3);assert(s.active_id_==2 && s.closed==1 && s.events==1); }
 { RootedShell s; s.Add(3,2);s.Add(1);s.Add(2);s.active_id_=3;s.Close(3);assert(s.active_id_==2); }
 { RootedShell s; s.Add(1);s.Add(3,2);s.Add(4);s.active_id_=3;s.Close(3);assert(s.active_id_==4); }
 { RootedShell s; s.Add(1);s.Add(4);s.Add(3,2);s.active_id_=3;s.Close(3);assert(s.active_id_==4); }
 { RootedShell s; s.Add(1);s.Add(2);s.Add(3,2);s.active_id_=1;s.Close(3);assert(s.active_id_==1 && s.activations==0); }
 { RootedShell s; s.Add(2);s.Add(3,2);s.Add(4,3);s.active_id_=4;s.Close(4);assert(s.active_id_==3);s.Close(3);assert(s.active_id_==2); }
 { RootedShell s; s.Add(3,2);s.active_id_=3;s.Close(3);assert(s.new_tabs==1 && s.activations==0); }
 { RootedShell s; s.Add(1);s.Add(3,1);s.active_id_=3;s.closing_=true;s.Close(3);assert(s.activations==0 && s.new_tabs==0 && s.closed==1); }
 { RootedShell s; s.Add(1);s.active_id_=1;auto b=std::make_shared<CefBrowser>(CefBrowser{3});s.browser_pool_.push_back(b);s.pool_clients_.push_back(3);s.OnTabClosed(b);assert(s.browser_pool_.empty() && s.pool_clients_.empty() && s.active_id_==1); }
 std::cout << "9/9 production popup return cases passed\n";
}
'''
compiler = shutil.which('cl') or shutil.which('g++') or shutil.which('clang++')
if not compiler:
    raise SystemExit('UNVERIFIED: no C++ compiler. Run from a VS Developer Command Prompt.')
with tempfile.TemporaryDirectory(prefix='rooted-popup-return-') as temp:
    src = Path(temp) / 'popup.cc'
    exe = Path(temp) / ('popup.exe' if os.name == 'nt' else 'popup')
    src.write_text(fixture.replace('@@BODY@@', body), encoding='utf-8')
    args = ([compiler, '/nologo', '/std:c++17', '/EHsc', '/utf-8', '/W4', '/WX', str(src), '/Fe:' + str(exe)]
            if Path(compiler).stem.lower() == 'cl' else
            [compiler, '-std=c++17', '-Wall', '-Wextra', '-Werror', str(src), '-o', str(exe)])
    subprocess.run(args, cwd=temp, check=True)
    subprocess.run([str(exe)], cwd=temp, check=True)
