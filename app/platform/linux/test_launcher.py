"""Exercise the installed wrapper semantics without opening a window."""
import ctypes
from pathlib import Path
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
binary = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix="ROOTED тест ") as tmp:
    root = Path(tmp)
    name = "rooted-linux-pilot"
    exe = root / "lib" / name / name
    launcher = root / "bin" / name
    exe.parent.mkdir(parents=True)
    launcher.parent.mkdir()
    shutil.copy2(binary, exe)
    shutil.copytree(binary.parent / "ui", exe.parent / "ui")
    shutil.copy2(HERE / "launcher.sh", launcher)
    launcher.chmod(0o755)
    link = root / "AppRun"
    link.symlink_to(launcher.relative_to(root))
    env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS")}

    state = root / "state"
    env.update(HOME=str(root), XDG_STATE_HOME=str(state), XDG_CONFIG_HOME=str(root / "config"),
               XDG_DATA_HOME=str(root / "data"), XDG_CACHE_HOME=str(root / "cache"),
               XDG_RUNTIME_DIR=str(root / "runtime"))

    def call(entry, *args, expected=0):
        result = subprocess.run([entry, *args], cwd=root, env=env, capture_output=True, timeout=15)
        if result.returncode != expected:
            raise SystemExit(f"{entry}: {args}: {result.returncode} {result.stderr[:200]!r}")
        return result.stdout

    # Observe only the four staged chat assets copied into this disposable
    # directory. The ordinary entry points should never even open them.
    files = ("ai.html", "ai.css", "chat_fixture.js", "chat_fixture.css")
    ui = exe.parent / "ui"
    libc = ctypes.CDLL(None, use_errno=True)
    fd = libc.inotify_init1(os.O_NONBLOCK | os.O_CLOEXEC)
    if fd < 0:
        raise SystemExit("Cannot watch the staged test assets")
    watched = {libc.inotify_add_watch(fd, os.fsencode(ui / name), 0x00000c3f): name for name in files}
    if -1 in watched or len(watched) != len(files):
        raise SystemExit("Missing or overlapping staged test assets")

    def observed():
        seen = {name: set() for name in files}
        while True:
            try:
                chunk = os.read(fd, 65536)
            except BlockingIOError:
                return seen
            while chunk:
                target, mask, _, length = struct.unpack_from("iIII", chunk)
                if target not in watched or mask not in (1, 16, 32):  # access, close, open
                    raise SystemExit("Unexpected event for a staged test asset")
                seen[watched[target]].add(mask)
                chunk = chunk[16 + length:]

    if b"--browse --chat-fixture" not in call(link, "--help"):
        raise SystemExit("Missing explicit demo help")
    help_text = call(link, "--help")
    for required in (b"--browse --manual-chat", b"api.openai.com", b"approve each message",
                     b"Charges may apply", b"never on the command line"):
        if required not in help_text:
            raise SystemExit("Missing manual chat disclosure")
    if b"--browse" not in call(link, "--help"):
        raise SystemExit("Web mode missing from the launcher help")
    if b"--local-profile" not in call(link, "--help"):
        raise SystemExit("Local profile opt-in is undocumented")
    if b"--browse --local-profile --remember-tabs" not in call(link, "--help"):
        raise SystemExit("Session opt-in is undocumented")
    if b"--browse --welcome" not in call(link, "--help"):
        raise SystemExit("Browser wizard missing from the launcher help")
    for args in [("--version",), ("--print-newtab", "--locale=ru-RU"),
                 ("--print-newtab", "--locale=en-US")]:
        if call(link, *args) != call(exe, *args):
            raise SystemExit(f"Launcher altered response for {args}")
    for entry in (launcher, link):
        call(entry, "--browse", expected=3)
        call(entry, "--browse", "--", expected=3)
        call(entry, "--browse", "--", "https://example.test/?x=1&y=a%20b", expected=3)
        call(entry, "--browse", "--", "https://example.test/", "--no-sandbox", expected=2)
        call(entry, "--browse", "--local-profile", expected=3)
        call(entry, "--browse", "--local-profile", "--remember-tabs", expected=3)
        call(entry, "--browse", "--remember-tabs", "--locale=en-US", "--local-profile", expected=3)
        call(entry, "--browse", "--welcome", expected=3)
        call(entry, "--browse", "--welcome", "--local-profile", "--locale=ru-RU", expected=3)
    if state.exists():
        raise SystemExit("Unavailable desktop must not create a local profile")
    for args in [("--remember-tabs",), ("--browse", "--remember-tabs"),
                 ("--remember-tabs", "--local-profile"), ("--setup", "--remember-tabs"),
                 ("--tabs", "--local-profile", "--remember-tabs"),
                 ("--browse", "--local-profile", "--remember-tabs", "--welcome"),
                 ("--browse", "--remember-tabs=on", "--local-profile"),
                 ("--browse", "--restore-tabs", "--local-profile"),
                 ("--welcome",), ("--welcome", "--local-profile"), ("--setup", "--welcome"),
                 ("--tabs", "--welcome"), ("--print-setup", "--welcome"),
                 ("--browse", "--first-run"), ("--browse", "--welcome=other"),
                 ("--local-profile",), ("--local-profile", "--tabs"),
                 ("--browse", "--local-profile=/tmp/test"), ("--browse", "--setup"), ("--browse", "https://example.invalid"),
                 ("--browse", "--check-host"), ("--help", "--version")]:
        call(link, *args, expected=2)
    for bad in (["--chat-fixture"], ["--tabs", "--chat-fixture"], ["--setup", "--chat-fixture"],
                ["--browse", "--chat-fixture=on"], ["--browse", "--chat-fixture", "--chat-fixture"],
                ["--browse", "--chat-fixture", "--welcome"],
                ["--browse", "--local-profile", "--chat-fixture"],
                ["--browse", "--chat-fixture", "--remember-tabs", "--local-profile"],
                ["--browse", "--chat-fixture", "https://example.invalid/"]):
        call(link, *bad, expected=2)
    for bad in [("--manual-chat",), ("--manual-chat", "--setup"), ("--tabs", "--manual-chat"),
                ("--browse", "--manual-chat=on"), ("--manual-chat", "--version"),
                ("--browse", "--local-profile", "--remember-tabs", "--manual-chat")]:
        call(link, *bad, expected=2)
    for other in ("--manual-chat", "--chat-fixture", "--local-profile", "--remember-tabs",
                  "--welcome", "--provider=other", "--api-key=unused", "--model=unused",
                  "--base-url=https://example.invalid", "https://example.invalid/"):
        call(launcher, "--browse", "--manual-chat", other, expected=2)
        call(link, other, "--manual-chat", "--browse", expected=2)
    if any(observed().values()):
        raise SystemExit("Ordinary or rejected mode opened a chat asset")

    # Both explicit modes must load these files. No display, key, approval
    # or network client is needed for this asset-only preflight.
    modes = ("--chat-fixture", "--manual-chat")
    for entry, locale in ((launcher, "en-US"), (link, "ru-RU")):
        for mode in modes:
            call(entry, "--browse", mode, "--locale=" + locale, expected=3)
            if not all(mask == {1, 16, 32} for mask in observed().values()):
                raise SystemExit("Explicit chat mode failed to read all four assets")
    os.close(fd)
    for name in files:
        original, held = ui / name, root / name
        original.rename(held)
        try:
            for mode in modes:
                call(link, "--browse", mode, expected=4)
            call(link, "--browse", expected=3)
        finally:
            held.rename(original)
    if state.exists():
        raise SystemExit("Chat or rejected options created a profile")
    print("PASS chat files only on explicit opt-in: two modes, four assets, both locales")
print("Launcher path, symlink, argument separation, language and CLI checks passed")
