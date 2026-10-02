#!/usr/bin/env python3
"""Offline contracts of the Inno Setup installer (docs/INSTALLER-PLAN.md stages 2-7).

The installer itself compiles and runs only on Windows (scenario tests:
installer/tests/run-installer-tests.ps1, installer/tests/wine-tests.sh). These
checks keep installer/rooted.iss + installer/code/*.pas consistent with the
browser (version.h, installer_integration.cc, rooted_main.cc, import_wizard.cc),
the staging script and the safety rules, on any OS.
"""
from __future__ import annotations

import re
import sys
import unittest

unittest.TestCase.maxDiff = 200
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import stage_installer  # noqa: E402

INST = REPO / "installer"
ISS = (INST / "rooted.iss").read_text(encoding="utf-8")
CODE = {p.name: p.read_text(encoding="utf-8") for p in sorted((INST / "code").glob("*.pas"))}
ALL_CODE = "\n".join(CODE.values())
SRC = REPO / "app" / "src"
APP_GUID = "741C8885-F600-4765-9047-06E02EA8C63A"


def section(name: str) -> str:
    m = re.search(r"^\[" + name + r"\]\n(.*?)(?=^\[[A-Za-z]+\]\n|\Z)", ISS, re.S | re.M)
    return m.group(1) if m else ""


def entries(name: str) -> list[str]:
    """Logical lines of a section (continuations joined, comments/ISPP skipped)."""
    out, cur = [], ""
    for line in section(name).splitlines():
        if not cur and (not line.strip() or line.lstrip().startswith((";", "#"))):
            continue
        if line.rstrip().endswith("\\"):
            cur += line.rstrip()[:-1] + " "
            continue
        out.append(cur + line.strip())
        cur = ""
    return out


def isl_keys(lang: str) -> dict[str, str]:
    text = (INST / "lang" / f"{lang}.isl").read_text(encoding="utf-8-sig")
    keys = {}
    for line in text.splitlines():
        if "=" in line and not line.startswith((";", "[")):
            k, v = line.split("=", 1)
            keys[k.strip()] = v
    return keys


class Identity(unittest.TestCase):
    def test_app_id_is_permanent_and_braced(self):
        self.assertIn(f'#define AppIdGuid "{APP_GUID}"', ISS)
        # "{{" escapes one brace: the uninstall key must be {GUID}_is1 (bug found under Wine).
        self.assertRegex(ISS, r"(?m)^AppId=\{\{\{#AppIdGuid\}\}$")
        self.assertIn("'Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{' + AppIdGuid + '}_is1'", CODE["common.pas"])

    def test_defines_come_from_version_h(self):
        d = stage_installer.version_defines()
        h = (SRC / "version.h").read_text(encoding="utf-8")
        self.assertEqual(d["AppVersion"], re.search(r'ROOTED_VERSION_STRING "([^"]+)"', h).group(1))
        self.assertEqual(d["AppUserModelId"], re.search(r'ROOTED_APP_USER_MODEL_ID L"([^"]+)"', h).group(1))
        self.assertEqual(d["RegisteredAppName"], re.search(r'ROOTED_REGISTERED_APP_NAME L"([^"]+)"', h).group(1))
        self.assertEqual(d["ProfileSchema"], re.search(r"ROOTED_PROFILE_SCHEMA (\d+)", h).group(1))
        for name in ("AppVersion", "AppName", "AppPublisher", "AppUserModelId", "RegisteredAppName", "ProfileSchema"):
            self.assertIn("{#" + name + "}", ISS + ALL_CODE, name)

    def test_registration_matches_browser(self):
        integ = (SRC / "installer_integration.cc").read_text(encoding="utf-8")
        self.assertIn('L"Software\\\\Rooted\\\\Setup"', integ)
        self.assertIn('L"Software\\\\RegisteredApplications"', integ)
        self.assertIn('#define ClientKey "Software\\Clients\\StartMenuInternet\\Rooted"', ISS)
        # The browser treats ProgIDs starting with "Rooted" as «ROOTED is default».
        for pid in re.findall(r'#define ProgId(?:Html|Url) "([^"]+)"', ISS):
            self.assertTrue(pid.startswith("Rooted"), pid)
        self.assertIn('ms-settings:defaultapps?registeredAppUser={#RegisteredAppName}', ISS)
        # ProgID command: `rooted.exe -- "%1"` (RootedNormalizeLaunchArgument handles the value).
        self.assertIn('""" -- """"%1""""""', ISS)

    def test_handoff_values_are_the_ones_the_browser_reads(self):
        integ = (SRC / "installer_integration.cc").read_text(encoding="utf-8")
        written = set(re.findall(r"RegWrite(?:DWord|String)Value\(HKCU, Key, '(\w+)'", CODE["setup.pas"]))
        self.assertEqual(written, {"Pending", "ProfileReused", "TransferExtension", "ImportFrom"})
        for name in written:
            self.assertIn(f'L"{name}"', integ)

    def test_import_ids_are_supported_by_the_import_wizard(self):
        ids = re.search(r"BrowserIds = '([^']+)'", CODE["profile.pas"]).group(1).split(",")
        wizard = (SRC / "import_wizard.cc").read_text(encoding="utf-8")
        names = {"chrome": "Google/Chrome/User Data", "edge": "Microsoft/Edge/User Data",
                 "brave": "BraveSoftware/Brave-Browser/User Data", "vivaldi": "Vivaldi/User Data",
                 "opera": "Opera Software/Opera Stable", "firefox": "Mozilla/Firefox/Profiles"}
        for i in ids:
            self.assertIn(i, names, f"{i}: not importable by import_wizard.cc")
            self.assertIn(names[i], wizard, i)
            self.assertTrue(re.fullmatch(r"[a-z0-9-]{1,32}", i))

    def test_main_window_class_and_switches(self):
        main = (SRC / "rooted_main.cc").read_text(encoding="utf-8")
        self.assertIn('L"RootedMainWindow"', main)  # graceful WM_CLOSE target
        self.assertIn("'RootedMainWindow'", CODE["processes.pas"])
        self.assertIn("--rooted-uninstall-prepare", main)
        self.assertIn("'--rooted-uninstall-prepare'", CODE["uninstall.pas"])

    def test_profile_marker(self):
        integ = (SRC / "installer_integration.cc").read_text(encoding="utf-8")
        self.assertIn('L".rooted-profile"', integ)
        self.assertIn("'\\.rooted-profile'", CODE["profile.pas"])
        self.assertIn('\\"schema\\":', integ)
        self.assertIn("'\"schema\":'", CODE["profile.pas"])
        self.assertIn('\\"lastVersion\\":', integ)


