#!/usr/bin/env python3
"""Release-oriented source, schema, syntax, credential, and archive audit."""
from __future__ import annotations

import json
from pathlib import Path, PurePosixPath
import re
import stat
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
passed: list[str] = []
failed: list[str] = []


def check(condition: bool, label: str) -> None:
    (passed if condition else failed).append(label)


def validate_manifest(path: Path) -> list[str]:
    errors: list[str] = []
    data = json.loads(path.read_text(encoding="utf-8"))
    allowed_fields = {"id", "name", "version", "entry", "minApi", "description", "permissions", "settings"}
    required = {"id", "name", "version", "entry", "permissions"}
    if not isinstance(data, dict):
        return ["root must be an object"]
    if not required <= data.keys():
        errors.append("missing required fields")
    if set(data) - allowed_fields:
        errors.append("unknown top-level fields")
    module_id = data.get("id")
    if not isinstance(module_id, str) or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,79}", module_id):
        errors.append("invalid id")
    for key, maximum in (("name", 160), ("version", 64)):
        value = data.get(key)
        if not isinstance(value, str) or not value or len(value) > maximum:
            errors.append(f"invalid {key}")
    description = data.get("description", "")
    if not isinstance(description, str) or len(description) > 1000:
        errors.append("invalid description")
    if "minApi" in data and (type(data["minApi"]) is not int or data["minApi"] < 1):
        errors.append("invalid minApi")
    entry = data.get("entry")
    if not isinstance(entry, str) or not entry.endswith(".js") or Path(entry).is_absolute() or any(part in {"", ".", ".."} for part in PurePosixPath(entry.replace("\\", "/")).parts):
        errors.append("invalid entry")
    else:
        base = path.parent.resolve()
        code = (base / entry).resolve()
        try:
            code.relative_to(base)
        except ValueError:
            errors.append("entry escapes module folder")
        if not code.is_file():
            errors.append("entry file missing")
    allowed_permissions = set(json.loads((ROOT / "api/rooted-api.source.json").read_text(encoding="utf-8"))["permissions"])
    permissions = data.get("permissions")
    if not isinstance(permissions, list) or len(permissions) > 32 or len(permissions) != len(set(permissions)) or any(type(item) is not str or item not in allowed_permissions for item in permissions):
        errors.append("invalid permissions")
    settings = data.get("settings", [])
    if not isinstance(settings, list) or len(settings) > 64:
        errors.append("invalid settings array")
        return errors
    setting_fields = {"key", "type", "label", "description", "default", "options"}
    seen_keys: set[str] = set()
    for index, item in enumerate(settings):
        prefix = f"settings[{index}]"
        if not isinstance(item, dict):
            errors.append(prefix + " must be an object")
            continue
        if set(item) - setting_fields or not {"key", "type", "label"} <= item.keys():
            errors.append(prefix + " fields")
        key = item.get("key")
        if not isinstance(key, str) or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,79}", key) or key in seen_keys:
            errors.append(prefix + " key")
        elif isinstance(key, str):
            seen_keys.add(key)
        kind = item.get("type")
        if kind not in {"bool", "select", "string", "number", "color"}:
            errors.append(prefix + " type")
        label = item.get("label")
        if not isinstance(label, str) or not label or len(label) > 160:
            errors.append(prefix + " label")
        setting_description = item.get("description", "")
        if not isinstance(setting_description, str) or len(setting_description) > 1000:
            errors.append(prefix + " description")
        options = item.get("options")
        if kind == "select":
            if not isinstance(options, list) or not 1 <= len(options) <= 64 or len(options) != len(set(options)) or any(type(option) is not str or not option or len(option) > 160 for option in options):
                errors.append(prefix + " options")
        elif "options" in item:
            errors.append(prefix + " unexpected options")
        if "default" in item:
            default = item["default"]
            valid = {
                "bool": type(default) is bool,
                "string": isinstance(default, str) and len(default) <= 2048,
                "number": type(default) in {int, float},
                "color": isinstance(default, str) and bool(re.fullmatch(r"#[0-9A-Fa-f]{6}([0-9A-Fa-f]{2})?", default)),
                "select": isinstance(default, str) and isinstance(options, list) and default in options,
            }.get(kind, False)
            if not valid:
                errors.append(prefix + " default")
    return errors


json_files = [path for path in ROOT.rglob("*.json") if ".git" not in path.parts]
json_ok = True
for path in json_files:
    try:
        json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        json_ok = False
        failed.append(f"JSON parse {path.relative_to(ROOT)}: {exc}")
check(json_ok, f"all {len(json_files)} JSON files parse")

