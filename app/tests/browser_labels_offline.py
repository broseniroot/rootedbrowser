"""Compile the real labels and tab-menu builder against a minimal menu sink.
This is not a Windows/CEF UI run. Only a new empty temporary profile is used.
"""
import os
import re
from pathlib import Path
import subprocess
import tempfile
import unittest

SRC = Path(__file__).resolve().parents[1] / "src"
SOURCE = (SRC / "context_menu.cc").read_text(encoding="utf-8")


def menu_source(start, end):
    return SOURCE[SOURCE.index(start):SOURCE.index(end, SOURCE.index(start))]


CONTENT = menu_source("void ContentClient::OnBeforeContextMenu", "bool ContentClient::OnContextMenuCommand")
TABS = menu_source("bool RootedShell::BuildTabContextMenu", "\n}\n") + "\n}"
IDS = menu_source("enum TabMenuId", "\n};") + "\n};"


class BrowserLabels(unittest.TestCase):
    def test_selection_uses_display_copy_and_shortcuts_are_unchanged(self):
        self.assertIn("labels.Search(label,SearchEngineName())", CONTENT)
        self.assertIn("Ellipsize(selection,32)", CONTENT)
        self.assertIn("static_cast<int>(i),suggestions[i]", CONTENT)
        accelerators = re.findall(r"SetAccelerator\(([^)]+)\)", CONTENT + TABS)
        self.assertEqual(accelerators, [
            "MENU_ID_RELOAD,'R',false,true,false", "MENU_ID_PRINT,'P',false,true,false",
            "MENU_ID_VIEW_SOURCE,'U',false,true,false", "InspectElement,'I',true,true,false",
            "TabMenuReload,'R',false,true,false", "TabMenuClose,'W',false,true,false",
            "TabMenuReopen,'T',true,true,false",
        ])

    def test_reused_confirmation_receives_locale_changes(self):
        source = (SRC / "shell.cc").read_text(encoding="utf-8")
        settings = source.split("void RootedShell::SettingsChanged(){", 1)[1].split("\n}", 1)[0]
        self.assertEqual(settings.count("s->PushEventTo(s->overlay_browser_,e);"), 1)
        self.assertEqual(settings.count("s->PushEventTo(s->session_browser_,e);"), 1)
        self.assertNotIn("ShowCloseConfirm(", settings)
        self.assertNotIn("HideCloseConfirm(", settings)

    def test_labels_and_tab_builder(self):
        labels = re.findall(r'labels\(L"([^"]+)",\s*L"([^"]+)"\)', CONTENT + TABS)
        self.assertGreaterEqual(len(set(labels)), 58)
        self.assertEqual(len(re.findall(r'\bL"', CONTENT + TABS)), len(labels)*2)
        checks = []
        for en, ru in sorted(set(labels)):
            self.assertNotRegex(en, "[а-яА-ЯёЁ]")
            self.assertRegex(ru, "[а-яА-ЯёЁ]")
            self.assertEqual(en.endswith("…"), ru.endswith("…"))
            checks.append(f'assert(std::wstring(labels(L"{en}",L"{ru}")) == (russian ? L"{ru}" : L"{en}"));')
        # Only ROOTED-owned explanations are localized. Returned IDs, paths,
        # media types, HTTP statuses and OS-provided strings stay outside.
        shell = (SRC / "shell.cc").read_text(encoding="utf-8")
        errors = re.findall(r'BrowserLabels\(\)\("([^"]+)", "([^"]+)"\)', shell)
        self.assertEqual(len(errors), 9)
        for en, ru in errors:
            self.assertNotRegex(en, "[а-яА-ЯёЁ]")
            self.assertRegex(ru, "[а-яА-ЯёЁ]")
            checks.append(f'assert(std::string(labels("{en}","{ru}")) == (russian ? "{ru}" : "{en}"));')
        program = r'''
#include "browser_labels.h"
#include <cassert>
#include <map>
#include <vector>
#include <algorithm>
constexpr int MENU_ID_USER_FIRST = 1000;
template<class T> using CefRefPtr = T*;
struct CefMenuModel {
 std::map<int,std::wstring> names;
 std::map<int,bool> enabled;
 void AddItem(int id,const wchar_t* label){ assert(names.emplace(id,label).second); }
 void SetEnabled(int id,bool value){ enabled[id]=value; }
 void AddSeparator(){}
 void SetAccelerator(int,char,bool,bool,bool){}
};
struct FakeTabHost { FakeTabHost* GetHost(){return this;} bool IsAudioMuted(){return true;} };
struct Tab { int64_t id; FakeTabHost* browser; bool muted; };
struct RootedShell {
 std::vector<Tab> tabs_{{1,nullptr,false},{2,nullptr,true}};
 std::vector<int> closed_tabs_;
 bool incognito_=false;
 using TabIt=std::vector<Tab>::iterator;
 TabIt Find(int64_t id){return std::find_if(tabs_.begin(),tabs_.end(),[id](const Tab& t){return t.id==id;});}
 bool BuildTabContextMenu(int64_t,CefRefPtr<CefMenuModel>);
};
''' + IDS + '\n' + TABS + r'''
int main(int argc,char** argv) {
 assert(argc==2);
 RootedUi().Open(argv[1],false);
 RootedShell shell;
 for(const bool russian: {false,true,false}) {
  assert(RootedUi().SetLocale(russian ? "ru-RU" : "en-US"));
  const auto labels=BrowserLabels();
''' + '\n'.join(checks) + r'''
  const std::wstring selection=L"Настройки & $1 {n}";
  const auto search=labels.Search(selection,L"Engine");
  assert(selection==L"Настройки & $1 {n}");
  assert(search==(russian ? L"Искать «Настройки && $1 {n}» в Engine"
                          : L"Search Engine for “Настройки && $1 {n}”"));
  CefMenuModel a,b;
  assert(shell.BuildTabContextMenu(1,&a));
  assert(shell.BuildTabContextMenu(2,&b));
  assert(a.names.size()==9 && b.names.size()==9);
  assert(a.names.at(TabMenuClose)==(russian ? L"Закрыть" : L"Close"));
  assert(a.names.at(TabMenuMute)==(russian ? L"Отключить звук на вкладке" : L"Mute tab"));
  assert(b.names.at(TabMenuMute)==(russian ? L"Включить звук на вкладке" : L"Unmute tab"));
  assert(a.enabled.at(TabMenuCloseRight) && !b.enabled.at(TabMenuCloseRight));
  assert(!a.enabled.at(TabMenuReopen) && a.enabled.at(TabMenuNewWindow));
  assert(!shell.BuildTabContextMenu(12,&a));
 }
 shell.incognito_=true;
 CefMenuModel c;
 assert(shell.BuildTabContextMenu(1,&c));
 assert(!c.enabled.at(TabMenuNewWindow));
}
'''
        with tempfile.TemporaryDirectory() as work:
            base = Path(work)
            src = base / "labels.cc"
            src.write_text(program, encoding="utf-8")
            binary = base / ("labels.exe" if os.name == "nt" else "labels")
            subprocess.run([os.getenv("CXX", "g++"), "-std=c++17", "-Wall", "-Wextra",
                            "-Werror", "-I", str(SRC), str(src), "-o", str(binary)], check=True)
            profile = base / "empty"
            profile.mkdir()
            subprocess.run([str(binary), str(profile)], check=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
