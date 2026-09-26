#!/usr/bin/env python3
"""Offline regression suite for BUGS-r8952-flash-chips (revision r8952+).

Static evidence: composer chips target the real DOM (§2), theme boot covers
every pre-paint surface (§1), model picker animates (§3), small search clear
button and history date/hour filter (owner extras).
C++ changes are verified by source contract; MSVC build stays a manual gate.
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


ai_css = read("ui-source/ai.css")
main_cc = read("src/rooted_main.cc")
scheme_cc = read("src/scheme.cc")
picker_js = read("ui-source/model-picker.js")
ai_js = read("ui-source/ai.js")
pages_js = read("ui-source/pages.js")
common_css = read("ui-source/common.css")

# ------------------------------------------------------------- §2 chips
check(
    "§2 chips hug content on the real DOM (.model-bar buttons)",
    ".ai-shell .composer-settings .model-bar .model-chip" in ai_css
    and ".ai-shell .composer-settings .model-bar #effortChip" in ai_css
    and "width:max-content" in ai_css,
    "rule on actual chip classes missing",
)
check(
    "§2 chevron keeps a tight gap, long labels ellipsize",
    "gap:6px" in ai_css and "#effortLabel" in ai_css and "text-overflow:ellipsis" in ai_css,
    "chip gap/ellipsis missing",
)
check(
    "§2 r8948 ai-foot rule left intact (different DOM, still used)",
    ".ai-shell .composer-settings .ai-foot .rooted-select-trigger" in ai_css,
    "ai-foot rule was removed instead of supplemented",
)
check(
    "§2 mobile chip cap preserved",
    "@media(max-width:480px)" in ai_css
    and "max-width:calc(100% - 90px)" in ai_css,
    "480px chip cap missing",
)
check(
    "§2 no rule targets chips inside .ai-foot (the r8948 mistake)",
    ".ai-foot .model-chip" not in ai_css and ".ai-foot #effortChip" not in ai_css,
    "chips still styled under .ai-foot",
)

# ------------------------------------------------------------- §1 flash
check(
    "§1 window brush follows the theme, not a hardcoded dark color",
    "RootedThemeSurfaceArgb()" in main_cc
    and "RGB(20, 27, 23)" not in main_cc
    and "RGB(20,27,23)" not in main_cc,
    "hardcoded dark brush still present",
)
check(
    "§1 erase-background repaint is themed (BUGS-r8953: WM_ERASEBKGND hardcode)",
    "WM_ERASEBKGND" in main_cc
    and main_cc.count("RootedThemeSurfaceArgb()") >= 2,
    "WM_ERASEBKGND still paints a hardcoded color",
)
check(
    "§1 boot scope covers chrome shell and AI panel",
    '{"/index.html", "chrome"}' in scheme_cc and '{"/ai.html", "ai"}' in scheme_cc,
    "BootScopeFor misses /index.html or /ai.html",
)
for site in (
    "shell.cc:1351",
    "panels.cc:141",
    "omnibox.cc:122",
):
    path, _ = site.split(":")
    src = read(f"src/{path}")
    check(
        f"§1 themed background_color at browser creation ({site})",
        src.count("CreateBrowser(") <= src.count("background_color"),
        "a CreateBrowser call may miss themed background_color",
    )

# ------------------------------------------------------------- §3 picker
# BUGS-r8953 §1: схема заменена — один класс popover-open + transition вместо
# :not([hidden])-анимаций и popover-closing (двойной путь закрытия давал
# мерцание). Проверки ниже отражают новую схему намеренно.
check(
    "§3 single open/close mechanism (popover-open + transition, no dual path)",
    "popover-open" in ai_css
    and "popover-closing" not in ai_css
    and "popover-closing" not in picker_js
    and "r8952-pop-in" not in ai_css
    and "r8952-pop-out" not in ai_css,
    "old dual-path animation scheme still present",
)
check(
    "§3 close is a real fade, hidden only after fade-out",
    "popover-open" in picker_js and "setTimeout" in picker_js,
    "close fade missing in model-picker.js",
)
check(
    "§3 toggle reads logical state, reopen cancels pending close",
    "isOpen" in picker_js and "_closeTimer" in picker_js,
    "state guard missing",
)
check(
    "§3 entry has explicit WAAPI frames and no competing CSS transition",
    'popup._motion = popup.animate([' in picker_js and 'duration:240' in picker_js
    and 'transition:none' in read('ui-source/workspace.css'),
    "explicit entry animation or transition override missing",
)
check(
    "§3 picker rows have hover transitions",
    ".picker-provider,.picker-model" in ai_css.replace(" ", "")
    and "transition:background-color.12s" in ai_css.replace(" ", ""),
    "row hover transition missing",
)
check(
    "§3 chip flashes only on model change",
    "chip-flash" in ai_js and "!== nextLabel" in ai_js,
    "chip flash missing or not change-gated",
)
def gate_covers(css: str, gate: str, token: str = ".model-popover") -> bool:
    idx = 0
    while True:
        idx = css.find(gate, idx)
        if idx < 0:
            return False
        if token in css[idx : idx + 1200]:
            return True
        idx += len(gate)


for gate in ("@media(prefers-reduced-motion:reduce)", "html[data-motion=none]"):
    check(
        f"§3 picker motion disabled under {gate}",
        gate_covers(ai_css, gate),
        f"{gate} gate missing in ai.css",
    )

# ------------------------------------------------- extra: small clear ×
# BUGS-r8953 §4: правило обобщено на все type=search (12px, не только settings).
check(
    "extra: search clear button is compact (12px) on all search inputs",
    "#settingsSearch::-webkit-search-cancel-button" in common_css
    and "#q::-webkit-search-cancel-button" in common_css
    and "#hotkeySearch::-webkit-search-cancel-button" in common_css
    and "#chatSearch::-webkit-search-cancel-button" in common_css
    and "width:12px;height:12px" in common_css.replace(" ", ""),
    "cancel button not generalized/resized",
)

# --------------------------------------- extra: history date/hour filter
check(
    "extra: pure date/hour matcher with markers",
    "// r8952-history-filter-start" in pages_js
    and "// r8952-history-filter-end" in pages_js,
    "matcher markers missing",
)
check(
    "extra: date row hidden outside history tab",
    "dateRow.hidden = !history" in pages_js,
    "bookmarks scoping missing",
)
check(
    "extra: distinct empty state for filtered-out days",
    "За этот период ничего нет" in pages_js,
    "filtered empty state missing",
)
built_data = read("ui/data.html")
for token in ('id="dateFilterRow"', 'id="fdate"', 'id="ftime"', 'id="fdateClear"'):
    check(f"extra: {token} in built data.html", token in built_data, "missing")
check(
    "extra: downloads page has no date filter",
    'id="dateFilterRow"' not in read("ui/downloads.html"),
    "date filter leaked into downloads",
)

print(f"{len(PASSES)}/{len(PASSES) + len(FAILURES)} checks passed")
for failure in FAILURES:
    print("FAIL:", failure)
sys.exit(1 if FAILURES else 0)
