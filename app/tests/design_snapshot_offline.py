"""Design document is parsed once per change, not on every native read.

Layout() and the popup/motion helpers used to call CefParseJSON on the whole
design document (up to 8 MiB with inline media) several times per tab event
and per animation frame. They now read a cached, read-only snapshot.
"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(name):
    return (ROOT / name).read_text(encoding="utf-8", errors="ignore")


design = read("src/design.cc")
header = read("src/design.h")
results = {}

# Every write of the active document invalidates the snapshot.
assignments = len(re.findall(r"\bg_json\s*=(?!=)", design))
bumps = design.count("++g_generation;")
results["each g_json write bumps the generation"] = assignments > 0 and assignments == bumps

body = design[design.index("RootedDesignGeometry RootedDesignCurrentGeometry() {"):]
body = body[:body.index("\n}\n")]
results["geometry comes from the snapshot"] = "Snapshot()->geometry" in body and "Parse" not in body

palette = design[design.index("void RootedDesignIconPalette("):]
palette = palette[:palette.index("\n}\n")]
results["taskbar palette comes from the snapshot"] = "Snapshot()" in palette and "Parse" not in palette

snapshot = design[design.index("std::shared_ptr<const DesignSnapshot> Snapshot() {"):]
snapshot = snapshot[:snapshot.index("\n}\n")]
results["snapshot rebuilds only on a new generation"] = (
    "g_snapshot->generation == g_generation" in snapshot
    and "lock_guard<std::mutex>" in snapshot)

# CEF values must not be read across threads: only the main (UI) thread
# reuses the cached snapshot, other threads parse their own copy.
results["cached snapshot is main-thread only"] = (
    "main_thread && g_snapshot" in snapshot
    and "if (main_thread)" in snapshot
    and "g_main_thread_id = ::GetCurrentThreadId()" in design)

results["RootedDesignDocument is declared read-only"] = (
    "CefRefPtr<CefDictionaryValue> RootedDesignDocument();" in header
    and "READ-ONLY" in header)

for name in ["src/shell.cc", "src/panels.cc", "src/appearance.cc", "src/password_popup.cc"]:
    source = read(name)
    results[name + " never re-parses the design document"] = (
        "CefParseJSON(RootedDesignJson()" not in source)
    # The shared snapshot must never be modified in place.
    for match in re.finditer(r"(\w+)\s*=\s*RootedDesignDocument\(\)", source):
        var = match.group(1)
        mutated = re.search(r"\b" + re.escape(var) + r"->(Set|Remove|Clear)\w*\(", source)
        results[name + ": " + var + " is read-only"] = mutated is None

for name, ok in results.items():
    print(("PASS" if ok else "FAIL") + ": " + name)
raise SystemExit(0 if all(results.values()) else 1)
