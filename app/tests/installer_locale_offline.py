#!/usr/bin/env python3
"""Static checks for Inno Setup languages and message templates. No registry or user profiles."""
from __future__ import annotations

from pathlib import Path
import re
import unittest

INSTALLER = Path(__file__).resolve().parents[2] / "installer"
SCRIPT = (INSTALLER / "rooted.iss").read_text(encoding="utf-8-sig")
PASCAL = {p.name: p.read_text(encoding="utf-8-sig") for p in (INSTALLER / "code").glob("*.pas")}


def section(name: str) -> list[str]:
    block = re.search(rf"^\[{name}\]\n(.*?)(?=^\[|\Z)", SCRIPT, re.M | re.S)
    if not block:
        raise AssertionError(f"Missing [{name}]")
    return [s for line in block[1].splitlines() if (s := line.strip()) and not s.startswith((";", "#"))]


class LanguageSelection(unittest.TestCase):
    def test_interactive_picker_and_fresh_default(self):
        # Inno's "none" chooses the first language regardless of Windows UI
        # language. "auto" would hide the dialog on a matching Windows locale.
        for key, value in (("ShowLanguageDialog", "yes"), ("LanguageDetectionMethod", "none"),
                           ("UsePreviousLanguage", "yes")):
            with self.subTest(directive=key):
                values = [line.split("=", 1)[1].strip().lower() for line in section("Setup")
                          if line.partition("=")[0].strip().lower() == key.lower()]
                self.assertEqual(values, [value])

    def test_installer_language_files(self):
        # Keep /LANG=en and /LANG=ru stable for existing deployment scripts.
        self.assertEqual(section("Languages"), [
            r'Name: "en"; MessagesFile: "compiler:Default.isl,lang\en.isl"',
            r'Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl,lang\ru.isl"',
        ])
        for lang in ("en", "ru"):
            self.assertTrue((INSTALLER / "lang" / f"{lang}.isl").is_file())

    def test_language_choice_does_not_set_browser_locale(self):
        # The installer's selection belongs to Inno. The browser is responsible
        # for its own first-run language and existing profile preferences.
        handoff = PASCAL["setup.pas"].split("procedure WriteHandoff;", 1)[1].split("\nend;", 1)[0]
        fields = re.findall(r"RegWrite\w+Value\(HKCU, Key, '(\w+)'", handoff)
        self.assertEqual(set(fields), {"Pending", "ProfileReused", "TransferExtension", "ImportFrom"})
        self.assertNotRegex(handoff, r"(?i)ActiveLanguage|\{language\}")
        self.assertNotRegex(SCRIPT + "\n".join(PASCAL.values()), r"(?i)ui-locale\.txt|--lang(?:uage)?=")


def messages(lang: str) -> dict[str, str]:
    lines = (INSTALLER / "lang" / f"{lang}.isl").read_text(encoding="utf-8-sig").splitlines()
    entries = [s for s in lines if s and not s.startswith(";")]
    if entries[0] != "[CustomMessages]":
        raise AssertionError(f"Missing [CustomMessages] in {lang}.isl")
    catalog = {}
    for line in entries[1:]:
        key, sep, value = line.partition("=")
        if not (re.fullmatch(r"[A-Za-z]\w*", key) and sep and value.strip() == value and value):
            raise AssertionError(f"Malformed {lang} entry: {line}")
        if key.casefold() in {k.casefold() for k in catalog}:
            raise AssertionError(f"Duplicate {lang} message: {key}")
        catalog[key] = value
    return catalog


def preview(template: str, *args: str) -> str:
    """Text-only fixture for the subset of Inno formatting used here."""
    return re.sub(r"%([1-9])", lambda m: args[int(m[1]) - 1], template.replace("%n", "\n"))


