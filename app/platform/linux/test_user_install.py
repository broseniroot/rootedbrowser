"""Exercise activation, failed updates and rollback in a temporary account tree."""
import fcntl
import hashlib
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
        # Emulate a trusted, unpacked source regardless of the test host's
        # umask. Exercise shared installer umasks separately below.
        self.addCleanup(os.umask, os.umask(0o022))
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

    def fixture(self, version, *, session_banner=False):
        source = self.work / version
        prefix = source / "usr"
        files = {f"bin/{installer.NAME}": f'#!/bin/sh\nprintf "%s\\n" "test {version}"\n',
                 f"lib/{installer.NAME}/{installer.NAME}": "mock executable",
                 f"lib/{installer.NAME}/libcef.so": "mock runtime",
                 installer.DESKTOP: (HERE / f"{installer.APP_ID}.desktop").read_text(),
                 installer.ICON: "mock icon"}
        if session_banner:
            files[f"lib/{installer.NAME}/ui/session.html"] = "mock session banner"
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

    def command(self, source, action, expect=0, *options):
        proc = subprocess.run([sys.executable, "-I", "-B", source / "install.py", action, *options],
                              capture_output=True, timeout=15)
        self.assertEqual(proc.returncode, expect, proc.stderr)
        return proc

    def version(self):
        return subprocess.check_output([self.cli, "--version"], text=True).strip()

    def test_lifecycle(self):
        self.command(self.first, "verify")
        self.assertFalse(self.home.exists())
        mimeapps = self.home / ".config/mimeapps.list"
        mimeapps.parent.mkdir(parents=True)
        preferred = b"[Default Applications]\nx-scheme-handler/https=another-browser.desktop\n"
        mimeapps.write_bytes(preferred)
        self.command(self.first, "install")
        self.assertEqual(mimeapps.read_bytes(), preferred, "Installation must not change the default browser")
        self.assertEqual(self.version(), "test 1")
        self.assertFalse(self.state.exists())
        launch = f'Exec="{self.current}/usr/bin/{installer.NAME}" --browse'
        commands = [line for line in self.menu.read_text().splitlines() if line.startswith("Exec=")]
        self.assertEqual(commands[0], launch + " -- %u")
        self.assertIn("MimeType=x-scheme-handler/http;x-scheme-handler/https;",
                      self.menu.read_text().splitlines())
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

    def test_session_update_scope(self):
        # Installation owns the banner but must not parse, replace or remove
        # the user's session file, even if its schema comes from a newer build.
        new = self.fixture("3", session_banner=True)
        card = self.current / f"usr/lib/{installer.NAME}/ui/session.html"
        self.command(self.first, "install")
        self.assertFalse(card.exists())
        saved = self.state / installer.NAME / "profile-v1/session-v1.json"
        saved.parent.mkdir(parents=True, mode=0o700)
        saved.write_bytes(b'{"schema":999,"tabs":[{"local":"history"}]}')
        saved.chmod(0o600)

        def snapshot():
            st = saved.lstat()
            return (st.st_dev, st.st_ino, st.st_mode, st.st_mtime_ns, st.st_ctime_ns, saved.read_bytes())

        original = snapshot()
        for action, present in (("install", True), ("rollback", False), ("rollback", True)):
            self.command(new, action)
            self.assertEqual(card.exists(), present)
            if present:
                self.assertEqual(card.read_text(), "mock session banner")
            self.assertNotIn("--remember-tabs", self.menu.read_text())
            self.assertEqual(snapshot(), original)
        self.uninstall("--confirm", self.preview())
        self.assertFalse(card.exists())
        self.assertEqual(snapshot(), original)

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

    def uninstall(self, *options, expect=0):
        return self.command(self.second, "uninstall", expect, *options)

    def preview(self):
        proc = self.uninstall("--dry-run")
        token = proc.stdout.decode().split()[-1]
        self.assertRegex(token, "^[0-9a-f]{64}$")
        return token

    def test_uninstall_confirmation_and_data_boundaries(self):
        self.uninstall("--dry-run")
        self.assertFalse(self.home.exists())
        self.uninstall("--confirm", "0" * 64, expect=1)
        self.assertFalse(self.home.exists())
        self.command(self.first, "install")
        self.command(self.second, "install")
        root = self.current.parent
        # State may share the XDG data root. Neither it nor unrelated
        # adjacent files should be traversed or removed.
        profile = root / "profile-v1/state.json"
        profile.parent.mkdir()
        profile.write_text("preserve me")
        profile.chmod(0o600)
        unknown = root / "notes"
        download = self.home / "Download.txt"
        for item in (unknown, download):
            item.write_text("personal")
        before = profile.stat()
        with patch.dict(os.environ, {"XDG_STATE_HOME": str(self.data)}):
            token = self.preview()
            self.assertTrue(self.uninstall().stdout.decode().strip().endswith(token))
            self.uninstall("--dry-run", "--confirm", token, expect=2)
            self.uninstall("--confirm", "incorrect", expect=1)
            self.command(self.second, "install", 2, "--confirm", token)
            self.assertEqual(self.version(), "test 2")
            self.uninstall("--confirm", token)
            self.uninstall("--confirm", token, expect=1)
            self.uninstall("--dry-run")
        for item in (self.cli, self.menu, self.current, root / "previous", root / "builds"):
            self.assertFalse(os.path.lexists(item))
        self.assertEqual(profile.read_text(), "preserve me")
        self.assertEqual((before.st_ino, before.st_ctime_ns),
                         (profile.stat().st_ino, profile.stat().st_ctime_ns))
        for item in (unknown, download):
            self.assertEqual(item.read_text(), "personal")
        self.command(self.first, "verify")  # original unpacked archive untouched

    def test_install_shared_umask(self):
        self.home.mkdir(mode=0o700)
        before = self.home.stat().st_mode
        old = os.umask(0o002)
        try:
            self.command(self.first, "install")
        finally:
            os.umask(old)
        self.assertEqual(self.home.stat().st_mode, before)
        root = self.current.resolve()
        for item in (self.data, self.cli.parent, root / "manifest.json", root / self.menu.name):
            self.assertFalse(item.stat().st_mode & 0o077)
        self.uninstall("--confirm", self.preview())
        self.assertFalse(self.current.exists())

    def test_uninstall_stale_plan_and_missing_shortcuts(self):
        self.command(self.first, "install")
        token = self.preview()
        self.command(self.second, "install")
        self.uninstall("--confirm", token, expect=1)
        self.assertEqual(self.version(), "test 2")
        token = self.preview()
        self.command(self.second, "rollback")
        self.uninstall("--confirm", token, expect=1)
        self.assertEqual(self.version(), "test 1")
        self.command(self.second, "unlink")
        self.uninstall("--confirm", self.preview())
        self.assertFalse(self.current.exists())

    def test_uninstall_wrong_roots_and_untrusted_shortcut(self):
        self.command(self.first, "install")
        token = self.preview()
        alias = self.home / "alias"
        alias.symlink_to(self.data)
        for root in (self.work, alias, Path("relative"), self.data / "../other"):
            with patch.dict(os.environ, {"XDG_DATA_HOME": str(root)}):
                self.uninstall("--confirm", token, expect=1)
        self.menu.unlink()
        self.menu.write_text("foreign")
        self.uninstall("--dry-run", expect=1)
        self.uninstall("--confirm", token, expect=1)
        self.assertEqual(self.menu.read_text(), "foreign")
        self.assertEqual(self.version(), "test 1")

    def test_uninstall_preserves_changed_build(self):
        self.command(self.first, "install")
        older = self.current.resolve()
        self.command(self.second, "install")
        token = self.preview()
        extra = older / "usr/unlisted"
        extra.mkdir()
        self.uninstall("--confirm", token, expect=1)
        extra.rmdir()
        self.assertEqual(self.version(), "test 2")
        icon = older / "usr" / installer.ICON
        icon.write_text("user change")
        self.uninstall("--dry-run", expect=1)
        self.assertEqual(icon.read_text(), "user change")
        self.assertEqual(self.version(), "test 2")

    def test_uninstall_rejects_links_and_aliases(self):
        self.command(self.first, "install")
        token = self.preview()
        source = self.first / "usr" / installer.ICON
        icon = self.current.resolve() / "usr" / installer.ICON
        icon.unlink()
        icon.symlink_to(source)
        self.uninstall("--dry-run", expect=1)
        self.uninstall("--confirm", token, expect=1)
        self.assertTrue(icon.is_symlink())
        icon.unlink()
        os.link(source, icon)
        self.uninstall("--dry-run", expect=1)
        self.assertEqual(source.read_text(), "mock icon")
        self.assertEqual(self.version(), "test 1")

    def test_uninstall_refuses_modified_manifest_or_generated_launcher(self):
        self.command(self.first, "install")
        token = self.preview()
        launcher = self.current.resolve() / self.menu.name
        expected = launcher.read_bytes()
        launcher.write_text("other")
        self.uninstall("--dry-run", expect=1)
        launcher.write_bytes(expected)
        meta = self.current.resolve() / "manifest.json"
        meta.write_bytes(meta.read_bytes() + b" ")
        self.uninstall("--confirm", token, expect=1)
        self.assertEqual(self.version(), "test 1")

    def test_uninstall_does_not_run_installed_code(self):
        launcher = self.first / "usr/bin" / installer.NAME
        launcher.write_text('#!/bin/sh\nprintf x >> "$HOME/invocations"\necho "test 1"\n')
        metadata = self.first / "manifest.json"
        meta = json.loads(metadata.read_bytes())
        meta["files"] = installer.fingerprint(self.first / "usr")
        metadata.write_text(json.dumps(meta))
        self.command(self.first, "install")
        before = (self.home / "invocations").read_bytes()
        self.assertTrue(before)
        self.uninstall("--confirm", self.preview())
        self.assertEqual((self.home / "invocations").read_bytes(), before)

    def test_uninstall_rejects_busy_or_read_only_installation(self):
        self.command(self.first, "install")
        token = self.preview()
        fd = os.open(self.current.parent, os.O_DIRECTORY | os.O_RDONLY)
        try:
            fcntl.flock(fd, fcntl.LOCK_EX)
            self.uninstall("--confirm", token, expect=1)
        finally:
            os.close(fd)
        icons = (self.current.resolve() / "usr" / installer.ICON).parent
        old_mode = icons.stat().st_mode
        try:
            for mode in (0o500, 0o770):
                icons.chmod(mode)
                self.uninstall("--dry-run", expect=1)
                self.uninstall("--confirm", token, expect=1)
                self.assertEqual(self.version(), "test 1")
        finally:
            icons.chmod(old_mode)

    def test_uninstall_rejects_out_of_scope_manifest_entries(self):
        self.command(self.first, "install")
        root = self.current.resolve()
        original = json.loads((root / "manifest.json").read_bytes())
        for path in ("../notes", "/etc", f"lib/{installer.NAME}/../notes", "share/other"):
            with self.subTest(path=path):
                meta = {**original, "files": {**original["files"], path: ["0" * 64, False]}}
                body = json.dumps(meta).encode()
                # Even a matching directory digest cannot authorize another path.
                with tempfile.TemporaryDirectory(dir=self.work) as temp:
                    fake = root.parent / hashlib.sha256(body).hexdigest()
                    shutil.copytree(root, fake)
                    (fake / "manifest.json").write_bytes(body)
                    self.uninstall("--dry-run", expect=1)
                    self.assertTrue(fake.exists())
                    fake.rename(Path(temp) / "checked")
        self.assertEqual(self.version(), "test 1")


if __name__ == "__main__":
    unittest.main()
