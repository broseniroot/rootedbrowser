#!/usr/bin/env python3
"""Offline regression suite for BUGS-after-r8946 (revision r8948).

Static evidence for the reported defects: MSVC build blockers (§0), theme boot
parity (§1), clarification media (§2), omnibox fold (§3), settings row overflow
(§4) and the access selector width (§5). Windows/CEF runtime behaviour stays a
manual gate; these checks only guard the code that produces it.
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


# ------------------------------------------------------------------ §0 MSVC
menu_source = read("src/context_menu.cc")
check("§0a enum renamed to CopyPicture", "CopyPicture" in menu_source)
check(
    "§0a no CopyImage token (clashes with winuser.h macro)",
    re.search(r"\bCopyImage\b", menu_source) is None,
    "CopyImage is still used",
)
check("§0a copy-image-address item kept", "CopyImageAddress" in menu_source)

module_api = read("src/module_api_v2.cc")
declaration = re.search(r"^std::string systemValue\(const std::string&[^)]*\);$", module_api, re.M)
known_at = module_api.find("bool knownSystemVar")
check(
    "§0b systemValue forward declared before knownSystemVar",
    bool(declaration) and known_at > 0 and declaration.start() < known_at,
    "declaration missing or placed after the first use",
)

# ------------------------------------------------------- §1 theme boot parity
appearance = read("src/appearance.cc")
header = read("src/desktop_services.h")
scheme = read("src/scheme.cc")
shell = read("src/shell.cc")
catalog = read("src/design_catalog.inc")
design_api = read("ui-source/design-api.js")

check("§1 boot sheet takes a scope", "std::string RootedThemeBootStyle(const std::string& scope){" in appearance)
check(
    "§1 header default keeps existing callers",
    "RootedThemeBootStyle(const std::string& scope = std::string());" in header,
)
for helper in ("BootLayerApply(", "BootPageBackground(", "BootHasBackground(", "BootCssSafe(", "BootScope("):
    check("§1 helper %s" % helper, helper in appearance)
check("§1 color-scheme set in the first frame", 'style+=";color-scheme:";' in appearance)
check("§1 customCSS included in the first frame", "if(!css.empty())style+=css;" in appearance)
check("§1 boot css refuses markup", "css.find('<')!=std::string::npos" in appearance)
check("§1 boot css refuses @import", 'lower.find("@import")==std::string::npos' in appearance)
for rule in ("internal_surface", "error_surface", '"shieldsPopup"', '"downloadsPopup"'):
    check("§1 effective() inheritance: %s" % rule, rule in appearance)
check("§1 scope token can repaint the html surface", 'if(surface&&name=="bg")*surface=value;' in appearance)

check(
    "§1 scheme signature carries the scope",
    "bool InjectThemeBoot(std::string* body, const std::string& scope)" in scheme,
)
check(
    "§1 scheme resolves the scope per request",
    # r8955: host-routed pages (rooted://history, ://passwords) resolve through
    # RootedUiScopeForUrl, which itself falls back to BootScopeFor(path, query).
    "InjectThemeBoot(&themed_body, RootedUiScopeForUrl(url))" in scheme and "BootScopeFor(path, query)" in scheme,
)
check(
    "§1 data.html scope follows ?tab= (history vs bookmarks)",
    'query.find("tab=bookmarks")' in scheme
    and 'CefString(&parts.query)' in scheme,
    "query-aware data.html scope missing",
)
check("§1 unknown internal pages fall back to internal", 'std::string("internal")' in scheme)

mapping = dict(re.findall(r'\{"(/[A-Za-z0-9\-.]+)",\s*"([A-Za-z]+)"\}', scheme))
expected_scopes = {
    "/index.html": "chrome",
    "/omnibox-popup.html": "chrome",
    "/ai.html": "ai",
    "/menu.html": "menu",
    "/confirm.html": "confirm",
    "/session.html": "session",
    "/downloads-popup.html": "downloadsPopup",
    "/shields-popup.html": "shieldsPopup",
    "/password-manager.html": "passwords",
    "/import.html": "import",
    "/hotkeys.html": "hotkeys",
    "/automation.html": "automation",
    "/modules.html": "modules",
    "/design.html": "design",
    "/settings.html": "settings",
    "/shields.html": "shields",
    "/downloads.html": "downloads",
    "/providers.html": "providers",
    # BUGS-r8953 §2: /data.html is query-aware (special case above, not in the
    # table); error page and redirect stubs got their own scopes.
    "/newtab.html": "newtab",
    "/error.html": "error",
    "/history.html": "history",
    "/bookmarks.html": "bookmarks",
}
for path, scope in expected_scopes.items():
    check(
        "§1 boot scope of %s matches detectScope()" % path,
        mapping.get(path) == scope,
        "got %r, expected %r" % (mapping.get(path), scope),
    )

catalog_names = set(re.findall(r'"([A-Za-z]+)"', catalog.split("kRootedDesignScopeNames")[1].split("};")[0]))
for scope in sorted(set(mapping.values()) | {"internal"}):
    check("§1 scope %s is a catalog scope" % scope, scope in catalog_names, "absent from kRootedDesignScopeNames")
for scope in ("downloadsPopup", "shieldsPopup", "passwords", "newtab", "internal", "chrome"):
    check(
        "§1 runtime detectScope still returns %s" % scope,
        'return "%s"' % scope in design_api,
        "design-api.js drifted from BootScopeFor",
    )

check("§1 menu window uses the themed surface", "bs.background_color=RootedThemeSurfaceArgb();" in shell)
check(
    "§1 no hard-coded dark menu surface",
    "CefColorSetARGB(255,0x14,0x1b,0x17)" not in shell,
    "menu still paints a fixed colour",
)
check(
    "§1 boot sheet is removed only after the theme is applied",
    'document.getElementById("rooted-boot")?.remove();' in design_api,
)

# -------------------------------------------------- §2 clarification media
ai_js = read("ui-source/ai.js")
ai_state = read("ui-source/ai-state.js")
ai_runtime = read("ui-source/ai-runtime.js")
check(
    "§2 pixels are no longer pinned to the turn-start message",
    re.search(r"w\.item\.images\s*=", ai_js) is None,
    "answer images are still merged into the resumed item",
)
check("§2 clarification pushes its own user turn", "clarificationFor:w.callId" in ai_js)
check("§2 images are copied into that turn", "images:answerImages.map(x=>({...x}))" in ai_js)
check("§2 tool result states where the pixels went", "imagesDelivery" in ai_js)
check(
    "§2 wire format builds real image content",
    "RootedAIRuntime.imageContent(user, m.images, kind, vision)" in ai_state,
)
check(
    "§2 non-vision models fail loudly instead of dropping pixels",
    "Выберите Vision-модель" in ai_runtime,
)

# ------------------------------------------------------------- §3 omnibox fold
omnibox = read("src/omnibox.cc")
check("§3 state tracks the closing fold", "opening=false,closing=false;" in omnibox)
check(
    "§3 a second immediate hide cannot cut the fold",
    "if(immediate&&s->closing&&!s->visible&&s->height>0.5&&!s->shell->IsFullscreen())immediate=false;" in omnibox,
)
check("§3 fold marks the closing state", "s->closing=fold>0&&s->height>0.5;" in omnibox)
check("§3 reopening clears it", "if(s->opening)s->closing=false;" in omnibox)
check("§3 immediate collapse clears it", "if(s->height<=0.5)s->closing=false;" in omnibox)
check("§3 finished animation clears it", "s->closing=false;KillTimer" in omnibox)
check("§3 focus moving into the page animates the close", "RootedOmniboxHide(shell_,false);" in shell)

# ---------------------------------------------------------- §4 settings rows
common_css = read("ui-source/common.css")
check("§4 marker present", "r8948: settings rows" in common_css)
check("§4 rows wrap instead of overflowing", ".setting-row{flex-wrap:wrap;row-gap:12px;min-width:0}" in common_css)
check("§4 description can shrink", ".setting-label{flex:1 1 300px}" in common_css)
check(
    "§4 control never exceeds its column",
    ".setting-row .select,.setting-row .rooted-select{flex:0 1 auto;min-width:0;max-width:100%;margin-left:auto}"
    in common_css,
)
check("§4 long labels wrap instead of pushing the control out", "overflow-wrap:anywhere" in common_css)
check("§4 switch rows keep one line", ".setting-row.switch-row{flex-wrap:nowrap}" in common_css)
check(
    "§4 override comes after the base rule",
    common_css.index("r8948: settings rows") > common_css.index(".setting-row {"),
    "the base .setting-row rule would win",
)
check("§4 shipped in the built stylesheet", "r8948: settings rows" in read("ui/app.css"))

# ------------------------------------------------------- §5 access selector
ai_css = read("ui-source/ai.css")
check("§5 marker present", "r8948: access selector" in ai_css)
check("§5 selector width follows its content", "width:max-content" in ai_css)
check("§5 label truncates instead of stretching", "text-overflow:ellipsis" in ai_css)
check("§5 shipped in the built stylesheet", "r8948: access selector" in read("ui/ai.css"))
ai_html = read("ui/ai.html")
check(
    "§5 ai.css still loads after app.css",
    ai_html.index("ai.css") > ai_html.index("app.css"),
    "common.css would win over the override",
)

# ----------------------------------------------------------------- summary
for failure in FAILURES:
    print("FAIL " + failure)
print("%d/%d checks passed" % (len(PASSES), len(PASSES) + len(FAILURES)))
sys.exit(1 if FAILURES else 0)
