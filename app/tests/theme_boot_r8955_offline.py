#!/usr/bin/env python3
"""r8955 regression: no default-theme frame between system sections.

Custom schemes get no Chromium paint holding (http(s) only), so the page must
be complete in its first committed frame. Covered here:
  * the real InjectThemeBoot/DesignBootScript from src/scheme.cc, compiled with
    g++ against small stubs: boot style first, inert design JSON (no markup
    breakout), render-blocking <link rel=expect> + marker, scope label;
  * design-api.js applies that JSON synchronously and only falls back to the
    hidden designGet wait without it; the background layer exists before
    <body>; built resources carry the change.
MSVC/CEF remain a manual Windows gate.
"""
from __future__ import annotations

import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FAILURES: list[str] = []
PASSES: list[str] = []


def check(name: str, ok: bool, detail: str = "") -> None:
    (PASSES if ok else FAILURES).append(name if ok else f"{name}: {detail}")


def function_source(text: str, signature: str) -> str:
    """Brace-matched body; string/char literals and // comments are skipped."""
    start = text.index(signature)
    depth, i = 0, text.index("{", start)
    while True:
        ch = text[i]
        if ch in "\"'":
            i += 1
            while text[i] != ch:
                i += 2 if text[i] == "\\" else 1
        elif text.startswith("//", i):
            i = text.index("\n", i)
        elif ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
        i += 1


scheme = (ROOT / "src/scheme.cc").read_text(encoding="utf-8")
FIXTURE = r'''
#include "ui_profile.h"
#include <cstdio>
#include <iostream>
#include <string>
static std::string g_design;
std::string RootedDesignJson() { return g_design; }
std::string RootedThemeBootAttributes() { return "data-theme=\"dark\" data-accent=\"mint\""; }
std::string RootedThemeBootStyle(const std::string& scope) { return "<style id=\"rooted-boot\">/*" + scope + "*/</style>"; }
namespace {
@@FUNCTIONS@@
}
static int failures = 0;
static void expect(bool ok, const char* what) { if (!ok) { ++failures; std::cout << "FAIL " << what << "\n"; } }
int main() {
  RootedUi().Open(std::filesystem::current_path(), false);
  g_design = "{\"revision\":7,\"customCSS\":\"</script><img src=x onerror=alert(1)>&\"}";
  std::string page = "<!doctype html>\n<html lang=\"ru\" data-locale=\"ru-RU\" data-theme=\"light\"><head><meta charset=\"utf-8\"><style>a{}</style><script>x()</script></head><body data-page=\"settings\"><main></main><script>y()</script></body></html>";
  expect(InjectThemeBoot(&page, "settings"), "inject returns true");
  const size_t head = page.find("<head>") + 6;
  expect(page.compare(head, 1, "\n") == 0 && page.find("<style id=\"rooted-boot\">") == head + 1, "boot style is the first element of <head>");
  const size_t json = page.find("<script type=\"application/json\" id=\"rooted-design-boot\">");
  expect(json != std::string::npos && json > page.find("rooted-boot") && json < page.find("<meta"), "design JSON follows the boot style, before page CSS/JS");
  expect(page.find("</script><img") == std::string::npos && page.find("\\u003c/script\\u003e\\u003cimg") != std::string::npos && page.find("\\u0026") != std::string::npos, "design JSON is inert (no markup breakout)");
  expect(page.find("<link rel=\"expect\" href=\"#rooted-ready\" blocking=\"render\">") < page.find("<meta"), "render-blocking expect link sits in <head>");
  expect(page.find("<i id=\"rooted-ready\" hidden></i></body>") != std::string::npos, "ready marker is the last element of <body>");
  expect(page.find("data-rooted-scope=\"settings\"") != std::string::npos && page.find("data-theme=\"light\"") == std::string::npos, "html tag gets live theme + scope label");
  expect(page.find("data-locale=\"en-US\"") < head &&
         page.find("data-locale=") == page.rfind("data-locale="),
         "first paint uses the fresh profile locale exactly once");
  expect(RootedUi().SetLocale("ru-RU"), "test profile accepts locale");
  std::string bare = "<html><head></head><body><p>no end tag";
  InjectThemeBoot(&bare, "chrome");
  expect(bare.find("data-locale=\"ru-RU\"") < bare.find("<head>"),
         "browser chrome receives the saved locale before its first script");
  expect(bare.find("blocking=\"render\"") == std::string::npos, "no expect link without a marker (would block until EOF)");
  std::string odd = "<html><head></head><body></body></html>";
  InjectThemeBoot(&odd, "bad\"scope");
  expect(odd.find("data-rooted-scope") == std::string::npos, "unsafe scope is not written into the tag");
  g_design = "";
  std::string empty = "<html><head></head><body></body></html>";
  InjectThemeBoot(&empty, "history");
  expect(empty.find("rooted-design-boot") == std::string::npos, "no design, no JSON element (JS falls back to designGet)");
  std::cout << (failures ? "FIXTURE FAILED" : "FIXTURE OK") << "\n";
  return failures ? 1 : 0;
}
'''
functions = "\n".join(function_source(scheme, sig) for sig in (
    "std::string DesignBootScript()", "bool BootScopeSafe(const std::string& scope)",
    "bool InjectThemeBoot(std::string* body, const std::string& scope)"))
