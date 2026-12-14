#!/usr/bin/env python3
"""Offline regression suite for docs/archive/reports/BUGS-r8953-owner-2026-09-18.md.

Covers all four sections of the owner bug report against r8953, plus the
explicit do-not-break list. C++ changes are verified by source contract;
MSVC build stays a manual gate.
"""
from __future__ import annotations

from pathlib import Path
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
picker_js = read("ui-source/model-picker.js")
main_cc = read("src/rooted_main.cc")
scheme_cc = read("src/scheme.cc")
shell_cc = read("src/shell.cc")
shell_h = read("src/shell.h")
common_css = read("ui-source/common.css")
pages_js = read("ui-source/pages.js")
ai_js = read("ui-source/ai.js")
built_picker = read("ui/model-picker.js")
built_ai_css = read("ui/ai.css")
built_app_css = read("ui/app.css")

# ------------------------------------------------------- §1 model picker
check(
    "§1 single open/close mechanism in CSS (popover-open + transition)",
    ".model-popover.popover-open" in ai_css
    and ".effort-popover.popover-open" in ai_css
    and "transition:opacity" in ai_css,
    "popover-open transition missing in ai.css",
)
check(
    "§1 no dual-path close (no popover-closing / pop-in/out keyframes)",
    "popover-closing" not in ai_css
    and "popover-closing" not in picker_js
    and "r8952-pop-in" not in ai_css
    and "r8952-pop-out" not in ai_css,
    "old close path still present",
)
check(
    "§1 toggle reads logical state, not .hidden during fade",
    "if (this.isOpen(this.popup))" in picker_js
    and "const was = this.isOpen(this.effort)" in picker_js,
    "toggle still reads .hidden",
)
check(
    "§1 reopen cancels a pending close instead of hiding over it",
    "isOpen(popup)" in picker_js and "_closeTimer" in picker_js,
    "state/timer guard missing",
)
check(
    "§1 entry has explicit WAAPI frames and no competing CSS transition",
    'popup._motion = popup.animate([' in picker_js and 'duration:240' in picker_js
    and 'transition:none' in read('ui-source/workspace.css'),
    "explicit entry animation or transition override missing",
)
check(
    "§1 [hidden] only after fade-out (150ms covers .14s transition)",
    "}, 150)" in picker_js,
    "close timer missing/mismatched",
)
check(
    "§1 reduced-motion and data-motion=none kill the transition",
    "@media(prefers-reduced-motion:reduce)" in ai_css
    and "html[data-motion=none] .model-popover" in ai_css
    and ai_css.count("transition:none") >= 2,
    "motion gates missing",
)
check(
    "§1 built artifacts carry the fix",
    "popover-open" in built_ai_css and "isOpen" in built_picker,
    "app/ui not rebuilt",
)

# ------------------------------------------------------- §2 theme flash
check(
    "§2 WM_ERASEBKGND paints the live theme, not hardcoded dark",
    "WM_ERASEBKGND" in main_cc
    and "RootedThemeSurfaceArgb()" in main_cc
    and "RGB(20,27,23)" not in main_cc
    and "RGB(20, 27, 23)" not in main_cc,
    "erase-background still hardcoded",
)
check(
    "§2 window class brush still themed (r8952 fix intact)",
    "wc.hbrBackground" in main_cc and "boot_bg" in main_cc,
    "class brush regressed",
)
check(
    "§2 boot style goes first in <head>, before page CSS/links",
    'body->find("<head")' in scheme_cc
    and "head_tag_end" in scheme_cc
    and 'body->find("</head>")' in scheme_cc,
    "boot no longer first-in-head (or fallback lost)",
)
check(
    "§2 error page has its own boot scope (was: internal)",
    '{"/error.html", "error"}' in scheme_cc,
    "/error.html scope missing",
)
check(
    "§2 history/bookmarks redirect stubs keep their tab scope",
    '{"/history.html", "history"}' in scheme_cc
    and '{"/bookmarks.html", "bookmarks"}' in scheme_cc,
    "stub scopes missing",
)
check(
    "§2 data.html boot scope follows ?tab= (bookmarks vs history)",
    'query.find("tab=bookmarks")' in scheme_cc
    and 'CefString(&parts.query)' in scheme_cc
    and "BootScopeFor(path, query)" in scheme_cc,
    "query-aware scope missing",
)
check(
    "§2 every CreateBrowser still gets a themed background_color",
    shell_cc.count("CreateBrowser(") <= shell_cc.count("background_color"),
    "a CreateBrowser call may miss themed background_color",
)

