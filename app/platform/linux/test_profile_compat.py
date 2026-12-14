"""Compare the actual old and new XDG stores. Trusted checkout only; no GUI.

Compile the same fixture against each revision, including its own header.
Pin its only state directory to a disposable location at compile time.
"""
import argparse
import fcntl
import json
import os
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
PROBE = r'''
#include <profile_store.h>
#include <cstdlib>
#include <iostream>
#include <string>

int main() {
  if (setenv("XDG_STATE_HOME", TEST_STATE, 1) != 0) return 1;
  std::string expected, next, data, error;
  if (!std::getline(std::cin, expected) || !std::getline(std::cin, next)) return 2;
  auto store = rooted::linux_pilot::ProfileStore::Open(error);
  if (!store) return 10;
  if (!store->Read(data, error) || data != expected) return 3;
#ifdef CURRENT_STORE
  std::string prefs, tabs;
  if (!std::getline(std::cin, prefs) || !std::getline(std::cin, tabs) ||
      !store->ReadAppearance(data, error)) return 4;
  if (expected.empty()) {
    // An interrupted first run needs no marker and must still be new on reopen.
    if (!data.empty() || !store->ReadUiPrefs(data, error) || !data.empty()) return 11;
    return store->Fresh() ? 0 : 12;
  }
  if (data.empty() ? !store->WriteAppearance(next, error) : data != next) return 5;
  if (!store->ReadUiPrefs(data, error) || store->Fresh()) return 6;
  if (data.empty() ? !store->WriteUiPrefs(prefs, error) : data != prefs) return 8;
  if (tabs.empty()) return 0;  // ordinary profile without session opt-in
  if (!store->ReadSession(data, error)) return 13;
  if (data.empty()) return store->WriteSession(tabs, error) ? 0 : 14;
  return data == tabs ? 0 : 15;
#else
  return store->Write(next, error) ? 0 : 7;
#endif
}
'''


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def snapshot(path):
    info = path.lstat()
    return (info.st_dev, info.st_ino, info.st_mode, info.st_ctime_ns,
            info.st_mtime_ns, path.read_bytes())


def fixture(work, previous):
    home = work / "test HOME"
    home.mkdir(mode=0o700)
    base = home / "state"
    state = base / "rooted-linux-pilot/profile-v1/state.json"
    colors = state.with_name("appearance-v1.json")
    ui = state.with_name("ui-prefs-v1.json")
    session = state.with_name("session-v1.json")
    env = dict(os.environ, HOME=str(home), XDG_STATE_HOME=str(base))
    for name, source in (("previous", previous), ("current", HERE)):
        args = ["c++", "-std=c++17", "-O2", "-Wall", "-Werror",
                "-I", source, "-DTEST_STATE=" + json.dumps(str(base), ensure_ascii=False)]
        if name == "current":
            args.append("-DCURRENT_STORE")
        subprocess.run([*args, source / "profile_store.cc", "-x", "c++", "-", "-o", work / name],
                       input=PROBE, text=True, cwd=work, check=True, env=env, timeout=60)

    def use(binary, expected, value, prefs="", tabs="", *, locked=False):
        result = subprocess.run([work / binary], input="\n".join([expected, value, prefs, tabs, ""]),
                                text=True, cwd=work, env=env, timeout=10)
        require(result.returncode == (10 if locked else 0),
                f"{binary} probe failed, locked={locked}, code={result.returncode}")

    sample = {"u": "https://example.test/page", "t": "Тест"}
    data = {"schema": 1, "locale": "ru-RU", "search": "bing", "showBar": True,
            "bookmarks": [sample], "history": [{**sample, "n": 2, "at": 1000}]}
    first = json.dumps(data, ensure_ascii=False)
    second = json.dumps({**data, "showBar": False}, ensure_ascii=False)
    theme = '{"schema":1,"theme":"light","accent":"lilac"}'
    prefs = '{"schema":1,"uiScale":"125","lastTabClose":"keep"}'
    tabs = json.dumps({"schema": 1, "tabs": [{"get": sample["u"], "at": 1000, "n": 2},
                                             {"local": "history"}]}, separators=(",", ":"))
    for _ in range(2):
        use("current", "", "")
        require(not any(state.parent.iterdir()), "First-run eligibility wrote profile data")
    use("previous", "", first)
    require(not colors.exists() and not ui.exists() and not session.exists(),
            "Unexpected optional data in the initial profile")
    baseline = snapshot(state)
    use("current", first, theme, prefs)
    require(snapshot(state) == baseline, "Optional data changed v1 state")
    style = snapshot(colors)
    require(style[-1] == theme.encode() and style[2] & 0o7777 == 0o600, "Incorrect color file")
    settings = snapshot(ui)
    require(settings[-1] == prefs.encode() and settings[2] & 0o7777 == 0o600, "Incorrect UI file")
    require(not session.exists(), "Ordinary profile created a session")
    use("current", first, theme, prefs, tabs)
    stored = snapshot(session)
    require(stored[-1] == tabs.encode() and stored[2] & 0o7777 == 0o600, "Incorrect session file")
    require((snapshot(state), snapshot(colors), snapshot(ui)) == (baseline, style, settings),
            "Adding the session changed prior settings")
    # An old and a new browser process must respect the same profile lock.
    fd = os.open(state.parent, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        use("previous", first, second, locked=True)
        use("current", first, theme, prefs, tabs, locked=True)
        require(snapshot(session) == stored, "Busy session changed")
        require((snapshot(state), snapshot(colors), snapshot(ui)) == (baseline, style, settings),
                "Busy profile changed under another process's lock")
    finally:
        os.close(fd)
    use("previous", first, second)
    require((snapshot(colors), snapshot(ui), snapshot(session)) == (style, settings, stored),
            "Prior store changed optional data")
    after = snapshot(state)
    require(after[-1] == second.encode(), "Prior store failed to update the v1 settings")
    use("current", second, theme, prefs)  # reopen without session opt-in
    require(snapshot(session) == stored, "Ordinary profile changed a saved session")
    use("current", second, theme, prefs, tabs)
    require(snapshot(session) == stored, "Session reopen rewrote data")
    require(snapshot(state) == after and snapshot(colors) == style and snapshot(ui) == settings,
            "Reopen rewrote data")
    print("PASS previous → current → previous → current: native XDG stores, shared lock,"
          " first-use check, no setup marker, bookmarks, history, changed bar, unchanged colors,"
          " scale and last-tab rule, opt-in session unchanged; no browser")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("previous", type=Path, help="trusted previous ROOTED source checkout")
    args = parser.parse_args()
    legacy = args.previous.resolve() / "app/platform/linux"
    require(legacy != HERE and (legacy / "profile_store.cc").is_file(),
            "Supply another trusted checkout with v1 profile support")
    require(os.geteuid() != 0, "Run as an ordinary user")
    with tempfile.TemporaryDirectory(prefix="rooted-compat-") as path:
        fixture(Path(path).resolve(), legacy)
