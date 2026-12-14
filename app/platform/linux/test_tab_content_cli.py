"""Exercise startup rejection on a disposable copy. Never request a window."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

source = Path(sys.argv[1]).resolve()
env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY")}


def invoke(exe, *args, expect=0, message=b""):
    run = subprocess.run([exe, *args], env=env, capture_output=True, timeout=10)
    if run.returncode != expect or message not in run.stderr or (expect and run.stdout):
        raise SystemExit(f"{args}: unexpected {run.returncode}, {run.stderr[:160]!r}")
    return run.stdout


with tempfile.TemporaryDirectory(prefix="rooted-content-") as temp:
    binary = Path(temp) / source.name
    shutil.copy2(source, binary)
    ui = Path(temp) / "ui"
    shutil.copytree(source.parent / "ui", ui)
    script = ui / "local-page.js"
    expected = script.read_bytes()
    script.unlink()
    for flag in ("--print-newtab", "--setup", "--print-setup", "--smoke-test", "--expect-dpr=1"):
        invoke(binary, "--tabs", flag, expect=2)
    invoke(binary, "--tabs", expect=4, message=b"local-page.js")
    for changed in (b"", b"// rooted-local-page-v1\n   ", b"// rooted-local-page-v2\n'use strict';",
                    b"// rooted-local-page-v1\n" + expected):
        script.write_bytes(changed)
        invoke(binary, "--tabs", expect=4, message=b"local-page.js")
    for lang in ("en-US", "ru-RU"):
        for flag in ("--print-newtab", "--print-setup"):
            args = [flag, "--locale=" + lang]
            html = invoke(source, *args)
            if (not html or html != invoke(binary, *args) or
                    b"data-rooted-local-tabs" in html or b"local-page.js" in html):
                raise SystemExit(f"Local tabs changed {args}")
    script.write_bytes(expected)
    home = ui / "newtab.html"
    original = home.read_bytes()
    for mark in (b"</head>\n<body>", b'id="searchForm"', b"</body>\n</html>"):
        if original.count(mark) != 1:
            raise SystemExit(f"Expected one {mark!r}")
        home.write_bytes(original.replace(mark, b""))
        invoke(binary, "--tabs", expect=4, message=b"newtab.html")
print("PASS local script, template, independent mode and CLI checks")
