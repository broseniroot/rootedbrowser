"""Desktop gate and result parsing only. This test cannot certify CEF IPC."""
import unittest
from desktop_smoke import blockers, check_output, matching_session


class Preflight(unittest.TestCase):
    def test_session(self):
        x11 = dict(XDG_CURRENT_DESKTOP="ubuntu:GNOME", XDG_SESSION_TYPE="x11", DISPLAY=":0.0")
        self.assertTrue(matching_session(x11, "x11", "gnome"))
        self.assertFalse(matching_session(x11, "x11", "kde"))
        for display in ("", "localhost:10.0", "remote:0"):
            self.assertFalse(matching_session(dict(x11, DISPLAY=display), "x11", "gnome"))
        wayland = dict(XDG_CURRENT_DESKTOP="KDE", XDG_SESSION_TYPE="wayland", DISPLAY=":1",
                       WAYLAND_DISPLAY="wayland-0", XDG_RUNTIME_DIR="/run/user/1000")
        self.assertTrue(matching_session(wayland, "wayland", "kde"))
        self.assertFalse(matching_session(wayland, "x11", "kde"))
        self.assertFalse(matching_session(dict(wayland, WAYLAND_DISPLAY=""), "wayland", "kde"))
        self.assertFalse(matching_session({}, "wayland", "kde"))

    def test_virtual_is_not_a_desktop(self):
        virtual = dict(DISPLAY=":99")
        self.assertTrue(matching_session(virtual, "x11", "xvfb"))
        self.assertFalse(matching_session(virtual, "x11", "gnome"))
        self.assertFalse(matching_session(virtual, "wayland", "xvfb"))
        self.assertFalse(matching_session(dict(DISPLAY="host:0"), "x11", "xvfb"))

    def test_read_only_hints(self):
        report = {"x11_display_set": True, "wayland_display_set": False,
                  "non_root": True, "unix_socket": True,
                  "kernel/apparmor_restrict_unprivileged_userns": 1,
                  "kernel/unprivileged_userns_clone": None, "user/max_user_namespaces": 10}
        # AppArmor presence alone says nothing about this executable's profile.
        self.assertEqual(blockers(report), [])
        for key in ("non_root", "unix_socket", "x11_display_set",
                    "kernel/unprivileged_userns_clone", "user/max_user_namespaces"):
            self.assertTrue(blockers({**report, key: 0}), key)

    def test_exit_and_exact_marker(self):
        passed = b"ROOTED_SMOKE_PASS\n"
        self.assertEqual(check_output(0, passed), "passed")
        self.assertEqual(check_output(1, passed), "failed")
        self.assertEqual(check_output(3, passed), "unavailable")
        self.assertEqual(check_output(-5, b"", b"FATAL: No usable sandbox!"),
                         "stock sandbox unavailable")
        for out in (b"", b"ROOTED_SMOKE_FAIL\n", b"NOT_" + passed, passed + passed,
                    passed.rstrip(), passed.replace(b"\n", b"\r\n")):
            self.assertEqual(check_output(0, out), "failed")


if __name__ == "__main__":
    unittest.main()
