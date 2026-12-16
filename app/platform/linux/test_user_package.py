"""Exercise trusted unpacked ROOTED bundles under a fresh, disposable HOME.

Use an earlier trusted ROOTED/ or build one from an explicitly supplied, trusted
checkout with the same local CEF SDK. Never touch a real profile or live display.
"""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


NAME = "rooted-linux-pilot"
DESKTOP = "org.rooted.LinuxPilot.desktop"


def require(ok, label):
    if not ok:
        raise SystemExit(label)


def exercise(current, previous, home):
    # The installer, update, rollback, launchers and rejected path switches
    # must never inspect even a plausible export in this synthetic HOME.
    export = home / "Закладки.html"
    content = ('<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<DL><p>\n'
               '<DT><A HREF="https://example.invalid/never-open">Synthetic</A>\n</DL><p>\n')
    export.write_text(content, encoding="utf-8")
    export.chmod(0o600)
    libc = ctypes.CDLL(None)
    fd = libc.inotify_init1(os.O_NONBLOCK | os.O_CLOEXEC)
    require(fd >= 0, "Cannot observe fixture reads")
    try:
        # Access, modify, metadata, open, delete and move.
        require(libc.inotify_add_watch(fd, os.fsencode(export), 0x00000c27) >= 0,
                "Cannot watch synthetic bookmark export")
        exercise_bundles(current, previous, home, export)
        try:
            os.read(fd, 4096)
        except BlockingIOError:
            pass
        else:
            raise SystemExit("An unselected synthetic export was accessed or changed")
        require(export.read_text(encoding="utf-8") == content and os.read(fd, 4096),
                "Could not observe explicit read of synthetic export")
        print("PASS no opens of unselected bookmark export; explicit inotify read control")
    finally:
        os.close(fd)


