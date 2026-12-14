"""Run the native smoke on a dedicated, local desktop. Never force a scale factor."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import tempfile


def matching_session(env, backend, desktop):
    if env.get("XDG_SESSION_TYPE") != backend:
        return False  # A DISPLAY in a Wayland session is not an X11 test.
    if desktop.upper() not in env.get("XDG_CURRENT_DESKTOP", "").upper().split(":"):
        return False
    if backend == "x11":
        return bool(re.fullmatch(r":[0-9]+(?:\.[0-9]+)?", env.get("DISPLAY", "")))
    return bool(env.get("WAYLAND_DISPLAY") and env.get("XDG_RUNTIME_DIR"))


def check_output(code, stdout):
    if code == 3:
        return "unavailable"
    if code != 0 or stdout.splitlines() != [b"ROOTED_SMOKE_PASS"]:
        return "failed"
    return "passed"


def run(binary, args, locale):
    # Keep the local compositor and its access settings, never a browser profile.
    with tempfile.TemporaryDirectory(prefix="rooted-smoke-") as home:
        env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=home+"/config",
                   XDG_CACHE_HOME=home+"/cache", XDG_DATA_HOME=home+"/data",
                   XDG_STATE_HOME=home+"/state")
        cmd = [binary, "--ozone-platform=" + args.backend, "--smoke-test",
               "--locale=" + locale, "--expect-dpr=" + args.dpr]
        with subprocess.Popen(cmd, env=env, start_new_session=True,
                              stdout=subprocess.PIPE, stdin=subprocess.DEVNULL) as proc:
            try:
                stdout, _ = proc.communicate(timeout=30)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                return "timeout"
            return check_output(proc.returncode, stdout)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path, help="installed executable next to ui/ (not launcher)")
    parser.add_argument("--desktop", required=True, choices=("gnome", "kde"))
    parser.add_argument("--backend", required=True, choices=("x11", "wayland"))
    parser.add_argument("--dpr", required=True, choices=("1", "1.5", "2"))
    args = parser.parse_args()
    binary = args.binary.resolve()
    if not binary.is_file() or not os.access(binary, os.X_OK):
        parser.error("expected the installed pilot executable")
    resources = [binary, binary.parent / "ui/newtab.html", binary.parent / "ui/greeting.js"]
    if not all(item.is_file() for item in resources):
        parser.error("expected the built New Tab and greeting script next to the pilot")
    status = {"desktop": args.desktop, "backend": args.backend, "expected_dpr": args.dpr,
              "sha256": {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in resources},
              "locales": {}}
    if not matching_session(os.environ, args.backend, args.desktop):
        status["result"] = "no matching local desktop"
        print(json.dumps(status, sort_keys=True))
        return 3
    for locale in ("en-US", "ru-RU"):
        result = run(binary, args, locale)
        status["locales"][locale] = result
        if result != "passed":
            status["result"] = result
            print(json.dumps(status, sort_keys=True))
            return 3 if result == "unavailable" else 1
    status["result"] = "passed"
    print(json.dumps(status, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
