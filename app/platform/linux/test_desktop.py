"""Desktop gate and result parsing only. This test cannot certify CEF IPC."""
import unittest
from desktop_smoke import check_output, matching_session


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

    def test_exit_and_exact_marker(self):
        passed = b"ROOTED_SMOKE_PASS\n"
        self.assertEqual(check_output(0, passed), "passed")
        self.assertEqual(check_output(1, passed), "failed")
        self.assertEqual(check_output(3, passed), "unavailable")
        for out in (b"", b"ROOTED_SMOKE_FAIL\n", b"NOT_" + passed, passed + passed):
            self.assertEqual(check_output(0, out), "failed")


if __name__ == "__main__":
    unittest.main()