def exercise_bundles(current, previous, home, export):
    data = home / ".local/share"
    state = home / ".local/state"
    saved = state / NAME / "profile-v1/state.json"
    colors = saved.with_name("appearance-v1.json")
    prefs = saved.with_name("ui-prefs-v1.json")
    session = saved.with_name("session-v1.json")
    dock = saved.with_name("chrome-dock-v1.json")
    mimeapps = home / ".config/mimeapps.list"
    mimeapps.parent.mkdir(mode=0o700)
    mimeapps.write_text("[Default Applications]\nx-scheme-handler/https=another-browser.desktop\n",
                        encoding="utf-8")
    initial_mimeapps = mimeapps.read_bytes()
    banner = Path("usr/lib") / NAME / "ui/session.html"
    picker = banner.with_name("import.html")
    cli = home / ".local/bin" / NAME
    menu = data / "applications" / DESKTOP
    managed = data / NAME / "current"
    native = Path("usr/lib") / NAME / NAME
    env = dict(os.environ, HOME=str(home), XDG_DATA_HOME=str(data),
               XDG_STATE_HOME=str(state), XDG_CONFIG_HOME=str(home / ".config"),
               XDG_CACHE_HOME=str(home / ".cache"), XDG_RUNTIME_DIR=str(home / "runtime"))
    for var in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS"):
        env.pop(var, None)
    for var in list(env):
        if var.startswith("LD_"):
            del env[var]
    (home / "runtime").mkdir(mode=0o700)

    def invoke(*args, code=0):
        proc = subprocess.run(args, capture_output=True, env=env, timeout=180, cwd=home)
        require(proc.returncode == code, f"{args[0]}: rc {proc.returncode}, stderr {proc.stderr[:220]!r}")
        return proc.stdout

    def manage(action, package=current):
        invoke(sys.executable, "-I", "-B", package / "install.py", action)

    def active(package):
        identity = hashlib.sha256((package / "manifest.json").read_bytes()).hexdigest()
        require(managed.resolve().name == identity, "Active build hash mismatch")
        require((managed / native).read_bytes() == (package / native).read_bytes(),
                "Installed browser differs from payload")
        require(invoke(cli, "--version") == invoke(package / "Rooted", "--version"),
                "Installed runtime differs from portable runtime")
        invoke("desktop-file-validate", menu)
        commands = [line for line in menu.read_text().splitlines() if line.startswith("Exec=")]
        expected = f'Exec="{managed}/usr/bin/{NAME}" --browse'
        bundled = package / "usr/share/applications" / DESKTOP
        external = f"Exec={NAME} --browse -- %u" in bundled.read_text().splitlines()
        if package == current:
            require(external, "Current desktop bundle has no safe HTTP(S) handoff")
        if external:
            expected += " -- %u"
        require(commands and commands[0] == expected, "Default shortcut is not temporary")
        require(not any("--remember-tabs" in line for line in commands), "Shortcut enabled session recovery")
        require(mimeapps.read_bytes() == initial_mimeapps, "Installer changed the default browser")
        for page in (banner, picker):
            require((managed / page).exists() == (package / page).exists(), "Mismatched optional page")
            if (package / page).exists():
                require((managed / page).read_bytes() == (package / page).read_bytes(),
                        "Installed page differs from payload")
        print("Active verified:", identity[:12], flush=True)

    def version(package):
        manifest = json.loads((package / "manifest.json").read_bytes())
        product = tuple(map(int, manifest["runtime"].split()[3].split(".")))
        return product, int(manifest["release"])

    manage("verify")
    require(version(previous) < version(current), "Expected an earlier package revision")
    manage("install", previous)
    active(previous)
    older = managed.resolve()
    require(not any(path.exists() for path in (saved, colors, prefs, session, dock)),
            "Installer touched profile on first use")
    for directory in [state, state / NAME, saved.parent]:
        directory.mkdir(mode=0o700, parents=True, exist_ok=True)
    fake = {"schema": 1, "locale": "ru-RU", "search": "bing", "showBar": False,
            "bookmarks": [{"u": "https://example.test/one", "t": "Тест"}],
            "history": [{"u": "https://example.test/two", "t": "Два", "at": 1000, "n": 2}]}
    saved.write_text(json.dumps(fake, ensure_ascii=False), encoding="utf-8")
    saved.chmod(0o600)

    def record(file):
        info = file.lstat()
        return (info.st_dev, info.st_ino, info.st_mode, info.st_mtime_ns,
                info.st_ctime_ns, file.read_bytes())

    # Simulate a previously saved session, even on a rollback to a build
    # that does not implement session-v1. Upgrade must not migrate it.
    colors.write_text('{"schema":1,"theme":"light","accent":"lilac"}', encoding="utf-8")
    colors.chmod(0o600)
    prefs.write_text('{"schema":1,"uiScale":"125","lastTabClose":"keep"}', encoding="utf-8")
    prefs.chmod(0o600)
    session.write_text('{"schema":1,"tabs":[{"get":"https://example.test/two","at":1000,"n":2},'
                       '{"local":"settings"}]}', encoding="utf-8")
    session.chmod(0o600)
    dock.write_text('{"schema":1,"tabsPosition":"right"}', encoding="utf-8")
    dock.chmod(0o600)

    def snapshot():
        return tuple(record(path) for path in (saved, colors, prefs, session, dock, mimeapps))

    baseline = snapshot()
    manage("install")
    active(current)
    require(snapshot() == baseline, "Upgrade changed existing profile, sidecars or saved tabs")
    help_text = invoke(cli, "--help")
    require(b"--local-profile" in help_text and b"--browse --welcome" in help_text,
            "Missing profile or wizard help")
    require(b"--browse --local-profile --remember-tabs" in help_text, "Missing session help")
    require((current / banner).is_file(), "Missing session prompt")
    require((current / picker).is_file(), "Missing staged bookmark picker")
    require(set(path.name for path in saved.parent.iterdir()) ==
            {saved.name, colors.name, prefs.name, session.name, dock.name}, "Unexpected profile marker")
    wizard = Path("usr/lib") / NAME / "ui/first-run.html"
    require((managed / wizard).read_bytes() == (current / wizard).read_bytes(), "Missing wizard")
    require(sum("--local-profile" in line for line in menu.read_text().splitlines()) == 1,
            "Missing or repeated profile action")
    for locale in ("ru-RU", "en-US"):
        for mode in ("--print-newtab", "--print-setup"):
            page = invoke(cli, mode, "--locale=" + locale)
            require(f'data-locale="{locale}"'.encode() in page, "Wrong offline template locale")
        invoke(cli, "--browse", "--local-profile", "--locale=" + locale, code=3)
        invoke(current / "Rooted", "--local-profile", "--locale=" + locale, code=3)
        invoke(current / "Rooted", "--welcome", "--local-profile", "--locale=" + locale, code=3)
        invoke(current / "Rooted", "--local-profile", "--remember-tabs", "--locale=" + locale, code=3)
    invoke(cli, "--browse", "--local-profile", "--import-bookmarks=" + str(export), code=2)
    invoke(current / "Rooted", "--local-profile", "--import", str(export), code=2)
    invoke(cli, "--browse", "--remember-tabs", code=2)
    invoke(cli, "--browse", "--local-profile", "--remember-tabs", "--welcome", code=2)
    invoke(cli, "--browse", "--local-profile", "--restore-tabs", code=2)
    invoke(cli, "--welcome", code=2)
    invoke(cli, "--browse", "--first-run", code=2)
    invoke(cli, "--browse", "--welcome", code=3)
    invoke(cli, "--browse", "--local-profile", "--welcome", code=3)
    invoke(cli, "--local-profile", code=2)
    require(snapshot() == baseline, "CLI or unavailable display changed profile")
    manage("install")
    # Only alter the disposable installed copy, never the supplied source.
    # A damaged fallback must not replace the good active build.
    marker = older / "usr/lib" / NAME / "unlisted-test-file"
    with marker.open("x") as stream:
        stream.write("synthetic package damage")
    invoke(sys.executable, "-I", "-B", current / "install.py", "rollback", code=1)
    active(current)
    require(snapshot() == baseline, "Rejected rollback changed profile")
    marker.unlink()
    manage("rollback")
    active(previous)
    require(snapshot() == baseline, "Rollback changed profile")
    require((managed / wizard).exists() == (previous / wizard).exists(),
            "Rollback mixed first-run resources from different builds")
    manage("rollback")
    active(current)
    require(snapshot() == baseline, "Reactivation changed profile")
    manage("unlink")
    require(not os.path.lexists(menu) and not os.path.lexists(cli), "Shortcuts survived unlink")
    require(snapshot() == baseline, "Unlink changed profile")
    manage("install")
    active(current)
    uninstall = (sys.executable, "-I", "-B", current / "install.py", "uninstall")
    preview = invoke(*uninstall, "--dry-run")
    token = preview.decode().split()[-1]
    require(len(token) == 64 and "Dry run only" in preview.decode(), "No uninstall preview")
    require(older.is_dir() and snapshot() == baseline, "Preview changed installation or profile")
    active(current)
    invoke(*uninstall, "--confirm", token)
    for path in (cli, menu, managed, managed.parent / "previous", managed.parent / "builds"):
        require(not os.path.lexists(path), f"Managed entry remains: {path}")
    require(snapshot() == baseline, "Uninstall changed the synthetic profile")
    require(set(path.name for path in saved.parent.iterdir()) ==
            {saved.name, colors.name, prefs.name, session.name, dock.name}, "Installer left a first-run marker")
    require((current / native).is_file() and (previous / native).is_file(),
            "Uninstall affected an unpacked source archive")
    print("PASS real install/upgrade/reinstall, reject damaged rollback, rollback/reactivate,"
          " unlink, EN/RU CLI, preview, confirmed uninstall and unchanged synthetic XDG profile, design sidecars,"
          " saved tabs and default browser")


