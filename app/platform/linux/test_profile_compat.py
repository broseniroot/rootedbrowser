"""Compare the actual old and new XDG stores. Trusted checkout only; no GUI.

Compile the same fixture against each revision, including its own header.
Pin its only state directory to a disposable location at compile time.
"""
import argparse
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
  if (!store || !store->Read(data, error) || data != expected) return 3;
#ifdef CURRENT_STORE
  if (!store->ReadAppearance(data, error)) return 4;
  if (data.empty()) return store->WriteAppearance(next, error) ? 0 : 5;
  return data == next ? 0 : 6;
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
    env = dict(os.environ, HOME=str(home), XDG_STATE_HOME=str(base))
    for name, source in (("previous", previous), ("current", HERE)):
        args = ["c++", "-std=c++17", "-O2", "-Wall", "-Werror",
                "-I", source, "-DTEST_STATE=" + json.dumps(str(base), ensure_ascii=False)]
        if name == "current":
            args.append("-DCURRENT_STORE")
        subprocess.run([*args, source / "profile_store.cc", "-x", "c++", "-", "-o", work / name],
                       input=PROBE, text=True, cwd=work, check=True, env=env, timeout=60)

    def use(binary, expected, value):
        subprocess.run([work / binary], input=expected + "\n" + value + "\n", text=True,
                       cwd=work, check=True, env=env, timeout=10)

    sample = {"u": "https://example.test/page", "t": "Тест"}
    data = {"schema": 1, "locale": "ru-RU", "search": "bing", "showBar": True,
            "bookmarks": [sample], "history": [{**sample, "n": 2, "at": 1000}]}
    first = json.dumps(data, ensure_ascii=False)
    second = json.dumps({**data, "showBar": False}, ensure_ascii=False)
    theme = '{"schema":1,"theme":"light","accent":"lilac"}'
    use("previous", "", first)
    require(not colors.exists(), "Unexpected colors in the initial profile")
    baseline = snapshot(state)
    use("current", first, theme)
    require(snapshot(state) == baseline, "Appearance changed v1 state")
    style = snapshot(colors)
    require(style[-1] == theme.encode() and style[2] & 0o7777 == 0o600, "Incorrect color file")
    use("previous", first, second)
    require(snapshot(colors) == style, "Prior store changed the sidecar")
    after = snapshot(state)
    require(after[-1] == second.encode(), "Prior store failed to update the v1 settings")
    use("current", second, theme)
    require(snapshot(state) == after and snapshot(colors) == style, "Reopen rewrote data")
    print("PASS previous → current → previous → current: native XDG stores,"
          " bookmarks, history, changed bar, unchanged colors; no browser")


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