class FilesAndCommit(unittest.TestCase):
    def test_program_files_go_through_pending_and_are_never_in_inno_log(self):
        files = entries("Files")
        self.assertGreaterEqual(len(files), 4)
        for e in files[:-1]:
            self.assertIn(r'DestDir: "{app}\{#PendingDir}', e)
            self.assertIn("uninsneveruninstall", e)
        last = files[-1]
        self.assertIn(r"install-manifest.txt", last)
        self.assertIn("AfterInstall: CommitPendingFiles", last)
        self.assertIn('DestDir: "{tmp}"', last)

    def test_stage_only_files_are_excluded(self):
        excl = re.search(r'Excludes: "([^"]+)"', section("Files")).group(1).split(",")
        for rel in (stage_installer.STAGE_MARKER, *stage_installer.MANIFEST_FILES, stage_installer.BUILD_ONLY.rstrip("/")):
            self.assertIn("\\" + rel.replace("/", "\\"), excl, rel)
        # Optional components are packed separately (Tasks) and excluded from the main set.
        self.assertIn(r"\runtime\node", excl)
        self.assertIn(r"\transfer-extension", excl)
        self.assertIn("'runtime\\node\\'", CODE["manifest.pas"])
        self.assertIn("'transfer-extension\\'", CODE["manifest.pas"])

    def test_nothing_registered_unless_the_commit_succeeded(self):
        for sec in ("Icons", "Registry", "Run"):
            for e in entries(sec):
                self.assertIn("Check: CommitOk", e, f"[{sec}] {e[:80]}")
        for macro in re.findall(r'"Root: HKA;[^\n]*', section("Registry")):
            self.assertIn("Check: CommitOk", macro)
        self.assertIn("function GetCustomSetupExitCode", CODE["setup.pas"])

    def test_shortcuts_are_removed_by_target_check_only(self):
        for e in entries("Icons"):
            self.assertIn("uninsneveruninstall", e)
            self.assertIn('AppUserModelID: "{#AppUserModelId}"', e)
            self.assertIn(r'IconFilename: "{app}\rooted-logo.ico"', e)
        self.assertIn("PathKey(ShortcutTarget(Lnk)) = PathKey(Exe)", CODE["integration.pas"])

    def test_registry_cleanup_is_exact(self):
        code = CODE["integration.pas"]
        code_lines = [l for l in ISS.splitlines() if not l.lstrip().startswith(";")]
        self.assertFalse([l for l in code_lines if "UserChoice" in l])
        for name, text in CODE.items():
            if "UserChoice" in text:
                # read-only: only RegQueryStringValue may touch it
                for line in text.splitlines():
                    if "UserChoice" in line:
                        self.assertNotRegex(line, r"RegWrite|RegDelete", name)
        self.assertIn("DeleteValueLogged('Software\\RegisteredApplications', RegisteredAppName", code)
        self.assertIn("DeleteValueLogged(Key, ProgIdHtml", code)
        self.assertNotRegex(ALL_CODE, r"RegDeleteKeyIncludingSubkeys\(HK\w+, 'Software\\\\Classes\\\\\.")

    def test_no_recursive_delete_of_install_dir(self):
        self.assertNotRegex(ALL_CODE, r"\bDelTree\(")
        self.assertNotRegex(ISS, r"(?m)^Type: (filesandordirs|files);")
        self.assertIn("Type: dirifempty", section("UninstallDelete"))
        # DeleteTreeNoFollow only for our pending/backup work dirs and the marked profile.
        callers = re.findall(r"(?<!function )DeleteTreeNoFollow\((\w+),", ALL_CODE)
        self.assertEqual(sorted(set(c.strip() for c in callers)), ["Dir", "Full", "ProfileDir"])

    def test_silent_runs_never_block_on_a_message_box(self):
        for name in ("setup.pas", "uninstall.pas"):
            for line in CODE[name].splitlines():
                if re.search(r"(?<!Suppressible)MsgBox\(", line):
                    self.fail(f"{name}: plain MsgBox blocks /VERYSILENT runs: {line.strip()}")
        self.assertIn("if Interactive and (MsgBox(", CODE["processes.pas"])


