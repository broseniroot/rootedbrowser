#!/usr/bin/env python3
"""Offline falling regression for reports/BUGS-r8954-session-corners-2026-09-19.md.

Owner rejected variant (a) (round window region at rest): a hard GDI region
cuts renderer anti-aliasing on the 16px arc ("pixel corners", confirmed twice:
r8940 and r8954). The session sheet window must stay rectangular in EVERY
state; all geometry (16px rounding, profile background, shadow) lives in CSS
session.html (variant 2).

The test MUST FAIL if a region/clip returns on the session path under any
name or wrapper — that is the explicit DO-NOT in the report.
C++ is verified by source contract; MSVC build stays a manual gate.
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


shell_cc = read("src/shell.cc")
shell_h = read("src/shell.h")
common_css = read("ui-source/common.css")
built_session = read("ui/session.html")
built_css = read("ui/app.css")

# ------------------------------------------------- DO-NOT §1: no region API
check(
    "DO-NOT1 no RootedSyncSessionRegion anywhere in src/",
    "RootedSyncSessionRegion" not in shell_cc
    and "RootedSyncSessionRegion" not in shell_h,
    "session region helper present (any state forbidden)",
)
check(
    "DO-NOT1 no session_region_applied_ state field",
    "session_region_applied_" not in shell_cc
    and "session_region_applied_" not in shell_h,
    "region-applied flag present",
)

# ------------------------------------------------- DO-NOT §1: grep invariant
# Any SetWindowRgn on a CODE line that belongs to the session path fails.
# Comment lines (// ...) are documentation, not calls — strip them first.
def _code(line: str) -> str:
    return line.split("//", 1)[0]


session_line = re.compile(r"session", re.IGNORECASE)
bad_rgn = [
    (i + 1, line.strip())
    for i, line in enumerate(shell_cc.splitlines())
    if session_line.search(_code(line)) and "SetWindowRgn" in _code(line)
]
check(
    "DO-NOT1 grep invariant: no SetWindowRgn on session-path lines",
    not bad_rgn,
    f"session+SetWindowRgn lines: {bad_rgn[:3]}",
)
# Window-function neighbourhood: Begin/Tick/Attach/Close/Layout-session blocks
# must not mention region/clip at all (catches renamed wrappers).
blocks = {}
for name in (
    "BeginSessionMotion",
    "TickSessionMotion",
    "AttachSession",
    "OnSessionClosed",
    "ShowSessionPrompt",
    "PositionSessionWindow",
):
    matches = list(re.finditer(rf"(void\s+)?RootedShell::{name}\b", shell_cc))
    for match in matches:
        start = shell_cc.rfind("\n", 0, match.start() - 400) + 1
        # Function body: up to the next top-level function or 60 lines.
        tail = shell_cc[match.start():]
        nxt = re.search(r"\n(?:void|bool|int|CefRect|CefRefPtr|std::)\s+\w", tail[10:])
        end = match.start() + (nxt.start() + 10 if nxt else 4000)
        blocks.setdefault(name, []).append(shell_cc[start:end])
layout_session = ""
lines = shell_cc.splitlines()
for i, line in enumerate(lines):
    if "session_browser_&&(session_visible_" in line.replace(" ", ""):
        # Session if-block only: up to its closing else-if / brace.
        block_lines = []
        for tail in lines[i:i + 12]:
            block_lines.append(_code(tail))
            if "else if(session_browser_)" in tail.replace(" ", ""):
                break
        layout_session = "\n".join(block_lines)
        break
region_words = ("SetWindowRgn", "CreateRoundRectRgn", "RootedClipPopupWindow",
                "RootedSyncSessionRegion", "session_region_applied_", "HRGN")
bad_blocks = sorted(
    name for name, bodies in blocks.items()
    for body in bodies
    if any(word in body for word in region_words)
)
if any(word in layout_session for word in region_words):
    bad_blocks.append("Layout/session-visible")
check(
    "DO-NOT1 no region/clip words in session motion+layout blocks",
    not bad_blocks,
    f"region word in: {bad_blocks}",
)

# ------------------------------------------------- DO-NOT §2: no Clip return
check(
    "DO-NOT2 RootedClipPopupWindow never called on session HWND",
    "RootedClipPopupWindow(session" not in shell_cc.replace(" ", ""),
    "Clip(session...) call present",
)
check(
    "DO-NOT2 generic Clip helper kept for other popups (not deleted)",
    "void RootedClipPopupWindow(HWND hwnd)" in shell_cc,
    "shared helper deleted — other popups regress",
)

# ------------------------------------------- variant 2: CSS rounded sheet
flat = common_css.replace(" ", "")
check(
    "variant2 sheet root keeps 16px radius + clip + isolate",
    'body[data-page="session"]{border-radius:16px' in flat
    and "overflow:hidden" in common_css
    and "isolation:isolate" in common_css,
    "sheet root radius/clip missing",
)
check(
    "variant2 profile bg pinned inside sheet (!important beats fixed/continuous inline)",
    'body[data-page="session"]#rooted-design-background' in flat
    and "position:absolute!important" in flat
    and "inset:0!important" in flat
    and "width:100%!important" in flat
    and "height:100%!important" in flat,
    "bg override not !important-pinned",
)
check(
    "variant2 bg video inherits the sheet radius",
    '#rooted-design-background-video{border-radius:inherit!important' in flat,
    "video radius missing",
)
check(
    "variant2 content sits above the bg layer (no transparency hole)",
    "body[data-page=\"session\"].popup-body" in flat
    and "position:relative" in common_css
    and "z-index:1" in common_css,
    "popup-body layering missing",
)
check(
    "variant2 corners dissolve via themed bs.background_color",
    "bs.background_color=RootedThemeSurfaceArgb()" in shell_cc.replace(" ", ""),
    "session browser lost themed background_color",
)
check(
    "variant2 built artifacts carry the fix",
    "position:absolute!important" in built_session.replace(" ", "")
    and "position:absolute!important" in built_css.replace(" ", ""),
    "app/ui not rebuilt (run python3 app/ui-source/build.py app)",
)

print(f"{len(PASSES)}/{len(PASSES) + len(FAILURES)} checks passed")
for failure in FAILURES:
    print("FAIL:", failure)
sys.exit(1 if FAILURES else 0)
