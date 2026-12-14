#!/usr/bin/env python3
"""Offline falling regression for docs/archive/reports/BUGS-r8954-session-corners-2026-09-19.md.

Owner rejected variant (a) (round window region at rest): a hard GDI region
cuts renderer anti-aliasing on the 16px arc ("pixel corners", confirmed twice:
r8940 and r8954). The session window must stay rectangular in EVERY state. Since r8955 it is a
docked full-width bar with straight edges (no rounding to fake at all).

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
            # Needle without spaces: the haystack has them stripped.
            if "elseif(session_browser_)" in tail.replace(" ", ""):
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
    # BUGS-r8955 §1: the region helper itself produced the pixel corners on
    # EVERY popup; it is removed on purpose and popups paint their own
    # background (html{background:var(--bg)}) instead.
    "r8955 §1 popup region helper removed and never called",
    "RootedClipPopupWindow(" not in shell_cc,
    "RootedClipPopupWindow is back — hard GDI region corners regress",
)

# ------------------------------------ r8955: docked bar replaces the sheet
# The owner asked for a new restore UI. The prompt is now a full-width bar
# flush under the toolbar: straight edges only, so the square-corner problem
# of variant 2 cannot occur and the DO-NOT above still holds (no region).
flat = common_css.replace(" ", "")
rect = shell_cc[shell_cc.index("CefRect RootedShell::SessionRect() const {"):]
rect = rect[:rect.index("\n}\n")]
check(
    "r8955 bar spans the page area and docks at ToolbarH()",
    # r8955 polish: the bar floats as an inset card (DPI gap) under the toolbar.
    "returnCefRect(left+inset,ToolbarH()+gap,(std::max)(1,right-left-2*inset),h);" in rect.replace(" ", ""),
    "SessionRect is not the docked bar",
)
motion_y = shell_cc[shell_cc.index("int RootedShell::SessionMotionY"):]
motion_y = motion_y[:motion_y.index("\n}\n")]
check(
    "r8955 bar slides from behind the toolbar without overshoot",
    "std::min)(1.0,session_motion_progress_)" in motion_y.replace(" ", "")
    and "closed=r.y-r.height" in motion_y.replace(" ", ""),
    "motion can overshoot past the docked position",
)
check(
    "r8955 stacking: bar below toolbar, raised before popups",
    "void RootedShell::StackSessionWindow()" in shell_cc
    and shell_cc.index("StackSessionWindow();") < shell_cc.index("if (downloads_browser_ && downloads_visible_) {"),
    "session stacking missing or after popups",
)
check(
    "r8955 windowed session root has no rounded corners",
    'body[data-page="session"]{margin:0;padding:0;min-height:100vh;box-sizing:border-box;border-radius:0' in flat,
    "session root rounded again",
)
# 8.9.10.12+ draws the rounded card inside a transparent OSR page.
check(
    "OSR keeps the wallpaper out of the transparent corners",
    'html[data-osr] #rooted-design-background{display:none!important}' in built_session
    and re.search(r'html\[data-osr\] body\.session-banner[^{]*\{background:transparent!important', built_session),
    "OSR wallpaper or opaque page can show around the card",
)
check(
    "r8955 no dimming shade for a docked bar",
    "sessionShade" not in shell_cc.split("void RootedShell::BeginSessionMotion", 1)[1].split("void RootedShell::TickSessionMotion", 1)[0].replace("no sessionShade events", ""),
    "BeginSessionMotion still pushes sessionShade",
)
check(
    "r8955 session browser keeps themed background_color",
    "bs.background_color=RootedThemeSurfaceArgb()" in shell_cc.replace(" ", ""),
    "session browser lost themed background_color",
)
check(
    "r8955 built artifacts carry the bar",
    'class="session-bar"' in built_session and "session-banner" in built_session
    and ".session-bar{" in built_css,
    "app/ui not rebuilt (run python3 app/ui-source/build.py app)",
)

print(f"{len(PASSES)}/{len(PASSES) + len(FAILURES)} checks passed")
for failure in FAILURES:
    print("FAIL:", failure)
sys.exit(1 if FAILURES else 0)
