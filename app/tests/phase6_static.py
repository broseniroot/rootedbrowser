#!/usr/bin/env python3
"""Offline Phase 6 acceptance/regression suite.

It validates generated artifacts, public docs coverage, protocol examples and
security/lifecycle guards without requiring Windows or a running CEF binary.
The Windows runtime checklist remains a separate manual gate.
"""
from __future__ import annotations

import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import socket
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
FAILURES: list[str] = []
PASSES: list[str] = []


def check(condition: bool, message: str) -> None:
    if condition:
        PASSES.append(message)
    else:
        FAILURES.append(message)


def text(path: str) -> str:
    return (ROOT / path).read_text(encoding="utf-8")


def run(command: list[str], label: str) -> None:
    result = subprocess.run(command, cwd=ROOT, text=True, capture_output=True)
    check(result.returncode == 0, label)
    if result.returncode:
        FAILURES.append(f"{label} output: {result.stdout}{result.stderr}")


def section(document: str, heading: str) -> str:
    start = document.find(heading)
    if start < 0:
        return ""
    next_heading = document.find("\n### `", start + len(heading))
    return document[start:] if next_heading < 0 else document[start:next_heading]


# 1. Generated catalog/OpenAPI/schema and deterministic metrics.
# v2 is generated from registered native dispatch, not the historical v1 totals.
sys.path.insert(0, str(ROOT / "ui-source"))
import api_contract as contract
contract.synchronize(ROOT, "check")
source_contract = json.loads((ROOT / contract.SOURCE).read_text(encoding="utf-8"))
def expected_names(surface):
    return {m["name"] for m in source_contract["methods"] if surface in m["surfaces"] and not m.get("internal", False)}
catalog_path = ROOT / "api/rooted-api.catalog.json"
catalog = json.loads(catalog_path.read_text(encoding="utf-8"))
methods = catalog["methods"]
module_methods = catalog["moduleMethods"]
events = catalog["events"]
check({m["name"] for m in methods} == expected_names("automation"), "catalog covers registered Automation methods")
check({m["name"] for m in module_methods} == expected_names("module"), "catalog covers registered Module methods")
check(len(events) == 46, "catalog contains exactly 46 push events")
check(len({x["name"] for x in methods}) == len(methods), "Automation method names are unique")
check(len({x["name"] for x in module_methods}) == len(module_methods), "Module method names are unique")
check(len({x["name"] for x in events}) == len(events), "event names are unique")
check("download.finished" in {x["name"] for x in events}, "spec event download.finished is shipped")
check("download.completed" not in {x["name"] for x in events}, "obsolete download.completed is absent")
for item in methods + module_methods:
    check(all(key in item for key in ("params", "permissions", "status", "transport", "minApi")), f"v2 method contract: {item['name']}")
for item in events:
    check("notificationExample" in item, f"event payload example: {item['name']}")
openapi = json.loads(text("ui/automation-openapi.json"))
check(openapi["openapi"] == "3.1.0", "OpenAPI 3.1 document parses")
check(openapi["x-rooted-methods"] == methods, "OpenAPI covers every Automation method and parameter schema")
check(openapi["x-rooted-events"] == events, "OpenAPI includes current event payloads")
check(openapi["paths"] == {} and "WebSocket JSON-RPC" in openapi["info"]["description"], "WebSocket contract does not advertise a nonexistent HTTP endpoint")
check(openapi["x-rooted-apiRevision"] == catalog["apiRevision"], "OpenAPI revision matches compiled catalog")
schema = json.loads(text("docs/rooted-module-manifest.schema.json"))
check(schema.get("$schema", "").endswith("2020-12/schema"), "manifest uses JSON Schema 2020-12")
check(set(schema["required"]) == {"id", "name", "version", "entry", "permissions"}, "manifest required fields are exact")

# 2. Generated C++ catalog reconstruction and literal-size guard.
header = text("src/automation_catalog.generated.h")
literals = re.findall(r'R"ROOTED_API\((.*?)\)ROOTED_API"', header, re.S)
check(bool(literals), "generated C++ catalog has segmented raw literals")
check(max(map(len, literals), default=0) < 16_000, "every MSVC raw string literal is below 16 KiB")
check(json.loads("".join(literals)) == catalog, "native catalog bytes equal JSON source")

