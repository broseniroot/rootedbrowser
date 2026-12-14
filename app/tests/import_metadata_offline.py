#!/usr/bin/env python3
"""Compile the actual metadata helpers with synthetic files; not a Windows/CEF build."""
from pathlib import Path
import os, shlex, subprocess, tempfile
ROOT=Path(__file__).resolve().parents[1]
source=(ROOT/'src/import_wizard.cc').read_text(encoding='utf-8')
helpers=source[source.index('std::filesystem::path SourcePath('):source.index('std::wstring BrowserExePath(')]
fixture=r'''
#include <algorithm>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
struct DbError: std::runtime_error {using std::runtime_error::runtime_error;};
struct Profile {std::string id,name,kind;std::filesystem::path path,local_state;};
std::filesystem::path CookiePath(const Profile& p){
 if(p.kind=="firefox")return p.path/"cookies.sqlite";
 auto modern=p.path/"Network/Cookies";return std::filesystem::exists(modern)?modern:p.path/"Cookies";
}
// @@HELPERS@@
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
 p.kind="firefox";assert(SourcePath(p,"history")==p.path/"places.sqlite");assert(SourcePath(p,"passwords")==p.path/"logins.json");assert(ProfileVersion(p).empty());
}
'''.replace('// @@HELPERS@@',helpers)
with tempfile.TemporaryDirectory(prefix='rooted-import-metadata-') as directory:
 d=Path(directory);cc=d/'fixture.cc';binary=d/'fixture';cc.write_text(fixture,encoding='utf-8')
 subprocess.run([*shlex.split(os.environ.get('CXX','g++')),'-std=c++17','-Wall','-Wextra','-Werror','-pedantic',str(cc),'-o',str(binary)],check=True)
 subprocess.run([str(binary),str(d/'data')],check=True)
print('PASS: production source-presence and version helpers; synthetic files only, no Win32/CEF execution.')
