"""Read back native search colors, not screenshots or renderer preferences."""
from pathlib import Path
import re
import subprocess
import sys


def color(value):
    if len(value) == 3:
        value = "".join(char * 2 for char in value)
    return "ff" + value.lower()


def luminance(value):
    def linear(v):
        v /= 255
        return v / 12.92 if v <= .04045 else ((v + .055) / 1.055) ** 2.4

    return sum(linear(v) * weight for v, weight in
               zip(bytes.fromhex(value[2:]), (.2126, .7152, .0722)))


def check(css, rows):
    tokens = ("surface", "raised", "text", "muted", "accent", "accent-ink")
    colors = {}
    for selector, rules in re.findall(r"(:root[^\s{}]*)\s*\{([^{}]+)\}", css):
        for key, value in re.findall(r"--([a-z-]+)\s*:\s*#([0-9a-fA-F]{3,6})\s*;", rules):
            if key in tokens:
                colors.setdefault(selector, {})[key] = color(value)

    expected = {}
    minimum = float("inf")
    for mode in ("light", "dark", "system"):
        for accent in ("mint", "ice", "sand", "lilac"):
            for native in ("light", "dark"):
                effective = native if mode == "system" else mode
                root = ':root[data-theme="light"]' if effective == "light" else ":root"
                select = root if accent == "mint" else root + f'[data-accent="{accent}"]'
                table = {**colors[root], **colors[select]}
                expected[mode, accent, native] = [table[key] for key in tokens]
                for front, back in (("text", "raised"), ("muted", "raised"), ("accent-ink", "accent"),
                                    ("text", "surface"), ("muted", "surface"), ("accent", "surface")):
                    lo, hi = sorted((luminance(table[front]), luminance(table[back])))
                    minimum = min(minimum, (hi + .05) / (lo + .05))
    for row in rows:
        mode, accent, native, *values = row.split()
        if expected.pop((mode, accent, native), None) != values:
            raise ValueError(f"Native colors differ from common.css: {mode} {accent} {native}")
    if expected or minimum < 4.5:
        raise ValueError("Missing appearance cases or insufficient text contrast")
    return minimum


if __name__ == "__main__":
    result = subprocess.check_output([sys.argv[1]], text=True, timeout=10)
    rows = result.splitlines()
    ui = Path(sys.argv[3])
    sheets = [Path(sys.argv[2]), *(ui / name for name in (
        "app.css", "settings.html", "design.html", "newtab.html",
        "data.html", "menu.html", "downloads.html"))]
    minimum = min(check(sheet.read_text(encoding="utf-8"), rows) for sheet in sheets)
    for name in ("index.html", "omnibox-popup.html", "downloads-popup.html"):
        if '<link rel="stylesheet" href="app.css">' not in (ui / name).read_text(encoding="utf-8"):
            raise SystemExit("Missing the shared appearance sheet in " + name)
    print(f"PASS 24 native states, 144 CSS values each against {len(sheets)} source/staged sheets;"
          f" minimum text contrast {minimum:.2f}:1")