def build_reference(source, cef, work):
    """Rebuild a published revision without another SDK download or system install."""
    def run(*args):
        subprocess.run(args, check=True, stdin=subprocess.DEVNULL)

    # Free the extra SDK-linked staging prefix before unpacking and installing.
    with tempfile.TemporaryDirectory(dir=work) as stage:
        build = Path(stage) / "build"
        prefix = Path(stage) / "stage/usr"
        run("cmake", "-S", source / "app", "-B", build, "-G", "Ninja",
            "-DCMAKE_BUILD_TYPE=Release", "-DROOTED_LINUX_PILOT=ON", f"-DCEF_ROOT={cef}")
        run("cmake", "--build", build, "--parallel", "4")
        run("ctest", "--test-dir", build, "--no-tests=error", "--output-on-failure")
        run("cmake", "--install", build, "--prefix", prefix)
        run(sys.executable, "-B", source / "app/platform/linux/user_bundle.py",
            prefix, "--out", work)
    archive, = work.glob("*.tar.zst")
    run("tar", "--zstd", "-xf", archive, "-C", work)
    return work / "ROOTED"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("current", type=Path, help="trusted unpacked ROOTED directory")
    ref = parser.add_mutually_exclusive_group(required=True)
    ref.add_argument("--previous", type=Path, help="previous unpacked ROOTED directory")
    ref.add_argument("--previous-source", type=Path, help="trusted older checkout")
    parser.add_argument("--cef-root", type=Path, help="already verified minimal SDK")
    args = parser.parse_args()
    if bool(args.previous_source) != bool(args.cef_root):
        parser.error("use --previous-source and --cef-root together")
    require(os.geteuid() != 0, "Use a normal user")
    with tempfile.TemporaryDirectory(prefix="rooted-upgrade-") as temp:
        work = Path(temp).resolve()
        # Two installed copies plus, for a source comparison, the older
        # unpacked payload and its compressed archive. Diagnose a small tmpfs
        # before building the old version or touching any temporary profile.
        size = sum(p.stat().st_size for p in (args.current / "usr").rglob("*")
                   if p.is_file() and not p.is_symlink())
        require(size > 0, "Expected an unpacked ROOTED directory")
        estimate = size * (3 if args.previous_source else 2) + size // 3
        require(shutil.disk_usage(work).free >= estimate,
                f"Set TMPDIR to a build disk with at least {estimate} free bytes")
        home = work / "ROOTED тест"
        home.mkdir(mode=0o700)
        baseline = (args.previous.resolve() if args.previous else
                    build_reference(args.previous_source.resolve(), args.cef_root.resolve(), work))
        exercise(args.current.resolve(), baseline, home)
