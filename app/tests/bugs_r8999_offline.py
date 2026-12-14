"""BUGS-8.9.9.8 -> 8.9.9.9: static regression checks (no CEF, no network)."""
import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
read = lambda rel: (ROOT / rel).read_text(encoding="utf-8")


class Bugs8999(unittest.TestCase):
    def test_version(self):
        # 8.9.9.9 or any later build (the installer must see an upgrade).
        m = re.search(r'#define ROOTED_VERSION_STRING "(\d+)\.(\d+)\.(\d+)\.(\d+)"', read("src/version.h"))
        self.assertIsNotNone(m)
        self.assertGreaterEqual(tuple(map(int, m.groups())), (8, 9, 9, 9))

    def test_f1_ui_clients_never_open_native_popups(self):
        shell_h, panels, omnibox = read("src/shell.h"), read("src/panels.cc"), read("src/omnibox.cc")
        self.assertIn("ROOTED_UI_NO_NATIVE_POPUPS", shell_h)
        self.assertIn("ROOTED_UI_NO_NATIVE_POPUPS", panels)
        self.assertIn("ROOTED_UI_NO_NATIVE_POPUPS", omnibox)
        self.assertIn("openLinkAsTab", read("ui-source/ai.js"))

    def test_f2_media_in_chat(self):
        chat = read("ui-source/chat-view.js")
        self.assertNotIn('a.textContent = n.getAttribute("alt") || "Изображение";\n          a.rel', chat)
        self.assertIn('referrerPolicy = "no-referrer"', chat)
        self.assertIn("player.autoplay = false", chat)
        self.assertIn("img.dataset.zoomable", chat)
        source = json.loads(read("api/rooted-api.source.json"))
        tool = next(t for t in source["aiTools"] if t["name"] == "attachMedia")
        self.assertEqual(tool["parameters"]["required"], ["url"])
        self.assertIn('"attachMedia"', read("ui-source/api_contract.py"))
        self.assertIn('call.name === "attachMedia"', read("ui-source/ai.js"))
        shell = read("src/shell.cc")
        fetch = shell[shell.index("void AiMediaFetch("):shell.index("}  // namespace", shell.index("void AiMediaFetch("))]
        self.assertNotIn("ALLOW_STORED_CREDENTIALS", fetch.replace("UR_FLAG_ALLOW_STORED_CREDENTIALS is deliberately absent", ""))
        self.assertIn("REFERRER_POLICY_NO_REFERRER", fetch)
        self.assertIn("UR_FLAG_STOP_ON_REDIRECT", fetch)

    def test_e3_interface_scale(self):
        storage = read("src/storage.cc")
        self.assertRegex(storage, r'allowed=\{[^}]*"uiScale"')
        self.assertIn('key=="uiScale"', storage)
        self.assertIn('id="uiScale"', read("ui/settings.html"))
        for f in ("src/shell.cc", "src/panels.cc", "src/omnibox.cc", "src/tab_drag.cc"):
            self.assertNotRegex(read(f), r"\bGetDpiForWindow\(", f)
        self.assertIn("RootedUiZoomLevel", read("src/design.cc"))

    def test_e1_surfaces_and_e2_menu(self):
        self.assertIn('"surfaces"', read("src/design.cc"))
        self.assertIn("surfacesCss", read("ui-source/design-api.js"))
        self.assertIn('id="surf-opacity"', read("ui-source/design.html"))
        self.assertIn("set_surface_geometry(menu_browser_", read("src/shell.cc"))

    def test_c_and_d(self):
        self.assertIn('class="nav-toggle"', read("ui/settings.html"))
        self.assertIn("p6-modules-toolbar", read("ui/modules.html"))
        self.assertNotIn("import-trust", read("ui/import.html"))

    def test_a_b_choice_system(self):
        common = read("ui-source/common.js")
        self.assertIn("rooted-list", common)
        self.assertIn("window.RootedDate", common)
        self.assertIn("rp-choices", read("ui-source/palette.js"))

    def test_sidebar_logo_is_text_only(self):
        for page in ("ui/settings.html", "ui/data.html", "ui/modules.html"):
            html = read(page)
            self.assertIn('<span class="brand-word">Rooted</span>', html)
            self.assertNotIn('class="brand-mark"', html)
        self.assertNotIn('.brand-mark{display:grid', read("ui-source/ui-v2.css"))

    def test_chat_save_survives_short_file_locks(self):
        store, private = read("src/chat_store.cc"), read("src/private_store.h")
        self.assertIn("ReplaceWithRetry", private)
        self.assertIn("UniqueTemp", private)
        self.assertIn("ERROR_SHARING_VIOLATION", private)
        self.assertIn("RootedPrivate::ReplaceWithRetry(tmp,path,&error)", store)
        self.assertNotIn('tmp+=L".tmp";', store)
        self.assertNotIn("нет места или нет доступа", store)
        self.assertIn('"Не удалось записать диалог на диск (AIChats): "+WriteFailure()', store)
        ai = read("ui-source/ai.js")
        self.assertIn("setTimeout(r,1500));await persist(true,target);", ai)


if __name__ == "__main__":
    unittest.main()