# 3. Public documentation completeness.
automation_doc = text("docs/AUTOMATION-API.md")
module_doc = text("docs/MODULE-API.md")
for required in ["## Оглавление", "Архитектура", "Быстрый старт", "Соединение и аутентификация", "JSON-RPC 2.0", "Push-события", "CDP / Playwright", "Надёжность и жизненный цикл", "Troubleshooting", "Известные ограничения"]:
    check(required in automation_doc, f"Automation guide section: {required}")
# The Automation narrative explicitly preserves v1 examples; current v2 schemas
# live in the generated help, catalog and OpenAPI. Keep checking each v1 example.
check("app.apiSchema" in automation_doc and "x-rooted-methods" in automation_doc, "Automation guide links authoritative v2 schema")
legacy = [m for m in source_contract["methods"] if "automation" in m["surfaces"] and m.get("requestExample")]
for item in legacy:
    heading = f"### `{item['name']}`"
    body = section(automation_doc, heading)
    check(automation_doc.count(heading) == 1, f"Automation guide unique v1 heading: {item['name']}")
    check(all(marker in body for marker in ("Сигнатура:", "Запрос:", "Успешный ответ:", "Пример ошибки:", "Guard'ы")), f"Automation v1 full example: {item['name']}")
for item in events:
    body = section(automation_doc, f"### `{item['name']}`")
    check('"method": "event"' in body, f"Automation guide event payload: {item['name']}")
for item in module_methods:
    heading = f"### `{item['name']}`"
    body = section(module_doc, heading)
    check(module_doc.count(heading) == 1, f"Module v2 unique method heading: {item['name']}")
    schemas = re.findall(r"```json\n(.*?)\n```", body, re.S)
    check(any(json.loads(value) == item["params"] for value in schemas), f"Module v2 exact parameter schema: {item['name']}")
help_data = json.loads(text("docs/browser-help.json"))
automation_help = next(t for t in help_data["topics"] if t["id"] == "automation-v1")
module_help = next(t for t in help_data["topics"] if t["id"] == "module-api-v2")
check(automation_help["methods"] == methods and module_help["methods"] == module_methods, "generated browser help covers both v2 surfaces")
check("5000" in automation_doc and "2000" in automation_doc and "4 МиБ" in automation_doc and "1 МиБ" in automation_doc, "Automation reliability constants documented")

# 4. Native Automation implementation guards and dispatcher coverage.
automation_cc = text("src/automation.cc")
inventory = contract.dispatch_inventory(ROOT)
check("RootedModuleV2ExternalRpc(method,params" in automation_cc, "Automation forwards explicitly exposed v2 methods")
registered = {m["name"]: m for m in source_contract["methods"]}
for item in methods:
    dispatcher = registered[item["name"]]["dispatcher"]
    check(item["name"] in inventory[dispatcher], f"native {dispatcher} dispatch contains {item['name']}")
for token in ["INADDR_LOOPBACK", "SO_EXCLUSIVEADDRUSE", "kAuthTimeoutMs = 3000", "kMaxExternalClients = 4", "kMaxMessage = 8 * 1024 * 1024", "ConstantTimeEqual", "DPAPI", "HttpFailure(socket_value, 429", "CloseClient(client, 1001", "header[0] & 0x70", "tabs.open", "params->SetBool(\"background\", true)"]:
    check(token in automation_cc, f"Automation security/lifecycle guard: {token}")
check("void Success(const CefString&" in automation_cc and "void Success(const void* data, size_t data_size)" in automation_cc, "CEF callback implements text and binary Success")
check("std::chrono::seconds(60)" in automation_cc, "RPC dispatch has bounded 60 second timeout")

# 5. Module scanner, broker, path, storage, trust and host lifecycle.
modules_cc = text("src/modules.cc")
host_cc = text("src/module_host_main.cc")
module_v2_cc = text("src/module_api_v2.cc")
for item in module_methods:
    check(f'"{item["name"]}"' in modules_cc or f'"{item["name"]}"' in host_cc or f"'{item['name']}'" in host_cc or f'"{item["name"]}"' in automation_cc or f'"{item["name"]}"' in module_v2_cc, f"Module implementation exposes {item['name']}")
