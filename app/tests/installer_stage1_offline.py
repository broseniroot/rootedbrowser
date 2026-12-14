#!/usr/bin/env python3
"""Installer stage 1 (docs/INSTALLER-PLAN.md §10): browser-side integration,
custom logo, staging script and path-safety rules. Offline, no Windows build."""
from __future__ import annotations

import hashlib
import io
import json
import re
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

APP = Path(__file__).resolve().parents[1]
REPO = APP.parent
sys.path.insert(0, str(REPO / "tools"))
import installer_paths as paths  # noqa: E402
import make_icons  # noqa: E402
import stage_installer  # noqa: E402


def text(rel: str) -> str:
    return (APP / rel).read_text(encoding="utf-8")


class BrowserSide(unittest.TestCase):
    def test_versioninfo_from_version_h(self):
        rc, ver = text("rooted.rc"), text("src/version.h")
        self.assertIn('#include "src/version.h"', rc)
        self.assertIn("VS_VERSION_INFO VERSIONINFO", rc)
        for field in ("CompanyName", "FileDescription", "FileVersion", "ProductName", "ProductVersion", "OriginalFilename"):
            self.assertIn(f'VALUE "{field}"', rc)
        self.assertIn("ROOTED_VERSION_MAJOR,ROOTED_VERSION_MINOR,ROOTED_VERSION_PATCH,ROOTED_VERSION_BUILD", rc)
        self.assertNotRegex(ver, r"(?m)^#pragma once", "rc.exe preprocesses version.h: use an include guard")
        self.assertEqual(stage_installer.version(), re.search(r'ROOTED_VERSION_STRING "([^"]+)"', ver).group(1))
        self.assertIn('1 ICON "rooted-logo.ico"', rc)
        self.assertIn('2 ICON "rooted.ico"', rc)
        cmake = text("CMakeLists.txt")
        self.assertIn('make_icons.py"\n          --decode "${CMAKE_CURRENT_SOURCE_DIR}/rooted-logo.ico"', cmake)
        self.assertIn("/app/rooted-logo.ico", (REPO / ".gitignore").read_text(encoding="utf-8"))

    def test_launch_argument_and_switches(self):
        main = text("src/rooted_main.cc")
        self.assertEqual(main.count("RootedNormalizeLaunchArgument("), 2, "second instance + first instance")
        self.assertIn('L"--rooted-uninstall-prepare"', main)
        self.assertLess(main.index("--rooted-uninstall-prepare"), main.index("CefExecuteProcess"), "before any CEF init")
        integ = text("src/installer_integration.cc")
        self.assertIn("UrlCreateFromPathW", integ)
        self.assertIn("is_regular_file", integ, "only existing files become file:///")
        self.assertIn('DeleteList(ROOTED_APP_USER_MODEL_ID)', integ)
        self.assertIn('ROOTED_APP_USER_MODEL_ID L"Rooted.Browser"', text("src/version.h"))
        self.assertIn('L"Rooted.Browser"', text("src/jumplist.cc"))

    def test_profile_marker_and_handoff(self):
        main, integ = text("src/rooted_main.cc"), text("src/installer_integration.cc")
        self.assertLess(main.index("RootedStorage::SetDataDir(GetRootedDataDir());"), main.index("RootedWriteProfileMarker(GetRootedDataDir());"))
        self.assertIn('L".rooted-profile"', integ)
        self.assertIn('"{\\"product\\":\\"ROOTED\\",\\"schema\\":"', integ)
        self.assertIn('L"Software\\\\Rooted\\\\Setup"', integ)
        # consumed once: every value deleted after reading
        self.assertIn('for (const wchar_t* name : {L"Pending", L"ProfileReused", L"TransferExtension", L"ImportFrom"}) ::RegDeleteValueW', integ)
        self.assertIn("if (h.profile_reused) { h.import_from.clear(); h.transfer_extension = false; }", integ)
        self.assertIn("!setup_handoff.profile_reused", main)
        pages = text("ui-source/pages.js")
        self.assertIn('R.json({cmd:"setupHandoff"})', pages)
        self.assertIn('R.json({cmd:"setupHandoffDone"})', pages)

    def test_default_browser_settings(self):
        shell, integ = text("src/shell.cc"), text("src/installer_integration.cc")
        self.assertIn('cmd=="defaultBrowserState"', shell)
        self.assertIn("shell_->IsAI(browser)||(setup?!import_page:!settings_page)", shell, "user pages only")
        self.assertIn("QueryCurrentDefault(L\"https\", AT_URLPROTOCOL", integ)
        self.assertIn("ms-settings:defaultapps?registeredAppUser=", integ)
        self.assertNotIn("UserChoice", integ, "never write the protected UserChoice")
        html = text("ui/settings.html")
        self.assertIn('id="defaultBrowserRow"', html)
        self.assertIn('id="defaultBrowserOpen"', html)
        self.assertIn('case "defaultBrowserState"', text("ui-source/preview.js"))

    def test_mcp_bundled_node(self):
        mcp = text("src/mcp.cc")
        self.assertIn('/ L"runtime" / L"node"', mcp)
        self.assertLess(mcp.index("BundledNodeDir();\n    if (!bundled.empty())"), mcp.index("SearchPathW(nullptr, command.c_str()"), "bundled first, then PATH")
        self.assertIn('env[L"npm_config_cache"] = RootedStorage::DataDir() + L"\\\\mcp\\\\npm-cache"', mcp)
        self.assertIn('env[L"PATH"] = bundled', mcp)

    def test_shortcut_icons(self):
        main, integ, jl = text("src/rooted_main.cc"), text("src/installer_integration.cc"), text("src/jumplist.cc")
        self.assertIn("RootedUpdateShortcutIcons(pinnedIcon)", main)
        self.assertIn("FOLDERID_Programs", integ)
        self.assertIn("FOLDERID_Desktop", integ)
        self.assertIn("_wcsicmp(target, exe.c_str()) == 0", integ, "only shortcuts to this exe")
        self.assertNotIn("link->SetIconLocation(exe.c_str(), 0);", jl, "Start menu shortcut used the static exe icon")
        self.assertIn("MAKEINTRESOURCEW(2)", main, "runtime tints the untinted master")
        cmake = text("CMakeLists.txt")
        self.assertIn("src/installer_integration.cc", cmake)


