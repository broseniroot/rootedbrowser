"""Exercise real C++ profile state and the early HTML injection with synthetic paths."""
import os
from pathlib import Path
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1] / "src"
SCHEME = (SRC / "scheme.cc").read_text(encoding="utf-8")
MAIN = (SRC / "rooted_main.cc").read_text(encoding="utf-8")
SHELL = (SRC / "shell.cc").read_text(encoding="utf-8")
boot = SCHEME[SCHEME.index("bool BootScopeSafe("):SCHEME.index("// Same mapping as RootedDesign.detectScope")]
probe = r'''
#include "ui_profile.h"
#include <cassert>
#include <iostream>
std::string RootedThemeBootAttributes() { return "data-theme=\"light\""; }
std::string RootedThemeBootStyle(const std::string&) { return "<style></style>"; }
std::string DesignBootScript() { return ""; }
''' + boot + r'''
int main() {
  for (const std::string locale : {"en-US", "ru-RU"}) {
    RootedUi().Open({}, false); // no usable directory => legacy RU
    if (locale == "en-US") {
      std::filesystem::create_directory("new");
      RootedUi().Open("new", false);
    }
    std::string page = "<html lang=\"ru\" data-theme=\"dark\" data-locale=\"old\"><head><script>go()</script></head><body></body></html>";
    assert(InjectThemeBoot(&page, "internal"));
    assert(page.find("data-locale=\"" + locale + "\"") < page.find("<script>"));
    assert(page.find("data-theme=\"light\"") < page.find("<script>"));
    assert(page.find("old") == std::string::npos);
  }
  std::cout << "PASS: en-US and ru-RU boot before first script; theme retained\n";
}
'''
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    fixture = root / "profiles"
    fixture.mkdir()
    (root / "boot.cc").write_text(probe, encoding="utf-8")
    for name, src, args in [("policy", Path(__file__).resolve().with_suffix(".cc"), [fixture]),
                            ("boot", root / "boot.cc", [])]:
        exe = root / (name + ".exe")
        subprocess.run([os.environ.get("CXX", "g++"), "-std=c++17", "-Wall", "-Wextra",
                        "-I", SRC, src, "-o", exe], check=True, cwd=root)
        subprocess.run([exe, *args], check=True, cwd=root)
assert MAIN.index("ui_profile.Open(") < MAIN.index("if (!CefInitialize(") < MAIN.index("RootedWriteProfileMarker(")
assert "startup_url.empty() && !incognito" in MAIN and "!RootedShell::LoadSavedSession().empty()" in MAIN
assert SHELL.count("RootedUiProfile::IsWelcomeUrl(") == 2
assert "GetForegroundWindow() != window" in SHELL and "!active->IsSame(browser)" in SHELL
assert SHELL.index("!profile.Complete()") < SHELL.index("RootedConsumeSetupHandoff();")
print("PASS: startup/session/handoff wiring (source checks, not a Windows run)")
