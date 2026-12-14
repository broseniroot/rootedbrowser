"""Isolated Openbox for the manual CI Alt+F4 test only. Not installed."""
from contextlib import contextmanager
import os
from pathlib import Path
import re
import subprocess
import time

CONFIG = """<?xml version="1.0" encoding="UTF-8"?>
<openbox_config xmlns="http://openbox.org/3.4/rc">
  <focus><focusNew>yes</focusNew><followMouse>no</followMouse></focus>
  <keyboard><keybind key="A-F4"><action name="Close"/></keybind></keyboard>
</openbox_config>
"""


def eligible(env, uid):
    # The caller always creates a fresh xvfb-run (default private Xauthority).
    # Never join a user's X11, Wayland, forwarded or authenticated desktop.
    display = re.fullmatch(r":([1-9][0-9]{1,4})", env.get("DISPLAY", ""))
    return (uid > 0 and env.get("GITHUB_ACTIONS") == "true" and
            env.get("GITHUB_EVENT_NAME") == "workflow_dispatch" and
            env.get("ROOTED_CI_WM") == "xvfb-openbox" and
            not env.get("WAYLAND_DISPLAY") and display is not None and int(display[1]) >= 99)


def private_inputs(home, auth, uid):
    if (not home.is_absolute() or not home.name.startswith("rooted-browse-") or
            not auth.is_absolute() or auth.name != "Xauthority" or
            not re.fullmatch(r"xvfb-run\.[A-Za-z0-9]+", auth.parent.name) or
            not auth.is_file() or auth.is_symlink() or auth.stat().st_uid != uid):
        return False
    for folder in (home, auth.parent):
        if (not folder.is_dir() or folder.is_symlink() or folder.stat().st_uid != uid or
                folder.stat().st_mode & 0o077):
            return False
    return True


def owns_display(properties, pid):
    owners = [line for line in properties.splitlines() if line.startswith("_OPENBOX_PID")]
    return pid > 0 and owners == [f"_OPENBOX_PID(CARDINAL) = {pid}"]


def properties(env):
    return subprocess.check_output(["xprop", "-root", "_OPENBOX_PID", "_NET_SUPPORTING_WM_CHECK"],
                                   text=True, env=env, timeout=3)


@contextmanager
def window_manager(home):
    uid = os.geteuid()
    home = Path(home)
    auth = Path(os.environ.get("XAUTHORITY", ""))
    if not eligible(os.environ, uid) or not private_inputs(home, auth, uid):
        raise RuntimeError("Openbox requires the manual CI fixture and private xvfb-run")

    # Do not inherit session buses, account settings, credentials or autostart.
    root = home / "wm"
    root.mkdir(mode=0o700)
    env = {"HOME": str(root), "PATH": os.defpath, "LC_ALL": "C",
           "DISPLAY": os.environ["DISPLAY"], "XAUTHORITY": str(auth)}
    for key in ("XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"):
        path = root / key
        path.mkdir(mode=0o700)
        env[key] = str(path)
    config = root / "rc.xml"
    config.write_text(CONFIG, encoding="utf-8")
    initial = properties(env)
    if " = " in initial or "window id #" in initial:
        raise RuntimeError("Unexpected manager on the temporary X server")
    process = subprocess.Popen(["openbox", "--sm-disable", "--config-file", str(config)],
                               env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
    deadline = time.monotonic() + 8
    while not owns_display(properties(env), process.pid):
        if process.poll() is not None or time.monotonic() >= deadline:
            raise RuntimeError("No matching Openbox startup in the test display")
        time.sleep(0.05)
    try:
        yield
    finally:
        # Address only our verified manager. Never kill a window/client, or
        # replace a successful user close with forced process termination.
        if process.poll() is not None or not owns_display(properties(env), process.pid):
            raise RuntimeError("The temporary window manager changed during the test")
        subprocess.run(["openbox", "--exit"], check=True, env=env, timeout=4)
        if process.wait(timeout=5) != 0:
            raise RuntimeError("Openbox did not exit normally")