class Texts(unittest.TestCase):
    def test_every_message_exists_in_both_languages(self):
        used = set(re.findall(r"CustomMessage\('(\w+)'\)", ALL_CODE)) | set(re.findall(r"\{cm:(\w+)\}", ISS))
        ru, en = isl_keys("ru"), isl_keys("en")
        self.assertEqual(set(ru), set(en), "ru.isl and en.isl differ")
        self.assertFalse(used - set(ru), f"missing texts: {sorted(used - set(ru))}")
        self.assertFalse(set(ru) - used, f"unused texts: {sorted(set(ru) - used)}")

    def test_format_arguments_match(self):
        ru, en = isl_keys("ru"), isl_keys("en")
        for k in ru:
            self.assertEqual(sorted(set(re.findall(r"%\d", ru[k]))), sorted(set(re.findall(r"%\d", en[k]))), k)

    def test_isl_files_are_utf8_with_bom(self):
        for lang in ("ru", "en"):
            self.assertTrue((INST / "lang" / f"{lang}.isl").read_bytes().startswith(b"\xef\xbb\xbf"), lang)


class Pascal(unittest.TestCase):
    def test_no_braces_inside_brace_comments(self):
        # «{app}» inside a { } comment ends the comment early (compile error found under Wine).
        for name, text in CODE.items():
            depth, in_str = 0, False
            for i, ch in enumerate(text):
                if ch == "'" and not depth:
                    in_str = not in_str
                elif not in_str and ch == "{":
                    self.assertEqual(depth, 0, f"{name}: nested brace at offset {i}")
                    depth += 1
                elif not in_str and ch == "}" and depth:
                    depth -= 1

    def test_reserved_words_not_used_as_identifiers(self):
        for name, text in CODE.items():
            self.assertNotRegex(text, r"(?im)^\s*(export|cancel)\s*[,:]", name)

    def test_includes_exist(self):
        for inc in re.findall(r'#include "code\\(\w+\.pas)"', ISS):
            self.assertIn(inc, CODE)
        self.assertEqual(len(re.findall(r'#include "code\\', ISS)), len(CODE))


class Tests(unittest.TestCase):
    def test_windows_and_wine_matrices_cover_the_plan(self):
        ps = (INST / "tests" / "run-installer-tests.ps1").read_text(encoding="utf-8")
        sh = (INST / "tests" / "wine-tests.sh").read_text(encoding="utf-8")
        for t in ("Fresh", "UninstallKeep", "ReinstallReuse", "DryRun", "UpgradeRunning", "Downgrade", "ModifyRepair",
                  "CommitFailure", "CleanProfileAndDelete", "ForbiddenDirs", "KilledMidway", "AllUsers"):
            self.assertIn(f"function T-{t}", ps)
            snake = re.sub(r"(?<!^)([A-Z])", r"_\1", t).lower()
            self.assertIn(f"t_{snake}()", sh)

    def test_ci_workflow_template(self):
        # The template is moved to .github/workflows/ to enable it; check whichever exists.
        live = REPO / ".github" / "workflows" / "installer.yml"
        yml = (live if live.is_file() else REPO / "tools" / "ci" / "installer.yml").read_text(encoding="utf-8")
        # Steps live in tools/ci/installer-ci.ps1 (the workflow only calls it).
        yml += (REPO / "tools" / "ci" / "installer-ci.ps1").read_text(encoding="utf-8")
        cmake = (REPO / "app" / "CMakeLists.txt").read_text(encoding="utf-8")
        cef = re.search(r"CEF_DIST: (\S+)", yml).group(1)
        self.assertIn(cef, cmake, "CI downloads a different CEF than app/CMakeLists.txt uses")
        self.assertIn("runs-on: windows-latest", yml)
        self.assertIn("run-installer-tests.ps1", yml)
        self.assertIn(".sha256", yml)


if __name__ == "__main__":
    unittest.main()
