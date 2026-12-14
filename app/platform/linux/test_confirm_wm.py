"""Policy and process doubles only. No X server or Openbox needed."""
import os
from pathlib import Path
import tempfile
from unittest.mock import patch
from xml.etree.ElementTree import fromstring

import confirm_wm as wm

ENV = {"GITHUB_ACTIONS": "true", "GITHUB_EVENT_NAME": "workflow_dispatch",
       "ROOTED_CI_WM": "xvfb-openbox", "DISPLAY": ":99"}
OWNER = "_OPENBOX_PID(CARDINAL) = 1234\n_NET_SUPPORTING_WM_CHECK(WINDOW): window id # 0x202\n"


def require(ok):
    if not ok:
        raise SystemExit("Unexpected confirmation WM test decision")


require(wm.eligible(ENV, 1000))
require(not wm.eligible(ENV, 0))
for name, value in [("GITHUB_ACTIONS", "false"), ("GITHUB_EVENT_NAME", "push"),
                    ("ROOTED_CI_WM", ""), ("WAYLAND_DISPLAY", "wayland-0"),
                    ("DISPLAY", "localhost:99.0"), ("DISPLAY", ":0"),
                    ("DISPLAY", ":99.1"), ("DISPLAY", ":98"), ("DISPLAY", "")]:
    require(not wm.eligible({**ENV, name: value}, 1000))

require(wm.owns_display(OWNER, 1234))
for wrong in ("", OWNER * 2, OWNER.replace("1234", "12345"), OWNER.replace("1234", "0"),
              OWNER.replace("CARDINAL", "WINDOW"), "NOT" + OWNER):
    require(not wm.owns_display(wrong, 1234))
require(not wm.owns_display(OWNER, 0))
config = fromstring(wm.CONFIG)
require([node.get("key") for node in config.findall(".//{*}keybind")] == ["A-F4"])
require([node.get("name") for node in config.findall(".//{*}action")] == ["Close"])

with tempfile.TemporaryDirectory() as temp:
    home = Path(temp) / "rooted-browse-test"
    home.mkdir(mode=0o700)
    auth = Path(temp) / "xvfb-run.TEST42" / "Xauthority"
    auth.parent.mkdir(mode=0o700)
    auth.touch(mode=0o600)
    uid = os.geteuid()
    require(wm.private_inputs(home, auth, uid))
    require(not wm.private_inputs(home, auth, uid + 1))
    require(not wm.private_inputs(home, home / ".Xauthority", uid))
    auth.parent.chmod(0o755)
    require(not wm.private_inputs(home, auth, uid))
    auth.parent.chmod(0o700)
    auth.rename(auth.with_name("other"))
    auth.symlink_to("other")
    require(not wm.private_inputs(home, auth, uid))

# Even errors cannot request an exit from a different WM. Stub every
# subprocess boundary and never connect to a display during CTest.
for state in ("ok", "preexisting", "other", "already-exited", "test-failed"):
    with tempfile.TemporaryDirectory(prefix="rooted-browse-") as home, \
            patch.dict(os.environ, {**ENV, "DBUS_SESSION_BUS_ADDRESS": "unused"}, clear=True), \
            patch.object(wm.os, "geteuid", return_value=1000), \
            patch.object(wm, "private_inputs", return_value=True), \
            patch.object(wm, "properties") as probe, \
            patch.object(wm.subprocess, "Popen") as popen, \
            patch.object(wm.subprocess, "run") as run:
        child = popen.return_value
        child.pid, child.wait.return_value = 1234, 0
        child.poll.return_value = 1 if state == "already-exited" else None
        probe.side_effect = [OWNER if state == "preexisting" else "", OWNER,
                             "_OPENBOX_PID(CARDINAL) = 900" if state == "other" else OWNER]
        failed = False
        try:
            with wm.window_manager(home):
                if state == "test-failed":
                    raise RuntimeError("test failed")
        except RuntimeError:
            failed = True
        require(failed == (state != "ok"))
        require(popen.called == (state != "preexisting"))
        require(run.called == (state in ("ok", "test-failed")))
        if popen.called:
            require(popen.call_args.args[0][:3] == ["openbox", "--sm-disable", "--config-file"])
            require("DBUS_SESSION_BUS_ADDRESS" not in popen.call_args.kwargs["env"])
            require(popen.call_args.kwargs["env"]["HOME"] == str(Path(home) / "wm"))
        if run.called:
            require(run.call_args.args[0] == ["openbox", "--exit"])
        require(not child.kill.called and not child.terminate.called)
print("PASS manual WM policy: private display, unique PID, 5 simulated lifecycles; no X server")