# ------------------------------------------------------- §3 session sheet
# NOTE: variant (a) (region-at-rest) was REJECTED by the owner in
# docs/archive/reports/BUGS-r8954-session-corners-2026-09-19.md (hard pixel arc, confirmed
# twice). The checks below assert the SUPERSEDING state: rectangular window,
# no region in any state; geometry lives in CSS. The strict falling invariant
# lives in tests/bugs_r8954_offline.py.
check(
    "§3 [superseded by r8954] no region state (flag deleted)",
    "session_region_applied_" not in shell_h
    and "session_region_applied_" not in shell_cc,
    "region flag still present",
)
check(
    "§3 [superseded by r8954] no region helper on session path",
    "RootedSyncSessionRegion" not in shell_cc,
    "region helper still present",
)
check(
    "§3 [superseded by r8954] no unconditional session region",
    "RootedClipPopupWindow(hwnd);::ShowWindow(hwnd,session_ready_"
    not in shell_cc.replace(" ", ""),
    "unconditional session region still present",
)
check(
    "§3 [superseded by r8954] no at-rest region gating",
    "session_motion_progress_>=1.0" not in shell_cc.replace(" ", "")
    or "RootedSyncSessionRegion" not in shell_cc,
    "at-rest region gating still present",
)
check(
    "§3 [superseded by r8954] no lifecycle region reset needed",
    "session_region_applied_=false" not in shell_cc,
    "stale region flag reset still present",
)
# §3 corners: the windowed restore prompt became a straight-edged bar in r8955.
# 8.9.10.1 restored its wallpaper, clipped to the bounds of that bar.
check(
    "§3 [superseded by r8955] docked bar has no rounded corners",
    'body[data-page="session"]{margin:0;padding:0;min-height:100vh;box-sizing:border-box;border-radius:0' in common_css.replace(" ", ""),
    "session root is rounded again (corner problem returns)",
)
check(
    "§3 windowed session wallpaper follows the bar edges",
    'body[data-page="session"] #rooted-design-background{border-radius:inherit;overflow:hidden}' in common_css
    and 'body[data-page="session"] #rooted-design-background{display:none' not in common_css,
    "session wallpaper hidden or no longer clipped to the bar",
)

# ------------------------------------------------------- §4 clear buttons
for selector in (
    "#settingsSearch::-webkit-search-cancel-button",
    "#q::-webkit-search-cancel-button",
    "#hotkeySearch::-webkit-search-cancel-button",
    "#chatSearch::-webkit-search-cancel-button",
):
    check(f"§4 {selector} styled", selector in common_css, "selector missing")
check(
    "§4 cross is visibly compact (12px) with press feedback",
    "width:12px;height:12px" in common_css.replace(" ", "")
    and "transform:scale(.85)" in common_css.replace(" ", ""),
    "size/press feedback missing",
)
check(
    "§4 cross transition is 130ms hover/active",
    "transition:opacity .13s" in common_css,
    "transition missing",
)
check(
    "§4 reduced-motion gates cover all four crosses",
    "html[data-motion=none] #q::-webkit-search-cancel-button" in common_css
    and "html[data-motion=none] #chatSearch::-webkit-search-cancel-button"
    in common_css,
    "motion gates incomplete",
)
check(
    "§4 built app.css carries the generalized rule",
    "#q::-webkit-search-cancel-button" in built_app_css,
    "app/ui/app.css not rebuilt",
)
check(
    "§4 newtab search keeps its own look (no common.css there)",
    "#q::-webkit-search-cancel-button" not in read("ui/newtab.html")
    and "search-cancel-button { display: none; }" in read("ui/newtab.html"),
    "newtab style leaked",
)

# ------------------------------------------------------- do not break
check(
    "keep: Full access chip stays compact (!important chain)",
    "width:max-content !important" in ai_css,
    "access chip chain broken",
)
check(
    "keep: settings subnav stays sticky",
    ".settings-subnav{position:sticky" in common_css.replace(" ", ""),
    "sticky subnav broken",
)
check(
    "keep: settings micro-animations intact",
    "r8949-fade-in" in common_css and ".settings-subnav-link{transition:" in common_css.replace(" ", ""),
    "r8949 motion broken",
)
check(
    "keep: history date/hour filter intact",
    "// r8952-history-filter-start" in pages_js
    and "За этот период ничего нет" in pages_js,
    "history filter broken",
)
check(
    "keep: chip flash still change-gated",
    "chip-flash" in ai_js and "!== nextLabel" in ai_js,
    "chip flash broken",
)
check(
    "keep: AI header menu animation untouched",
    ".ai-menu.open" in ai_css,
    "header menu broken",
)

print(f"{len(PASSES)}/{len(PASSES) + len(FAILURES)} checks passed")
for failure in FAILURES:
    print("FAIL:", failure)
sys.exit(1 if FAILURES else 0)