class Logo(unittest.TestCase):
    def test_icon_up_to_date_and_sizes(self):
        from PIL import Image
        self.assertEqual(make_icons.main(["--check"]), 0)
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "logo.ico"
            self.assertEqual(make_icons.main(["--decode", str(out)]), 0)
            with Image.open(out) as icon:
                sizes = sorted(icon.info["sizes"])
        self.assertEqual(sizes, [(s, s) for s in make_icons.SIZES])
        # the master stays the untinted artwork (dark square)
        with Image.open(APP / "rooted.ico") as master:
            master.size = (32, 32)
            r, g, b, a = master.convert("RGBA").getpixel((16, 4))
        self.assertLess(max(r, g, b), 60)

    def test_32px_matches_runtime_recipe(self):
        img = make_icons.render(32)
        self.assertEqual(img.getpixel((0, 0))[3], 0, "outside the rounded square is transparent")
        self.assertEqual(img.getpixel((2, 2))[3], 0, "corner cut like the C++ mask")
        r, g, b, a = img.getpixel((16, 4))
        self.assertEqual(a, 255)
        # opaque master pixel -> fg*0.78 + lum*0.22, so it is close to the fg
        for c, f in zip((r, g, b), make_icons.DEFAULT_FG):
            self.assertLessEqual(abs(c - int(f * 0.78)), int(255 * 0.22) + 1)


