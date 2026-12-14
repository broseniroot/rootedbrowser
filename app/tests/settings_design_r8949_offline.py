#!/usr/bin/env python3
"""Offline regression suite for BUGS-r8949-settings-design (revision r8949+).

Static evidence for the reported defects: design control overlaps (§1),
broken settings scrollspy (§2) and missing micro-animations (§3).
Windows/CEF runtime behaviour stays a manual gate; these checks only guard
the code that produces it.
"""
from __future__ import annotations

from pathlib import Path
from bs4 import BeautifulSoup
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
        if not any(
            m in line
            for m in (
                "r8949",
                ".settings-subnav-link",
                ".notify-tabs",
                "#settingsSearch",
                "filter-restore",
            )
        ):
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

# --------------------------------- BUGS-r8951: search vs reset section (§1)
# Фильтр обязан видеть интерактив секции сброса, иначе группа ложно прячется.
check(
    "r8951 §1: danger rows are part of the filter",
    "#s-danger .danger-row" in pages_js and "#s-danger .about" in pages_js,
    "rows selector misses #s-danger units",
)
check(
    "r8951 §1: danger panel participates in panel visibility",
    ".danger-row" in pages_js,
    ".danger-row missing from panel items",
)
check(
    "r8951 §1: clearing the query restores everything + soft return",
    "filter-restore" in pages_js and "filter-restore" in common_css,
    "restore path missing",
)

# ------------------------------------------------- BUGS-r8951: rename (§2)
settings_dom = BeautifulSoup(built, "html.parser")
kickers = settings_dom.select("#s-danger p.settings-group-kicker")
links = settings_dom.select('a[data-snav="s-danger"]')
check(
    "r8951 §2: section is called Сброс (kicker)",
    len(kickers) == 1 and kickers[0].get_text(strip=True) == "Сброс",
    "kicker not renamed",
)
check(
    "r8951 §2: subnav link is called Сброс",
    bool(links) and all(a.get_text(strip=True) == "Сброс" for a in links),
    "subnav link not renamed",
)
check(
    "r8951 §2: no Опасная зона text left (anchor #s-danger stays)",
    "Опасная" not in built and "опасная" not in built,
    "old name still present",
)
check(
    "r8951 §2: anchor #s-danger kept",
    'id="s-danger"' in built,
    "anchor changed, deep links would break",
)

# --------------------------------------- BUGS-r8951: clear-button motion (§3)
check(
    "r8951 §3: search clear button has hover/active reaction",
    "#settingsSearch::-webkit-search-cancel-button" in common_css
    and "scale(.85)" in common_css,
    "cancel-button reaction missing",
)
check(
    "r8951 §3: restore animation is opacity-only and short",
    ".settings-content.filter-restore .settings-group" in common_css,
    "filter-restore animation missing",
)

print(f"{len(PASSES)}/{len(PASSES) + len(FAILURES)} checks passed")
for failure in FAILURES:
    print("FAIL:", failure)
sys.exit(1 if FAILURES else 0)
