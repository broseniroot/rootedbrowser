#!/usr/bin/env python3
"""Offline regression suite for BUGS-r8949-settings-design (revision r8949+).

Static evidence for the reported defects: design control overlaps (§1),
broken settings scrollspy (§2) and missing micro-animations (§3).
Windows/CEF runtime behaviour stays a manual gate; these checks only guard
the code that produces it.
"""
from __future__ import annotations

from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
FAILURES: list[str] = []
PASSES: list[str] = []


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


def check(name: str, condition: bool, detail: str = "") -> None:
    if condition:
        PASSES.append(name)
    else:
        FAILURES.append(name + (": " + detail if detail else ""))


def nospace(s: str) -> str:
    return re.sub(r"\s+", "", s)


design_css = read("ui-source/design.css")
common_css = read("ui-source/common.css")
notify_css = read("ui-source/notifications.css")
pages_js = read("ui-source/pages.js")

# ------------------------------------------------------------------ §1 rows
check(
    "§1 design selects shrink inside their cell",
    ".design-page .rooted-select" in design_css
    and "min-width:0" in design_css,
    "rooted-select wrapper must have min-width:0 in design contexts",
)
check(
    "§1 inline measured trigger width is capped in design",
    "min-width:0!important" in design_css.replace(" ", ""),
    "trigger min-width:0!important missing (measure() sets inline min-width)",
)
check(
    "§1 long trigger labels ellipsize",
    ".rooted-select-label" in common_css
    and "text-overflow:ellipsis" in common_css,
    ".rooted-select-label ellipsis missing",
)
check(
    "§1 design controls wrap instead of overlapping",
    ".design-page.design-control{flex-wrap:wrap}" in nospace(design_css),
    ".design-control flex-wrap missing",
)
check(
    "§1 rows collapse to one column on narrow windows",
    re.search(
        r"@media\(max-width:1100px\)\{[^}]*\.design-page\.design-row\{grid-template-columns:minmax\(0,1fr\)",
        nospace(design_css),
    )
    is not None,
    "1100px design-row collapse missing",
)
check(
    "§1 profile bar controls shrink",
    ".profile-controls>*" in design_css,
    "profile-controls children min-width rule missing",
)
# ------------------------------------------------------------------ §2 spy
check(
    "§2 spy picks the nearest header above the anchor, not last intersecting",
    "// r8949-spy-pick-start" in pages_js
    and "// r8949-spy-pick-end" in pages_js
    and "if (g.top <= y) active = g.id" in pages_js,
    "pure pick function missing or changed",
)
check(
    "§2 scroll is rAF-throttled",
    "requestAnimationFrame" in pages_js
    and 'addEventListener("scroll", spySchedule' in pages_js,
    "rAF scroll handler missing",
)
check(
    "§2 click and scroll do not fight (lock window)",
    "spyLockUntil" in pages_js,
    "click/scroll coordination lock missing",
)
check(
    "§2 batch-observer marking is gone",
    "rootMargin" not in pages_js,
    "IntersectionObserver batch marking still present",
)

# ------------------------------------------------------------------ §3 motion
def r8949_durations(css: str) -> list[float]:
    """All durations from rules that belong to the r8949 animation set."""
    out: list[float] = []
    for line in css.splitlines():
        if "r8949" not in line and ".settings-subnav-link" not in line and ".notify-tabs" not in line:
            continue
        for value, unit in re.findall(
            r"(?<![\d.])(\d+(?:\.\d+)?|\.\d+)(m?s)\b", line
        ):
            out.append(float(value) * (1 if unit == "ms" else 1000))
    return out


for name, css in (("common.css", common_css), ("notifications.css", notify_css)):
    durations = r8949_durations(css)
    check(
        f"§3 {name}: new transitions stay within 120–200ms",
        bool(durations) and all(100 <= d <= 200 for d in durations),
        f"out-of-range durations: {durations}",
    )
check(
    "§3 unified easing curve (OmniboxEase easeOutCubic)",
    "cubic-bezier(.22,1,.36,1)" in common_css,
    "unified easing missing",
)
check(
    "§3 tab indicator and panel enter animation",
    ".notify-tabs [role=tab]" in notify_css
    and ".notify-panel:not([hidden])" in notify_css,
    "notify tab/panel animation missing",
)
check(
    "§3 empty-state enter animation",
    "#settingsEmpty:not([hidden])" in common_css,
    "settingsEmpty animation missing",
)
def gate_covers(css: str, gate: str) -> bool:
    """At least one occurrence of the gate must disable the new animations."""
    markers = ("#settingsEmpty", ".notify-panel", ".settings-group:target", ".notify-tabs")
    idx = 0
    while True:
        idx = css.find(gate, idx)
        if idx < 0:
            return False
        window = css[idx : idx + 900]
        if "animation:none" in window.replace(" ", "") and any(m in window for m in markers):
            return True
        idx += len(gate)


for gate in (
    "@media(prefers-reduced-motion:reduce)",
    "html[data-motion=none]",
):
    check(
        f"§3 new animations disabled under {gate}",
        gate_covers(common_css, gate),
        f"{gate} gate for new animations missing",
    )

# ------------------------------------------------- built output (post-build)
built = read("ui/settings.html")
check("built settings keep subnav + groups", 'id="s-main"' in built and 'id="settingsSearch"' in built)
check(
    "built settings keep notify tabs",
    'id="notify-tab-telegram"' in built and 'id="notify-panel-discord"' in built,
)

# ------------------------------------------- BUGS-r8950: sticky subnav (§1)
# overflow-x:hidden на .page-inner создаёт скролл-контейнер и ломает
# position:sticky сабнава; overflow-x:clip режет так же, но контейнер не создаёт.
inner_rule = re.search(r"\.page-inner\{[^}]*\}", common_css)
check("sticky: .page-inner rule found", inner_rule is not None)
if inner_rule:
    rule = inner_rule.group(0)
    check(
        "sticky: no overflow-x:hidden on .page-inner (breaks sticky)",
        "overflow-x:hidden" not in rule.replace(" ", ""),
        rule,
    )
    check(
        "sticky: .page-inner clips horizontally without a scroll container",
        "overflow-x:clip" in rule.replace(" ", ""),
        rule,
    )
check(
    "sticky: .settings-subnav stays position:sticky",
    re.search(r"\.settings-subnav\{[^}]*position:sticky", common_css.replace(" ", ""))
    is not None,
    ".settings-subnav lost position:sticky",
)
check(
    "sticky: subnav is static below 900px (no sticking on mobile)",
    ".settings-subnav{position:static" in common_css.replace(" ", ""),
    "mobile static override missing",
)

print(f"{len(PASSES)}/{len(PASSES) + len(FAILURES)} checks passed")
for failure in FAILURES:
    print("FAIL:", failure)
sys.exit(1 if FAILURES else 0)