compiler = shutil.which("g++") or shutil.which("clang++") or shutil.which("cl")
if not compiler:
    check("C++ fixture compiler available", False, "g++/clang++/cl not found (use a VS Developer Command Prompt on Windows)")
else:
    with tempfile.TemporaryDirectory(prefix="rooted-theme-boot-") as temp:
        src, exe = Path(temp) / "fixture.cc", Path(temp) / ("fixture.exe" if sys.platform == "win32" else "fixture")
        src.write_text(FIXTURE.replace("@@FUNCTIONS@@", functions), encoding="utf-8")
        msvc = Path(compiler).stem.lower() == "cl"
        args = ([compiler, '/nologo', '/std:c++17', '/EHsc', '/utf-8', '/W4', '/WX', '/I'+str(ROOT/'src'), str(src), '/Fe:'+str(exe)] if msvc else
                [compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I"+str(ROOT/"src"), str(src), "-o", str(exe)])
        build = subprocess.run(args, cwd=temp, capture_output=True, text=True, timeout=120)
        check("scheme.cc boot injection compiles (warnings are errors)", build.returncode == 0, (build.stdout+build.stderr)[-1500:])
        if build.returncode == 0:
            run = subprocess.run([str(exe)], cwd=temp, capture_output=True, text=True, timeout=30)
            check("scheme.cc boot injection behaves", run.returncode == 0, run.stdout[-1500:])

check("Create() still routes every HTML page through InjectThemeBoot",
      "InjectThemeBoot(&themed_body, RootedUiScopeForUrl(url))" in scheme)

api = (ROOT / "ui-source/design-api.js").read_text(encoding="utf-8")
boot = api.index('getElementById("rooted-design-boot")')
check("design-api applies the inline design before hiding anything",
      boot < api.index("if (R.native && !booted) document.documentElement.style.visibility = 'hidden';"))
check("inline design is authoritative (native revision)", 'apply(value, { source: "native" })' in api)
check("no second designGet on a booted fresh load",
      "if (!booted) load();" in api and "(!booted || e.persisted)" in api)
check("background layer is created before <body> and adopted into it",
      "document.documentElement.append(bg);" in api and "document.body.prepend(bg);" in api)
check("blur/brightness is applied before the prepared raster exists",
      "if(b.blur||b.brightness!==100)bg.style.filter" in api)
check("detectScope knows the error page like BootScopeFor (and keeps its kind)",
      'if (page === "error") return /^error[A-Z]/.test(marked) ? marked : "error";' in api)
check("identical compiled sheet is not rewritten", "if (style.textContent !== sheet) style.textContent = sheet;" in api)
built = (ROOT / "ui/common.js").read_text(encoding="utf-8")
check("built ui/common.js carries the boot path", "rooted-design-boot" in built and "if (!booted) load();" in built)
for page in ("settings.html", "data.html", "session.html"):
    html = (ROOT / "ui" / page).read_text(encoding="utf-8")
    check(f"ui/{page} ends with </body> (marker target)", html.rstrip().endswith("</body></html>"))

print(f"{len(PASSES)}/{len(PASSES) + len(FAILURES)} checks passed")
for failure in FAILURES:
    print("FAIL:", failure)
sys.exit(1 if FAILURES else 0)