class InstallerMessages(unittest.TestCase):
    catalogs = {lang: messages(lang) for lang in ("en", "ru")}

    def test_translated_templates_and_argument_counts_at_call_sites(self):
        code = "\n".join(PASCAL.values())
        keys = set(re.findall(r"CustomMessage\('(\w+)'\)", code)) | set(re.findall(r"\{cm:(\w+)\}", SCRIPT))
        # These calls use simple positional arguments (no nested commas).
        calls = re.findall(r"FmtMessage\(CustomMessage\('(\w+)'\), \[(.*?)\]\)", code)
        self.assertEqual(len(calls), code.count("FmtMessage(CustomMessage("))
        counts = {}
        for key, args in calls:
            count = len(args.split(","))
            self.assertEqual(counts.setdefault(key, count), count, key)
        for lang, catalog in self.catalogs.items():
            self.assertEqual(keys, set(catalog))
            for key, value in catalog.items():
                with self.subTest(lang=lang, key=key):
                    self.assertEqual(bool(re.search("[А-Яа-яЁё]", value)), lang == "ru")
                    cleaned = value.replace("%LOCALAPPDATA%", "")
                    self.assertNotRegex(cleaned, r"\ufffd|%(?![1-9](?!\d)|n)")
                    expected = [f"%{i + 1}" for i in range(counts.get(key, 0))]
                    self.assertCountEqual(re.findall(r"%[1-9]", value), expected)

    def test_profile_choices_do_not_contradict_default_or_backup(self):
        # ProfileNewer defaults to a new profile. Do not also recommend reuse.
        self.assertIn("if ProfileNewer then\n    ProfilePage.SelectedValueIndex := 1", PASCAL["setup.pas"])
        for lang, catalog in self.catalogs.items():
            with self.subTest(lang=lang):
                self.assertIn(r"%LOCALAPPDATA%\Rooted", catalog["WelcomeFresh"])
                self.assertRegex(catalog["WelcomeFresh"], r"browser language|Язык браузера")
                self.assertNotRegex(catalog["ProfileContinue"], r"(?i)recommend|рекоменд")
                self.assertRegex(catalog["ProfileNewer"], r"(?i)recommend|рекоменд")
                self.assertIn("Rooted.backup-", catalog["ReadyDataClean"])
                self.assertIn("ROOTED", catalog["ImportSubtitle"])
                self.assertRegex(catalog["ImportSubtitle"], r"confirm|подтверд")
                self.assertIn("Windows", catalog["OpenDefaultsNow"])
                self.assertRegex(catalog["OpenDefaultsNow"], r"^Open |^Открыть ")

    def test_preview_preserves_paths_versions_and_names(self):
        profile = r"C:\Users\Demo User\AppData\Local\Rooted"
        first = r"D:\Пример 100%\%2"
        second = first + r"\Rooted"
        cases = {
            "WelcomeUpgrade": ("1.0.0.4", "1.0.0.5"),
            "DowngradeWarn": ("1.0.0.6", "1.0.0.5"),
            "ReadyDataReuse": (profile,),
            "ProfileBackupFailed": (profile,),
            "DirAdjusted": (first, second),
            "ReadyImport": ("Mozilla Firefox",),
            "PrefetchStatus": ("@example/demo",),
            "UnDeleteInfo": (profile, "< 1"),
            "UnDryRunDone": (r"C:\Demo Folder\RootedUninstall-preview.log",),
        }
        for lang, catalog in self.catalogs.items():
            for key, args in cases.items():
                with self.subTest(lang=lang, key=key):
                    text = preview(catalog[key], *args)
                    self.assertNotIn("%n", text)
                    self.assertIn(args[0], text)
                    if len(args) == 2:
                        self.assertIn(args[1], text.split(args[0], 1)[1])

    def test_copy_errors_reach_both_the_dialog_and_the_summary(self):
        setup = PASCAL["setup.pas"]
        # Only localize the four failure reasons. The original exception is
        # rethrown during rollback and passed through CommitError as data.
        calls = re.findall(r"RaiseException\((.*?)\);", setup)
        self.assertCountEqual(calls, [
            "FmtMessage(CustomMessage('CommitMoveFailed'), [Src, Dst])",
            "CustomMessage('CommitMissingManifest')",
            "FmtMessage(CustomMessage('CommitMissingFile'), [NewM.Paths[I]])",
            "FmtMessage(CustomMessage('CommitLink'), [Rel])",
            "GetExceptionMessage",
        ])
        self.assertIn("CommitError := GetExceptionMessage;", setup)
        fmt = "FmtMessage(CustomMessage('CommitFailed'), [CommitError])"
        self.assertIn("SuppressibleMsgBox(" + fmt, setup)
        self.assertIn("WizardForm.FinishedLabel.Caption := " + fmt, setup)
        for lang, catalog in self.catalogs.items():
            src, dst = r"D:\Demo Files\%2\Пример.tmp", r"D:\ROOTED\Пример.dll"
            with self.subTest(lang=lang):
                detail = preview(catalog["CommitMoveFailed"], src, dst)
                text = preview(catalog["CommitFailed"], detail)
                self.assertIn(src, text)
                self.assertIn(dst, text.split(src, 1)[1])

    def test_uninstall_buttons_and_explicit_consent(self):
        uninstall = PASCAL["uninstall.pas"]
        self.assertIn("DataKeep.Checked := True;", uninstall)
        self.assertIn("UnDeleteData := Result and DataDelete.Checked and DataConfirm.Checked;", uninstall)
        self.assertIn("DataOk.Caption := SetupMessage(msgButtonNext);", uninstall)
        self.assertIn("CancelBtn.Caption := SetupMessage(msgButtonCancel);", uninstall)
        # The optional button only opens ROOTED. It does not export anything.
        self.assertIn("ExportBtn.OnClick := @OpenExportClick;", uninstall)
        for lang, catalog in self.catalogs.items():
            with self.subTest(lang=lang):
                self.assertEqual(catalog["UnExport"], "Open ROOTED" if lang == "en" else "Открыть ROOTED")
                self.assertRegex(catalog["UnKeep"], r"recommended|рекомендуется")
                self.assertRegex(catalog["UnDelete"], r"permanently|без возможности восстановления")
                self.assertRegex(catalog["UnConfirm"], r"can't undo|отменить удаление нельзя")
                self.assertIn("%2 MiB" if lang == "en" else "%2 МиБ", catalog["UnDeleteInfo"])
                self.assertNotRegex(catalog["UnDeleteInfo"], r"(?i)export|экспорт")


if __name__ == "__main__":
    unittest.main()