for token in ["PathWithin", "_wcsicmp", "module source resolves outside", "kStorageQuota = 4 * 1024 * 1024", "kLogRotateAt = 1024 * 1024", "TaskDialogIndirect", "pszVerificationText", "FOF_ALLOWUNDO", "JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE", "WaitForSingleObject(g_host_process, 2000)", "g_host_watchdog", "HandleUnexpectedHostExit", ".rooted-ai-stage-", "previous files were restored", "Host control methods are not exposed"]:
    check(token in modules_cc, f"Module native guard: {token}")
for token in ["PathWithin", "sec-websocket-accept", "WebSocketAccept", "Initialization exceeded 5 seconds", "WaitForMultipleObjects", "runtime->Start()", "site->had_error()", "ExitProcess(0)"]:
    check(token in host_cc, f"Module host guard/lifecycle: {token}")
check(host_cc.find("for (const auto& runtime : runtimes) {\n    runtime->Start();") >= 0, "module initialization is sequential and bounded")
check("rooted_module_host" in text("CMakeLists.txt") and re.search(r"add_dependencies\(rooted\s+[^)]*\brooted_module_host\b", text("CMakeLists.txt")), "module host is built and shipped with rooted")
check("RootedModulesShutdown();" in text("src/rooted_main.cc") and text("src/rooted_main.cc").find("RootedModulesShutdown();") < text("src/rooted_main.cc").find("RootedAutomationShutdown();"), "module host stops before Automation server")

# 6. Shields priority and scheme assets/CSP.
shields_cc = text("src/shields.cc")
check("RootedModuleV2BeforeRequest(request" in shields_cc and "RootedModulesIntercept(request)" in shields_cc, "request.before hooks and legacy interceptors are wired")
scheme_cc = text("src/scheme.cc")
for asset in ["/automation.html", "/modules.html", "/automation-openapi.json", "/rooted-automation-api.md", "/rooted-module-api.md", "/rooted-module-manifest.schema.json", "/phase6-docs.zip"]:
    check(f'"{asset}"' in scheme_cc, f"rooted:// whitelist includes {asset}")
check('path=="/automation.html"?"ws://127.0.0.1:*":"\'none\'"' in scheme_cc, "only Automation page receives loopback WebSocket CSP")

# 7. AI aliases, skills snapshots and bounded subagents.
ai_cc = text("src/ai.cc")
ai_js = text("ui-source/ai.js")
ai_core = text("ui-source/ai-core.js")
agent_runtime = text("ui-source/agent-runtime.js")
for alias in ["modulesList", "modulesReadCode", "modulesAnalyzeCode", "modulesWrite", "modulesCreate"]:
    check(f'"{alias}"' in ai_cc and any(t["name"] == alias for t in source_contract["aiTools"]) and "const tools = contract.aiTools" in ai_core, f"provider-safe native/tool alias: {alias}")
for token in ["subagents:false", "subagentSteps:150", "clamp(v.subagentSteps,1,500,150)"]:
    check(token in agent_runtime, f"subagent safe default: {token}")
for token in ["Максимальная глубина подагента: 1", "tools_allowlist", "max_steps", 'name!=="modulesCreate"', 'name!=="modulesWrite"', "run.children", "controller.abort"]:
    check(token in ai_js or token in ai_core, f"subagent bound/allowlist guard: {token}")
check('slice(0,12000)' in agent_runtime and 'this.limit=5' in agent_runtime, 'bounded reports and five background tasks in task pool')
for token in ["skill:skill?{id:skill.id", "prompt:skill.prompt", "tools:Array.isArray(skill.tools)", "toolAllowlist:item.skill?.tools"]:
    check(token in ai_js, f"queued skill snapshot/allowlist: {token}")
for token in ["seen_skills", "seen_tools", "256 * 1024", "Trim(body).empty()"]:
    check(token in modules_cc, f"skill parser guard: {token}")

# 8. Example syntax and manifest coverage.
run(["python3", "-m", "py_compile", "examples/automation/rooted_rpc.py", "tools/generate_phase6_artifacts.py", "tools/phase6_docs.py"], "Python examples/generators compile")
run(["node", "--check", "examples/automation/node-jsonrpc.mjs"], "Node JSON-RPC example syntax")
run(["node", "--check", "examples/automation/playwright-cdp.mjs"], "Playwright example syntax")
for script in sorted((ROOT / "examples/modules").glob("*/main.js")):
    run(["node", "--check", str(script.relative_to(ROOT))], f"module example syntax: {script.parent.name}")