manifests = list((ROOT / "examples" / "modules").rglob("manifest.json"))
manifest_ok = True
for path in manifests:
    errors = validate_manifest(path)
    if errors:
        manifest_ok = False
        failed.append(f"manifest {path.relative_to(ROOT)}: {', '.join(errors)}")
check(manifest_ok, f"all {len(manifests)} example manifests satisfy runtime schema")

js_files = list((ROOT / "ui-source").rglob("*.js")) + list((ROOT / "examples").rglob("*.js"))
js_ok = True
for path in js_files:
    result = subprocess.run(["node", "--check", str(path)], capture_output=True, text=True)
    if result.returncode:
        js_ok = False
        failed.append(f"JavaScript syntax {path.relative_to(ROOT)}: {result.stderr.strip()}")
check(js_ok, f"all {len(js_files)} JavaScript sources parse")

py_files = list((ROOT / "tools").rglob("*.py")) + list((ROOT / "tests").rglob("*.py")) + list((ROOT / "examples").rglob("*.py"))
py_ok = True
for path in py_files:
    try:
        compile(path.read_text(encoding="utf-8"), str(path), "exec")
    except Exception as exc:
        py_ok = False
        failed.append(f"Python syntax {path.relative_to(ROOT)}: {exc}")
check(py_ok, f"all {len(py_files)} Python sources parse")

secret_patterns = [
    re.compile(rb"-----BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY-----"),
    re.compile(rb"ghp_[A-Za-z0-9]{30,}"),
    re.compile(rb"sk-[A-Za-z0-9]{20,}"),
    re.compile(rb"AIza[0-9A-Za-z_-]{30,}"),
    re.compile(rb"AKIA[0-9A-Z]{16}"),
]
text_suffixes = {".cc", ".cpp", ".c", ".h", ".hpp", ".js", ".ts", ".py", ".json", ".md", ".txt", ".html", ".css", ".cmake"}
secret_hits: list[str] = []
for path in ROOT.rglob("*"):
    if not path.is_file() or ".git" in path.parts or (path.suffix.lower() not in text_suffixes and path.name != "CMakeLists.txt"):
        continue
    data = path.read_bytes()
    if any(pattern.search(data) for pattern in secret_patterns):
        secret_hits.append(str(path.relative_to(ROOT)))
check(not secret_hits, "no known credential/private-key patterns" + (": " + ", ".join(secret_hits) if secret_hits else ""))

# Installed test dependencies (npm .bin links) are not part of the source tree.
symlinks = [str(path.relative_to(ROOT)) for path in ROOT.rglob("*") if path.is_symlink() and ".git" not in path.parts and "node_modules" not in path.parts]
check(not symlinks, "source tree contains no symlinks" + (": " + ", ".join(symlinks) if symlinks else ""))

zip_ok = True
zip_files = list((ROOT / "ui").glob("*.zip"))
for path in zip_files:
    try:
        with zipfile.ZipFile(path) as archive:
            for info in archive.infolist():
                member = PurePosixPath(info.filename)
                mode = (info.external_attr >> 16) & 0xFFFF
                if member.is_absolute() or ".." in member.parts or "\\" in info.filename or stat.S_ISLNK(mode):
                    raise ValueError(f"unsafe member {info.filename}")
            bad = archive.testzip()
            if bad:
                raise ValueError(f"CRC failure {bad}")
    except Exception as exc:
        zip_ok = False
        failed.append(f"embedded ZIP {path.relative_to(ROOT)}: {exc}")
check(zip_ok, f"all {len(zip_files)} embedded ZIPs are safe and intact")

cpp_sources = "\n".join(path.read_text(encoding="utf-8") for path in (ROOT / "src").glob("*.cc"))
captures = [capture for capture in re.findall(r"base::Bind(?:Once|Repeating)\(\s*\[([^\]]*)\]", cpp_sources, re.S) if capture.strip()]
check(not captures, "base::Bind calls use no capturing lambdas")

critical = re.findall(r"(?:void|bool|int|std::string)\s+(Rooted(?:Automation|Modules)[A-Za-z0-9_]+)\s*\([^;]*?\)\s*\{", cpp_sources, re.S)
duplicates = sorted({name for name in critical if critical.count(name) > 1})
check(not duplicates, "critical Automation/Modules global definitions are unique" + (": " + ", ".join(duplicates) if duplicates else ""))

print(f"Phase 6 release audit: {len(passed)} passed, {len(failed)} failed")
for label in failed:
    print("FAIL:", label)
raise SystemExit(1 if failed else 0)