class PathRules(unittest.TestCase):
    F = paths.KnownFolders()

    def verdict(self, p, **kw):
        return paths.check_install_dir(p, self.F, **kw)

    def test_defaults_allowed(self):
        self.assertTrue(self.verdict(r"C:\Users\user\AppData\Local\Programs\Rooted").ok)
        self.assertTrue(self.verdict(r"C:\Program Files\Rooted").ok)
        self.assertTrue(self.verdict(r"D:\Apps\Rooted").ok)

    def test_forbidden(self):
        for p, reason in [(r"D:\\", "drive_root"), ("C:", "drive_root"), (r"C:\Windows\Rooted", "protected_tree"),
                          (r"C:\Program Files", "system_folder"), (r"C:\ProgramData", "system_folder"),
                          (r"C:\Users", "system_folder"), (r"C:\Users\user", "system_folder"),
                          (r"C:\Users\user\Desktop", "protected_tree"), (r"c:\users\USER\documents\x", "protected_tree"),
                          (r"C:\Users\user\Downloads\Rooted", "protected_tree"), (r"C:\Users\user\OneDrive", "system_folder"),
                          (r"C:\Users\user\AppData\Local", "system_folder"),
                          (r"C:\Users\user\AppData\Local\Rooted", "protected_tree"),
                          (r"C:\Users\user\AppData\Local\Rooted\bin", "protected_tree"),
                          (r"\\server\share\Rooted", "network_path"), ("Rooted", "not_absolute"),
                          (r"C:\Apps\..\Windows", "protected_tree"), (r"C:\bad|name", "invalid_characters")]:
            v = self.verdict(p)
            self.assertFalse(v.ok, p)
            self.assertEqual(v.reason, reason, p)

    def test_nonempty_foreign_folder_gets_subfolder(self):
        v = self.verdict(r"D:\Apps", exists=lambda p: True, is_empty_dir=lambda p: False)
        self.assertTrue(v.ok)
        self.assertTrue(v.adjusted)
        self.assertEqual(v.path, r"D:\Apps\Rooted")
        own = self.verdict(r"D:\Apps\Rooted", exists=lambda p: True, is_empty_dir=lambda p: False, has_install_marker=lambda p: True)
        self.assertEqual((own.ok, own.adjusted, own.path), (True, False, r"D:\Apps\Rooted"))
        # A non-empty drive root becomes X:\Rooted, which is fine.
        self.assertTrue(self.verdict("D:\\", exists=lambda p: True, is_empty_dir=lambda p: False).ok)
        # A folder named Rooted with leftovers (user files after an uninstall) is reused as is.
        left = self.verdict(r"D:\Apps\Rooted", exists=lambda p: True, is_empty_dir=lambda p: False)
        self.assertEqual((left.ok, left.adjusted, left.path), (True, False, r"D:\Apps\Rooted"))
        # Re-check before copying (no adjusting any more): a foreign folder is refused.
        late = self.verdict(r"D:\Apps", exists=lambda p: True, is_empty_dir=lambda p: False, allow_adjust=False)
        self.assertEqual((late.ok, late.reason), (False, "foreign_folder"))

    def test_more_shell_folders(self):
        for p, reason in [(r"C:\Users\user\AppData\Local\Programs", "system_folder"), (r"C:\Users\Public", "system_folder"),
                          (r"C:\Users\Public\Desktop\Rooted", "protected_tree"),
                          (r"C:\Users\Public\Documents\Rooted", "protected_tree"),
                          (r"C:\Users\user\AppData\Roaming\Microsoft\Rooted", "protected_tree")]:
            v = self.verdict(p)
            self.assertEqual((v.ok, v.reason), (False, reason), p)
        self.assertTrue(self.verdict(r"C:\Users\user\AppData\Roaming\Rooted").ok)

    def test_reparse_points_refused(self):
        links = {paths.key(r"D:\Link")}
        v = self.verdict(r"D:\Link\Rooted", exists=lambda p: paths.key(p) in links | {paths.key("D:\\")}, is_reparse=lambda p: paths.key(p) in links)
        self.assertEqual((v.ok, v.reason), (False, "reparse_point"))

    def test_uninstall_only_manifest_inside_install_dir(self):
        root = r"C:\Users\user\AppData\Local\Programs\Rooted"
        entries = [r"rooted.exe", r"locales\ru.pak", r"runtime\node\node.exe", r"..\..\Rooted\Login Data",
                   r"C:\Windows\notepad.exe", r"\abs.txt", r"ui\Link\x.html", r"gone.dll"]
        links = {paths.key(root + r"\ui\Link")}
        missing = {paths.key(root + r"\gone.dll")}
        plan = paths.plan_uninstall(root, entries, marker_guid="{ABC}", expected_guid="{abc}",
                                    is_reparse=lambda p: paths.key(p) in links, exists=lambda p: paths.key(p) not in missing)
        self.assertEqual(plan.delete, [root + r"\rooted.exe", root + r"\locales\ru.pak", root + r"\runtime\node\node.exe"])
        reasons = dict(plan.skipped)
        self.assertEqual(reasons[r"..\..\Rooted\Login Data"], "outside_install_dir")
        self.assertEqual(reasons[r"C:\Windows\notepad.exe"], "absolute_entry")
        self.assertEqual(reasons[r"\abs.txt"], "absolute_entry")
        self.assertEqual(reasons[r"ui\Link\x.html"], "reparse_point")
        self.assertEqual(reasons["gone.dll"], "missing")
        self.assertEqual(plan.dirs, [root + r"\runtime\node", root + r"\locales", root + r"\runtime"])
        for d in plan.dirs:
            self.assertTrue(paths.is_within(d, root))

    def test_uninstall_marker_mismatch_deletes_nothing(self):
        plan = paths.plan_uninstall(r"D:\Rooted", ["rooted.exe"], marker_guid="{OTHER}", expected_guid="{ABC}")
        self.assertEqual(plan.delete, [])
        self.assertEqual(plan.skipped, [("rooted.exe", "marker_mismatch")])


