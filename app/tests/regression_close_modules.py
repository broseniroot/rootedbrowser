from pathlib import Path
import re

root = Path(__file__).resolve().parents[1]
pages = (root / "ui-source/pages.js").read_text(encoding="utf-8")
host = (root / "src/module_host_main.cc").read_text(encoding="utf-8")
confirm = (root / "ui/confirm.html").read_text(encoding="utf-8")

checks = {
    "reused close dialog unlocks": 'if (e?.type === "confirmClose") { count(e.count); unlock(); }' in pages,
    "generated dialog unlocks": 'if (e?.type === "confirmClose") { count(e.count); unlock(); }' in confirm,
    "failed delivery unlocks": "if (!delivered) unlock();" in pages,
    "JScript bootstrap has ES5 ownKeys": "function ownKeys(value)" in host,
    "JScript bootstrap avoids Object.keys": "Object.keys(handlers)" not in host,
}

for script in sorted((root / "examples/modules").glob("*/main.js")):
    text = script.read_text(encoding="utf-8")
    checks[f"{script.parent.name}: no trailing comma"] = re.search(r",\s*[}\]]", text) is None
    checks[f"{script.parent.name}: no ES6 declarations"] = re.search(r"\b(?:const|let)\b|=>|\?\?", text) is None

for name, ok in checks.items():
    print(("PASS" if ok else "FAIL") + ": " + name)

failed = [name for name, ok in checks.items() if not ok]
raise SystemExit(1 if failed else 0)
