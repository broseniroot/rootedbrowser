"""Run the native pilot with the stock CEF sandbox. Never force a scale factor."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import signal
import socket
import subprocess
import tempfile


def matching_session(env, backend, desktop):
    local_x11 = bool(re.fullmatch(r":[0-9]+(?:\.[0-9]+)?", env.get("DISPLAY", "")))
    if desktop == "xvfb":
        # This is a virtual display verdict only, never GNOME/KDE coverage.
        return backend == "x11" and local_x11 and not env.get("WAYLAND_DISPLAY")
    if env.get("XDG_SESSION_TYPE") != backend:
        return False  # A DISPLAY in a Wayland session is not an X11 test.
    if desktop.upper() not in env.get("XDG_CURRENT_DESKTOP", "").upper().split(":"):
        return False
    if backend == "x11":
        return local_x11 and not env.get("WAYLAND_DISPLAY")
    return bool(env.get("WAYLAND_DISPLAY") and env.get("XDG_RUNTIME_DIR"))


def host_report():
    # These are diagnostic hints, not a replacement for CEF's own checks.
    # Never write sysctls, change a profile or attempt an unsandboxed retry.
    report = {"non_root": os.geteuid() != 0,
              "x11_display_set": bool(os.getenv("DISPLAY")),
              "wayland_display_set": bool(os.getenv("WAYLAND_DISPLAY"))}
    for key in ("user/max_user_namespaces", "kernel/unprivileged_userns_clone",
                "kernel/apparmor_restrict_unprivileged_userns"):
        try:
            report[key] = int((Path("/proc/sys") / key).read_text().strip())
        except (OSError, ValueError):
            report[key] = None
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM):
            report["unix_socket"] = True
    except OSError:
        report["unix_socket"] = False
    return report


def blockers(report):
    reasons = []
    if not report["non_root"]:
        reasons.append("use a non-root desktop account")
    if not report["unix_socket"]:
        reasons.append("local UNIX sockets unavailable")
    if not (report["x11_display_set"] or report["wayland_display_set"]):
        reasons.append("no desktop display")
    if (report["user/max_user_namespaces"] == 0 or
            report["kernel/unprivileged_userns_clone"] == 0):
        reasons.append("host does not provide unprivileged user namespaces")
    return reasons


def check_output(code, stdout, stderr=b""):
    if b"No usable sandbox!" in stderr:
        return "stock sandbox unavailable"
    if code == 3:
        return "unavailable"
    if code != 0 or stdout != b"ROOTED_SMOKE_PASS\n":
        return "failed"
    return "passed"


def run(binary, args, locale):
    with tempfile.TemporaryDirectory(prefix="rooted-smoke-") as home:
        env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=home+"/config",
                   XDG_CACHE_HOME=home+"/cache", XDG_DATA_HOME=home+"/data",
                   XDG_STATE_HOME=home+"/state")
        # Switching HOME must not silently discard the desktop's Xauthority.
        if args.backend == "x11" and "XAUTHORITY" not in env:
            original = Path.home() / ".Xauthority"
            if original.is_file():
                env["XAUTHORITY"] = str(original)
        if args.desktop == "xvfb":
            env["XDG_RUNTIME_DIR"] = home + "/runtime"
            os.mkdir(env["XDG_RUNTIME_DIR"], 0o700)
        cmd = [binary, "--ozone-platform=" + args.backend, "--smoke-test",
               "--locale=" + locale, "--expect-dpr=" + args.dpr]
        with subprocess.Popen(cmd, env=env, start_new_session=True, stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE) as proc:
            try:
                stdout, stderr = proc.communicate(timeout=30)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                return "timeout", None
            # Do not publish raw CEF logs, home paths, display names or auth data.
            return check_output(proc.returncode, stdout, stderr), proc.returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path, help="installed launcher or native executable")
    parser.add_argument("--desktop", choices=("gnome", "kde", "xvfb"))
    parser.add_argument("--backend", choices=("x11", "wayland"))
    parser.add_argument("--dpr", choices=("1", "1.5", "2"))
    parser.add_argument("--diagnose", action="store_true", help="no window, no IPC verdict")
    args = parser.parse_args()
    if args.diagnose:
        if any((args.desktop, args.backend, args.dpr)):
            parser.error("--diagnose is separate from a renderer smoke test")
    elif not all((args.desktop, args.backend, args.dpr)):
        parser.error("specify --desktop, --backend and --dpr")
    elif args.desktop == "xvfb" and (args.backend != "x11" or args.dpr != "1"):
        parser.error("Xvfb smoke expects X11 at 100%")
    entry = args.binary.resolve()
    native = entry
    if entry.parent.name == "bin":
        native = entry.parent.parent / "lib/rooted-linux-pilot/rooted-linux-pilot"
    for executable in (entry, native):
        if not executable.is_file() or not os.access(executable, os.X_OK):
            parser.error("expected an installed pilot executable")
    ui = native.parent / "ui"
    resources = [native, ui / "newtab.html", ui / "greeting.js"]
    if not all(item.is_file() for item in resources):
        parser.error("expected the built New Tab and greeting script next to the pilot")
    host = host_report()
    reasons = blockers(host)
    if args.diagnose:
        print(json.dumps({"host": host, "blockers": reasons,
                          "renderer": "not tested"}, sort_keys=True))
        return 3 if reasons else 0
    status = {"desktop": args.desktop, "backend": args.backend, "expected_dpr": args.dpr,
              "host": host, "blockers": reasons,
              "sha256": {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in resources},
              "locales": {}, "exit_codes": {}}
    if reasons or not matching_session(os.environ, args.backend, args.desktop):
        status["result"] = "unavailable" if reasons else "no matching local desktop"
        print(json.dumps(status, sort_keys=True))
        return 3
    for locale in ("en-US", "ru-RU"):
        result, code = run(entry, args, locale)
        status["locales"][locale] = result
        status["exit_codes"][locale] = code
        if result != "passed":
            status["result"] = result
            print(json.dumps(status, sort_keys=True))
            return 3 if result in ("unavailable", "stock sandbox unavailable") else 1
    status["result"] = "passed"
    print(json.dumps(status, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
