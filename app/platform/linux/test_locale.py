"""Run the linked pilot on its packaged New Tab without starting a display."""
import re
from pathlib import Path
import subprocess
import sys

binary, resource = sys.argv[1:]
source = Path(resource).read_bytes()


def output(*args):
    result = subprocess.run([binary, "--print-newtab", *args],
                            capture_output=True, timeout=15, check=True)
    return result.stdout


for locale in ("en-US", "ru-RU"):
    rendered = output("--locale=" + locale)
    selected = f' lang="{locale}" data-locale="{locale}"'.encode()
    expected, n = re.subn(rb' lang="[^"]+"', selected, source, count=1)
    if n != 1 or expected != rendered or rendered.index(selected) > rendered.index(b"<head>"):
        raise SystemExit("Unexpected page or locale binding: " + locale)
    print(locale, "bound before the first script; all other bytes unchanged")

if output() != output("--locale=en-US"):
    raise SystemExit("Fresh Linux sessions must default to English")
for option in ("--locale=fr-FR", "--locale=", '--locale="', "--smoke-test",
               "--expect-dpr=1", "--expect-dpr=1.5", "--expect-dpr=2", "--expect-dpr=3"):
    result = subprocess.run([binary, "--print-newtab", option], capture_output=True, timeout=15)
    if result.returncode != 2 or result.stdout:
        raise SystemExit("Unexpected CLI response to " + option)
print("PASS default and invalid arguments")
