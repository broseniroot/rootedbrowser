#!/usr/bin/env python3
"""Compile production metadata and exe lookup with synthetic files and mocked App Paths."""
from pathlib import Path
import os, shlex, subprocess, tempfile
ROOT=Path(__file__).resolve().parents[1]
source=(ROOT/'src/import_wizard.cc').read_text(encoding='utf-8')
start=source.index('std::wstring BrowserExePath(')
helpers=source[source.index('std::filesystem::path SourcePath('):start]
# Exercise the real discovery logic, not WIC/COM icon encoding. Isolate even the
# hard-coded Firefox fallback from the host's Program Files on Windows.
lookup=source[start:source.index('std::string IconPngDataUri(',start)]
lookup=lookup.replace('std::filesystem::exists(', 'FixtureExists(')
fixture=r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
struct DbError: std::runtime_error {using std::runtime_error::runtime_error;};
struct Profile {std::string id,name,kind;std::filesystem::path path,local_state;};
std::filesystem::path CookiePath(const Profile& p){
 if(p.kind=="firefox")return p.path/"cookies.sqlite";
 auto modern=p.path/"Network/Cookies";return std::filesystem::exists(modern)?modern:p.path/"Cookies";
}
// @@HELPERS@@
using DWORD=std::uint32_t;
using LPBYTE=unsigned char*;
constexpr DWORD KEY_READ=0x20019, KEY_WOW64_64KEY=0x100, ERROR_SUCCESS=0, REG_SZ=1, REG_EXPAND_SZ=2;
struct Entry {const Entry* root; std::wstring subkey,value; DWORD type=REG_SZ;};
using HKEY=const Entry*;
const Entry machine{}, user{};
const HKEY HKEY_LOCAL_MACHINE=&machine, HKEY_CURRENT_USER=&user;
std::vector<Entry> registry;
std::set<std::filesystem::path> files;
bool FixtureExists(const std::filesystem::path& path,std::error_code& ec){
 ec.clear();return files.count(path)!=0;
}
int openKeys=0;
DWORD RegOpenKeyExW(HKEY root,const wchar_t* name,DWORD,DWORD access,HKEY* key){
 assert(access==(KEY_READ|KEY_WOW64_64KEY));
 for(const auto& e:registry)if(e.root==root&&e.subkey==name){*key=&e;++openKeys;return ERROR_SUCCESS;}
 return 2;
}
DWORD RegQueryValueExW(HKEY key,const wchar_t* name,DWORD*,DWORD* type,LPBYTE data,DWORD* size){
 assert(!name);
 const auto n=(key->value.size()+1)*sizeof(wchar_t);
 if(n>*size)return 234;
 *type=key->type;*size=static_cast<DWORD>(n);std::memcpy(data,key->value.c_str(),n);
 return ERROR_SUCCESS;
}
DWORD RegCloseKey(HKEY){--openKeys;return ERROR_SUCCESS;}
// @@LOOKUP@@
int main(int argc,char**argv){
 assert(argc==2);std::filesystem::path root=argv[1];
 Profile p{"","Chrome","chromium",root/"Default",root/"Local State"};
 std::filesystem::create_directories(p.path/"Network");
 assert(SourceMissing(p,"bookmarks"));assert(SourceMissing(p,"passwords"));assert(ProfileVersion(p).empty());
 std::ofstream(p.path/"Bookmarks")<<"{}";assert(!SourceMissing(p,"bookmarks"));
 std::ofstream(p.path/"Network/Cookies")<<"synthetic";assert(SourcePath(p,"cookies")==p.path/"Network/Cookies");
 std::ofstream(root/"Last Version")<<"144.0.7559.261\r\n";assert(ProfileVersion(p)=="144.0.7559.261");
 std::ofstream(root/"Last Version")<<"144.0.bad.261";assert(ProfileVersion(p).empty());
 std::ofstream(root/"Last Version")<<"144..0.261";assert(ProfileVersion(p).empty());
 std::ofstream(root/"Last Version")<<std::string(10000,'1');assert(ProfileVersion(p).empty());

 const std::wstring app=L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\chrome.exe";
 const std::wstring wow=L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\App Paths\\chrome.exe";
 const std::wstring exe=L"C:\\Mock Browser\\chrome.exe",backup=L"C:\\Other\\chrome.exe";
 assert(BrowserExePath(p).empty());
 registry.push_back({HKEY_LOCAL_MACHINE,app,L"\""+exe+L"\" --fixture"});
 assert(BrowserExePath(p).empty()); // stale machine entry
 registry.push_back({HKEY_CURRENT_USER,wow,backup,REG_EXPAND_SZ});
 files.insert(backup);assert(BrowserExePath(p)==backup);
 files.insert(exe);assert(BrowserExePath(p)==exe);assert(openKeys==0);
 p.name="Unknown";assert(BrowserExePath(p).empty());
 p.kind="firefox";assert(SourcePath(p,"history")==p.path/"places.sqlite");assert(SourcePath(p,"passwords")==p.path/"logins.json");assert(ProfileVersion(p).empty());
 assert(BrowserExePath(p).empty());
 const auto firefox=std::filesystem::path(L"C:\\Program Files (x86)\\Mozilla Firefox")/L"firefox.exe";
 files.insert(firefox);assert(BrowserExePath(p)==firefox.wstring());assert(openKeys==0);
}
'''.replace('// @@HELPERS@@',helpers).replace('// @@LOOKUP@@',lookup)
with tempfile.TemporaryDirectory(prefix='rooted-import-metadata-') as directory:
 d=Path(directory);cc=d/'fixture.cc';binary=d/('fixture.exe' if os.name=='nt' else 'fixture');cc.write_text(fixture,encoding='utf-8')
 subprocess.run([*shlex.split(os.environ.get('CXX','g++')),'-std=c++17','-Wall','-Wextra','-Werror','-pedantic',str(cc),'-o',str(binary)],check=True)
 subprocess.run([str(binary),str(d/'data')],check=True)
print('PASS: production source-presence, version and exe lookup; synthetic files/App Paths only, no Win32/CEF execution.')