permission_names = set(schema["properties"]["permissions"]["items"]["enum"])
setting_types = {"bool", "select", "string", "number", "color"}
for manifest_path in sorted((ROOT / "examples/modules").glob("*/manifest.json")):
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    check(re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,79}", manifest.get("id", "")) is not None, f"valid example id: {manifest_path.parent.name}")
    check((manifest_path.parent / manifest.get("entry", "")).is_file(), f"example entry exists: {manifest_path.parent.name}")
    check(set(manifest.get("permissions", [])) <= permission_names, f"example permissions valid: {manifest_path.parent.name}")
    check(all(x.get("type") in setting_types for x in manifest.get("settings", [])), f"example settings valid: {manifest_path.parent.name}")
counter = json.loads(text("examples/modules/settings-counter/manifest.json"))
check({x["type"] for x in counter["settings"]} == setting_types, "settings-counter demonstrates all five control types")
check((ROOT / "examples/modules/hello-world/main.js").is_file(), "hello-world module shipped")

# Exercise Python client frame masking and frame reader without ROOTED.
spec = importlib.util.spec_from_file_location("rooted_rpc_example", ROOT / "examples/automation/rooted_rpc.py")
module = importlib.util.module_from_spec(spec)
assert spec.loader
spec.loader.exec_module(module)
left, right = socket.socketpair()
try:
    module.RootedRpc._send_frame(left, 0x1, b'{"ok":true}')
    first, second = right.recv(2)
    length = second & 0x7F
    mask = right.recv(4)
    payload = right.recv(length)
    decoded = bytes(byte ^ mask[index % 4] for index, byte in enumerate(payload))
    check(first == 0x81 and second & 0x80 and decoded == b'{"ok":true}', "Python client emits valid masked text frame")
finally:
    left.close(); right.close()

# 9. UI build outputs and downloadable bundle.
for asset in ["ui/automation.html", "ui/modules.html", "ui/rooted-automation-api.md", "ui/rooted-module-api.md", "ui/rooted-module-manifest.schema.json", "ui/automation-openapi.json", "ui/phase6-docs.zip", "preview.html"]:
    check((ROOT / asset).is_file() and (ROOT / asset).stat().st_size > 0, f"built UI asset: {asset}")
with zipfile.ZipFile(ROOT / "ui/phase6-docs.zip") as archive:
    names = archive.namelist()
    check(all(not Path(name).is_absolute() and ".." not in Path(name).parts for name in names), "docs ZIP paths are safe")
    for required in ["docs/AUTOMATION-API.md", "docs/MODULE-API.md", "docs/rooted-module-manifest.schema.json", "automation-openapi.json", "examples/automation/rooted_rpc.py", "examples/modules/hello-world/main.js", "examples/modules/settings-counter/main.js"]:
        check(required in names, f"docs ZIP includes {required}")

# 10. No capturing lambda passed to CEF bind and no accidental plaintext secret.
for cpp in (ROOT / "src").glob("*.cc"):
    source = cpp.read_text(encoding="utf-8")
    bind_captures = re.findall(r"base::Bind(?:Once|Repeating)\s*\(\s*\[([^\]]*)\]", source)
    check(all(not capture.strip() for capture in bind_captures), f"CEF Bind has no capturing lambda: {cpp.name}")
secret_patterns = [r"sk-[A-Za-z0-9]{24,}", r"AIza[0-9A-Za-z_-]{30,}", r"-----BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY-----"]
scan_files = [ROOT / "api/rooted-api.catalog.json", ROOT / "docs/AUTOMATION-API.md", ROOT / "docs/MODULE-API.md"]
check(not any(re.search(pattern, path.read_text(encoding="utf-8")) for pattern in secret_patterns for path in scan_files), "generated public assets contain no credential-shaped secret")

print(f"Phase 6 static acceptance: {len(PASSES)} passed, {len(FAILURES)} failed")
for failure in FAILURES:
    print("FAIL:", failure)
if FAILURES:
    raise SystemExit(1)
print("catalog sha256:", hashlib.sha256(catalog_path.read_bytes()).hexdigest())
