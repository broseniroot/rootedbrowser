"""Exercise activation, failed updates and rollback in a temporary account tree."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import user_install as installer

HERE = Path(__file__).resolve().parent


@unittest.skipIf(os.geteuid() == 0, "per-user installation refuses root")
class InstallTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="ROOTED тест ")
        self.addCleanup(temp.cleanup)
        self.work = Path(temp.name)
        self.home = self.work / "HOME"
        self.data = self.home / "Мои программы"
        self.menu = self.data / "applications" / f"{installer.APP_ID}.desktop"
        self.cli = self.home / ".local/bin" / installer.NAME
        self.current = self.data / installer.NAME / "current"
        self.state = self.home / ".local/state"
        env = patch.dict(os.environ, {"HOME": str(self.home), "XDG_DATA_HOME": str(self.data),
                                     "XDG_STATE_HOME": str(self.state)})
        env.start()
        self.addCleanup(env.stop)
        self.first = self.fixture("1")
        self.second = self.fixture("2")

    def fixture(self, version):
        source = self.work / version
        prefix = source / "usr"
        files = {f"bin/{installer.NAME}": f'#!/bin/sh\nprintf "%s\\n" "test {version}"\n',
                 f"lib/{installer.NAME}/{installer.NAME}": "mock executable",
                 f"lib/{installer.NAME}/libcef.so": "mock runtime",
                 installer.DESKTOP: (HERE / f"{installer.APP_ID}.desktop").read_text(),
                 installer.ICON: "mock icon"}
        for path, data in files.items():
            dest = prefix / path
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_text(data)
            dest.chmod(0o755 if path.startswith("bin/") else 0o644)
        meta = {"format": 1, "name": installer.NAME, "runtime": f"test {version}",
                "files": installer.fingerprint(prefix)}
        (source / "manifest.json").write_text(json.dumps(meta))
        shutil.copyfile(HERE / "user_install.py", source / "install.py")
        return source

    def command(self, source, action, expect=0):
        proc = subprocess.run([sys.executable, "-I", "-B", source / "install.py", action],
                              capture_output=True, timeout=15)
        self.assertEqual(proc.returncode, expect, proc.stderr)
        return proc

    def version(self):
        return subprocess.check_output([self.cli, "--version"], text=True).strip()

    def test_lifecycle(self):
        self.command(self.first, "verify")
        self.assertFalse(self.home.exists())
        self.command(self.first, "install")
        self.assertEqual(self.version(), "test 1")
        self.assertFalse(self.state.exists())
        launch = f'Exec="{self.current}/usr/bin/{installer.NAME}" --browse'
        commands = [line for line in self.menu.read_text().splitlines() if line.startswith("Exec=")]
        self.assertEqual(commands[0], launch)
        self.assertEqual([line for line in commands if "--local-profile" in line],
                         [launch + " --local-profile"])
        saved = self.state / installer.NAME / "profile-v1/state.json"
        saved.parent.mkdir(parents=True)
        saved.write_bytes(b'{"test":"do not replace"}')
        saved.chmod(0o600)
        original = saved.stat()
        if shutil.which("desktop-file-validate"):
            subprocess.run(["desktop-file-validate", self.menu], check=True)
        self.command(self.first, "rollback", 1)
        self.command(self.second, "install")
        self.assertEqual(self.version(), "test 2")
        self.command(self.second, "install")  # Reinstall must not lose rollback.
        self.command(self.second, "rollback")
        self.assertEqual(self.version(), "test 1")
        self.command(self.second, "unlink")
        self.assertFalse(os.path.lexists(self.menu))
        self.assertFalse(os.path.lexists(self.cli))
        self.assertTrue(self.current.is_dir())
        self.command(self.second, "install")
        self.assertEqual(self.version(), "test 2")

        self.assertEqual(saved.read_bytes(), b'{"test":"do not replace"}')
        self.assertEqual(saved.stat().st_ino, original.st_ino)
        self.assertEqual(saved.stat().st_mtime_ns, original.st_mtime_ns)
        self.assertEqual(saved.stat().st_mode, original.st_mode)

    def test_corrupt_update(self):
        self.command(self.first, "install")
        (self.second / "usr" / installer.ICON).write_text("changed")
        self.command(self.second, "install", 1)
        self.assertEqual(self.version(), "test 1")
        bad = self.second / "usr" / installer.ICON
        bad.unlink()
        bad.symlink_to(self.first / "usr" / installer.ICON)
        self.command(self.second, "install", 1)
        self.assertEqual(self.version(), "test 1")

    def test_modified_rollback(self):
        self.command(self.first, "install")
        first = self.current.resolve()
        self.command(self.second, "install")
        (first / "usr" / installer.ICON).write_text("changed")
        self.command(self.second, "rollback", 1)
        self.assertEqual(self.version(), "test 2")

    def test_foreign_shortcut(self):
        self.menu.parent.mkdir(parents=True)
        self.menu.write_text("keep")
        self.command(self.first, "install", 1)
        self.assertEqual(self.menu.read_text(), "keep")
        self.assertFalse(self.cli.exists())
        self.assertFalse(self.current.exists())

    def test_unmanaged_destination(self):
        self.current.parent.mkdir(parents=True)
        self.current.symlink_to(self.work)
        self.command(self.first, "install", 1)
        self.assertEqual(self.current.resolve(), self.work)

    def test_field_code_in_path(self):
        with patch.dict(os.environ, {"XDG_DATA_HOME": str(self.data / "%U")}):
            self.command(self.first, "install", 1)
        self.assertFalse(self.cli.exists())


if __name__ == "__main__":
    unittest.main()
