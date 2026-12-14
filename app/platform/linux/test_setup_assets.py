"""Check the generated setup capability, local assets and CLI without opening a window."""
from html.parser import HTMLParser
from pathlib import Path
import re
import subprocess
import sys


class Assets(HTMLParser):
    def __init__(self):
        super().__init__()
        self.capabilities = []
        self.styles = []
        self.in_style = False

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if tag == "meta" and attrs.get("name") == "rooted-setup":
            self.capabilities.append(attrs.get("content"))
        for key in ("src", "href", "srcset", "poster", "action"):
            ref = attrs.get(key)
            if ref and not ref.startswith(("#", "data:")):
                raise ValueError(f"Unexpected bundled resource on {tag} ({key})")
        if tag == "style":
            self.in_style = True
        if "style" in attrs:
            self.styles.append(attrs["style"])

    def handle_data(self, data):
        if self.in_style:
            self.styles.append(data)

    def handle_endtag(self, tag):
        if tag == "style":
            self.in_style = False


binary, generated = map(Path, sys.argv[1:])
assets = binary.parent / "ui"
source = (assets / "welcome.html").read_bytes()
font = (assets / "inter-rooted.woff2").read_bytes()
if (source != (generated / "welcome.html").read_bytes() or
        font != (generated / "inter-rooted.woff2").read_bytes() or not font.startswith(b"wOF2")):
    raise SystemExit("Unexpected changes to shared resources")

page = Assets()
page.feed(source.decode("utf-8"))
page.close()
for style in page.styles:
    if re.search(r"@import\b", style, re.I):
        raise SystemExit("Unexpected setup stylesheet import")
    for match in re.findall(r"url\(\s*([^)]*)\)", style, re.I):
        url = match.strip().strip("\"'")
        if not url.startswith("data:") and url != "rooted://app/inter-rooted.woff2":
            raise SystemExit("Unexpected setup stylesheet resource")
print("Shared wizard and Inter font unchanged; static markup/CSS resources local")


def cli(*args):
    return subprocess.run([binary, *args], capture_output=True, timeout=10)


for option in ("--print-newtab", "--setup", "--smoke-test", "--locale=fr-FR"):
    invalid = cli("--print-setup", option)
    if invalid.returncode != 2 or invalid.stdout:
        raise SystemExit("Incompatible command accepted: " + option)

for locale in ("en-US", "ru-RU"):
    arg = "--locale=" + locale
    if page.capabilities != ["session-only-v1"]:
        for mode in ("--setup", "--print-setup"):
            rejected = cli(mode, arg)
            if (rejected.returncode != 4 or rejected.stdout or
                    b"session-only-v1" not in rejected.stderr):
                raise SystemExit("Incompatible wizard must be rejected before desktop startup")
            print(mode, locale, "incompatible wizard: exit 4, no output")
        continue
    # Test the real UI only once the common code has declared support.
    result = cli("--print-setup", arg)
    selected = f' lang="{locale}" data-locale="{locale}"'.encode()
    expected, count = re.subn(rb' lang="[^"]+"', selected, source, count=1)
    if result.returncode or count != 1 or result.stdout != expected:
        raise SystemExit("Unexpected setup output for " + locale)
    print("--print-setup", locale, "actual UI unchanged except for locale")
