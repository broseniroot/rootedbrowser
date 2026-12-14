"""Exercise the installed wrapper semantics without opening a window."""
from pathlib import Path
import os
import shutil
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
    env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY")}

    def call(entry, *args, expected=0):
        result = subprocess.run([entry, *args], cwd=root, env=env, capture_output=True, timeout=15)
        if result.returncode != expected:
            raise SystemExit(f"{entry}: {args}: {result.returncode} {result.stderr[:200]!r}")
        return result.stdout

    if b"--browse" not in call(link, "--help"):
        raise SystemExit("Web mode missing from the launcher help")
    for args in [("--version",), ("--print-newtab", "--locale=ru-RU"),
                 ("--print-newtab", "--locale=en-US")]:
        if call(link, *args) != call(exe, *args):
            raise SystemExit(f"Launcher altered response for {args}")
    for args in [("--browse", "--setup"), ("--browse", "https://example.invalid"),
                 ("--browse", "--check-host"), ("--help", "--version")]:
        call(link, *args, expected=2)
print("Launcher path, symlink, argument separation, language and CLI checks passed")