class Staging(unittest.TestCase):
    def fake_build(self, root: Path) -> Path:
        build = root / "build"
        for rel in stage_installer.REQUIRED + ["d3dcompiler_47.dll", "vk_swiftshader_icd.json", "locales/de.pak", "rooted.pdb", "debug.log"]:
            p = build / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(rel.encode())
        return build

    def fake_node(self, root: Path) -> tuple[Path, dict]:
        name = "node-v24.21.0-win-x64"
        z = root / (name + ".zip")
        with zipfile.ZipFile(z, "w") as f:
            for rel in ["node.exe", "npx.cmd", "npm.cmd", "LICENSE", "node_modules/npm/package.json"]:
                f.writestr(f"{name}/{rel}", rel)
        pin = {"node": {"version": "24.21.0", "archive": z.name, "sha256": hashlib.sha256(z.read_bytes()).hexdigest()}}
        pin_file = root / "pin.json"
        pin_file.write_text(json.dumps(pin), encoding="utf-8")
        return z, pin_file

    def test_pin_is_real_lts(self):
        pin = json.loads((REPO / "tools/installer-runtime.json").read_text(encoding="utf-8"))["node"]
        self.assertRegex(pin["sha256"], r"^[0-9a-f]{64}$")
        self.assertEqual(pin["archive"], f"node-v{pin['version']}-win-x64.zip")

    def test_stage_full(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = self.fake_build(root)
            z, pin_file = self.fake_node(root)
            out = root / "stage"
            with mock.patch.object(stage_installer, "RUNTIME_PIN", pin_file):
                manifest = stage_installer.stage(build, out, z)
            names = {f["path"] for f in manifest["files"]}
            self.assertIn("rooted.exe", names)
            self.assertIn(r"runtime\node\node.exe", names)
            self.assertIn(r"transfer-extension\manifest.json", names)
            self.assertIn(r"locales\de.pak", names)
            self.assertIn(r"licenses\node-LICENSE.txt", names)
            for name, source in [
                ("rooted-LICENSE.txt", REPO / "LICENSE"),
                ("markdown-it-LICENSE.txt", APP / "ui-source/vendor/markdown-it.LICENSE"),
                ("Inter-LICENSE.txt", APP / "ui-source/assets/Inter-LICENSE.txt"),
                ("cef-LICENSE.txt", APP / "licenses/cef-LICENSE.txt"),
                ("chromium-LICENSE.txt", APP / "licenses/chromium-LICENSE.txt"),
                ("node-LICENSE.txt", out / "runtime/node/LICENSE"),
            ]:
                self.assertIn("licenses\\" + name, names)
                self.assertEqual((out / "licenses" / name).read_bytes(), source.read_bytes())
            self.assertIn("rooted-logo.ico", names)
            self.assertNotIn("rooted.pdb", names)
            self.assertNotIn("debug.log", names)
            self.assertNotIn(stage_installer.STAGE_MARKER, names)
            on_disk = json.loads((out / "installer/install-manifest.json").read_text(encoding="utf-8"))
            self.assertEqual(on_disk, manifest)
            for entry in manifest["files"]:
                data = (out / entry["path"].replace("\\", "/")).read_bytes()
                self.assertEqual((len(data), hashlib.sha256(data).hexdigest()), (entry["size"], entry["sha256"]))
            # every manifest entry is safe for the uninstaller
            plan = paths.plan_uninstall(r"D:\Rooted", paths.manifest_relpaths(manifest), marker_guid="g", expected_guid="g")
            self.assertEqual(len(plan.delete), len(manifest["files"]))
            # re-stage needs --clean, and --clean only wipes a marked folder
            with mock.patch.object(stage_installer, "RUNTIME_PIN", pin_file):
                with self.assertRaises(stage_installer.StageError):
                    stage_installer.stage(build, out, z)
                stage_installer.stage(build, out, z, clean=True)
            foreign = root / "foreign"
            foreign.mkdir()
            (foreign / "keep.txt").write_text("user file")
            with mock.patch.object(stage_installer, "RUNTIME_PIN", pin_file):
                with self.assertRaises(stage_installer.StageError):
                    stage_installer.stage(build, foreign, z, clean=True)
            self.assertTrue((foreign / "keep.txt").is_file())

    def test_sdk_and_optional_host_notices(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = self.fake_build(root)
            for host, _, _ in stage_installer.HOST_NOTICES:
                (build / host).write_bytes(b"fixture")
            sdk = root / "sdk"
            sdk.mkdir()
            for name in ("LICENSE.txt", "CREDITS.html"):
                (sdk / name).write_text("SDK " + name)
            out = root / "stage"
            manifest = stage_installer.stage(build, out, None, cef_root=sdk, allow_no_node=True)
            notices = {name: source for _, source, name in stage_installer.HOST_NOTICES}
            notices.update({"cef-LICENSE.txt": sdk / "LICENSE.txt", "cef-CREDITS.html": sdk / "CREDITS.html"})
            names = {entry["path"] for entry in manifest["files"]}
            for name, source in notices.items():
                self.assertIn("licenses\\" + name, names)
                self.assertEqual((out / "licenses" / name).read_bytes(), source.read_bytes())
            manifest["files"] = [item for item in manifest["files"] if not item["path"].startswith("licenses\\")]
            problems = stage_installer.check_complete(out, manifest, require_node=False)
            for name in ("cef-LICENSE.txt", "chromium-LICENSE.txt", "codec-THIRD-PARTY-NOTICES.txt", "stt-THIRD-PARTY-NOTICES.txt"):
                self.assertIn("missing: licenses/" + name, problems)

    def test_stage_rejects_bad_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = self.fake_build(root)
            z, pin_file = self.fake_node(root)
            (build / "libcef.dll").unlink()
            with mock.patch.object(stage_installer, "RUNTIME_PIN", pin_file):
                with self.assertRaisesRegex(stage_installer.StageError, "libcef.dll"):
                    stage_installer.stage(build, root / "o1", z)
            build = self.fake_build(root / "b2")
            with zipfile.ZipFile(z, "a") as f:
                f.writestr("node-v24.21.0-win-x64/extra.txt", "tampered")
            with mock.patch.object(stage_installer, "RUNTIME_PIN", pin_file):
                with self.assertRaisesRegex(stage_installer.StageError, "SHA-256 mismatch"):
                    stage_installer.stage(build, root / "o2", z)
                with self.assertRaisesRegex(stage_installer.StageError, "node-zip is required"):
                    stage_installer.stage(build, root / "o3", None)
            evil = root / "node-v24.21.0-win-x64.zip"
            with zipfile.ZipFile(evil, "w") as f:
                f.writestr("node-v24.21.0-win-x64/../../escape.txt", "x")
            pin = {"node": {"version": "24.21.0", "archive": evil.name, "sha256": hashlib.sha256(evil.read_bytes()).hexdigest()}}
            pin_file.write_text(json.dumps(pin), encoding="utf-8")
            with mock.patch.object(stage_installer, "RUNTIME_PIN", pin_file):
                with self.assertRaisesRegex(stage_installer.StageError, "unsafe archive member"):
                    stage_installer.stage(build, root / "o4", evil)
            self.assertFalse((root / "escape.txt").exists())


if __name__ == "__main__":
    unittest.main(verbosity=1)
