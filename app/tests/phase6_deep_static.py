#!/usr/bin/env python3
"""Deep source/security regression checks for Phase 6.

These checks supplement phase6_static.py in environments without the Windows
CEF/MSVC runtime. They intentionally verify cross-file invariants that simple
catalog coverage cannot prove.
"""
from __future__ import annotations

import json
import importlib.util
from pathlib import Path
import re
import socket
import struct
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
passed: list[str] = []
failed: list[str] = []


def check(condition: bool, label: str) -> None:
    (passed if condition else failed).append(label)


def read(path: str) -> str:
    return (ROOT / path).read_text(encoding="utf-8")


def balanced_cpp(source: str) -> tuple[bool, str]:
    """Strip comments/strings/raw strings, then check delimiter balance."""
    out: list[str] = []
    i = 0
    n = len(source)
    state = "code"
    quote = ""
    raw_end = ""
    while i < n:
        c = source[i]
        nxt = source[i + 1] if i + 1 < n else ""
        if state == "code":
            if c == "/" and nxt == "/":
                state = "line"; out.extend("  "); i += 2; continue
            if c == "/" and nxt == "*":
                state = "block"; out.extend("  "); i += 2; continue
            # Optional encoding prefix followed by R"delimiter(...
            match = re.match(r'(?:u8|u|U|L)?R"([^ ()\\\t\r\n]{0,16})\(', source[i:])
            if match:
                raw_end = ")" + match.group(1) + '"'
                out.extend(" " * match.end()); i += match.end(); state = "raw"; continue
            match = re.match(r'(?:u8|u|U|L)?(["\'])', source[i:])
            if match:
                quote = match.group(1)
                out.extend(" " * match.end()); i += match.end(); state = "string"; continue
            out.append(c); i += 1; continue
        if state == "line":
            if c == "\n": state = "code"; out.append("\n")
            else: out.append(" ")
            i += 1; continue
        if state == "block":
            if c == "*" and nxt == "/":
                out.extend("  "); i += 2; state = "code"
            else:
                out.append("\n" if c == "\n" else " "); i += 1
            continue
        if state == "raw":
            if source.startswith(raw_end, i):
                out.extend(" " * len(raw_end)); i += len(raw_end); state = "code"
            else:
                out.append("\n" if c == "\n" else " "); i += 1
            continue
        if state == "string":
            if c == "\\" and i + 1 < n:
                out.extend("  "); i += 2; continue
            if c == quote:
                out.append(" "); i += 1; state = "code"; continue
            out.append("\n" if c == "\n" else " "); i += 1
    if state not in {"code", "line"}:
        return False, f"unterminated {state}"
    clean = "".join(out)
    pairs = {"(": ")", "[": "]", "{": "}"}
    closing = {v: k for k, v in pairs.items()}
    stack: list[tuple[str, int]] = []
    for index, char in enumerate(clean):
        if char in pairs: stack.append((char, index))
        elif char in closing:
            if not stack or stack[-1][0] != closing[char]:
                return False, f"unexpected {char} at {index}"
            stack.pop()
    return (not stack, "" if not stack else f"unclosed {stack[-1][0]} at {stack[-1][1]}")


# v2 is generated from registered native dispatch, not the historical v1 totals.
sys.path.insert(0, str(ROOT / "ui-source"))
import api_contract as contract
contract.synchronize(ROOT, "check")
source_contract = json.loads((ROOT / contract.SOURCE).read_text(encoding="utf-8"))
def expected_names(surface):
    return {m["name"] for m in source_contract["methods"] if surface in m["surfaces"] and not m.get("internal", False)}
catalog = json.loads(read("api/rooted-api.catalog.json"))
openapi = json.loads(read("ui/automation-openapi.json"))
manifest_schema = json.loads(read("docs/rooted-module-manifest.schema.json"))
check({m["name"] for m in catalog["methods"]} == expected_names("automation"), "registered Automation methods")
check({m["name"] for m in catalog["moduleMethods"]} == expected_names("module"), "registered Module broker methods")
check(len(catalog["events"]) == 46, "46 push events")
check(openapi.get("openapi") == "3.1.0", "OpenAPI parses as 3.1")
check(manifest_schema.get("$schema", "").endswith("2020-12/schema"), "manifest schema is 2020-12")
setting_schema = manifest_schema["properties"]["settings"]["items"]
option_schema = setting_schema["properties"]["options"]
check(option_schema.get("uniqueItems") is True and option_schema.get("items", {}).get("type") == "string", "manifest select options are unique strings")
check(len(setting_schema.get("oneOf", [])) == 5, "manifest setting defaults are type constrained")

# Functional WebSocket masking regression test for the dependency-free client.
rpc_spec = importlib.util.spec_from_file_location(
    "rooted_rpc_example", ROOT / "examples" / "automation" / "rooted_rpc.py"
)
assert rpc_spec and rpc_spec.loader
rpc_module = importlib.util.module_from_spec(rpc_spec)
rpc_spec.loader.exec_module(rpc_module)
for payload_size in (0, 1, 125, 126, 65535, 65536):
    sender, receiver = socket.socketpair()
    try:
        payload = bytes((index * 31) & 0xFF for index in range(payload_size))
        rpc_module.RootedRpc._send_frame(sender, 0x1, payload)
        first, second = receiver.recv(2)
        length = second & 0x7F
        if length == 126:
            length = struct.unpack("!H", rpc_module.RootedRpc._recv_exact(receiver, 2))[0]
        elif length == 127:
            length = struct.unpack("!Q", rpc_module.RootedRpc._recv_exact(receiver, 8))[0]
        mask = rpc_module.RootedRpc._recv_exact(receiver, 4)
        encoded = rpc_module.RootedRpc._recv_exact(receiver, length)
        decoded = bytes(byte ^ mask[index % 4] for index, byte in enumerate(encoded))
        check(first == 0x81 and bool(second & 0x80) and length == payload_size and decoded == payload,
              f"Python client masks {payload_size}-byte WebSocket frame")
    finally:
        sender.close()
        receiver.close()

automation = read("src/automation.cc")
modules = read("src/modules.cc")
host = read("src/module_host_main.cc")
phase6 = read("ui-source/phase6.js")
builder = read("ui-source/build.py")
settings_html = read("ui/settings.html")

for name, source in [("automation.cc", automation), ("modules.cc", modules), ("module_host_main.cc", host)]:
    ok, detail = balanced_cpp(source)
    check(ok, f"{name} lexical delimiter balance{': ' + detail if detail else ''}")
    check(not re.search(r"->GetKeys\s*\(\s*\)", source), f"{name} has no no-arg CEF GetKeys")

# Public native ABI and integration.
for token in [
    "bool RootedAutomationInitialize()",
    "bool RootedAutomationUiQuery(",
    "std::string RootedAutomationTokenForHost()",
    "std::string RootedAutomationModuleNonce()",
    "bool RootedAutomationRestart(std::string* error)",
]:
    check(token in automation, f"Automation definition: {token.split('(')[0]}")
for token in [
    "bool RootedModulesRpc(const std::string& module_id",
    "bool RootedModulesAuthorize(const std::string& module_id",
    "int RootedModulesAttachedTab(const std::string& module_id)",
]:
    check(token in modules, f"Modules definition: {token.split('(')[0]}")
check("RootedModulesShutdown();" in read("src/rooted_main.cc") and read("src/rooted_main.cc").find("RootedModulesShutdown();") < read("src/rooted_main.cc").find("RootedAutomationShutdown();"), "module host shuts down before WS")
check(re.search(r"add_dependencies\(rooted\s+[^)]*\brooted_module_host\b", read("CMakeLists.txt")), "module host is a required build artifact")

# Automation transport/auth/validation hardening.
for token in [
    "INADDR_LOOPBACK", "SO_EXCLUSIVEADDRUSE", "ConstantTimeEqual",
    "x-rooted-module-nonce", "kAuthTimeoutMs = 3000",
    "kMaxExternalClients = 4", "kMaxMessage = 8 * 1024 * 1024",
    "HttpFailure(socket_value, 429", "header[0] & 0x70",
    "length < 126", "length <= 65535", "oneOf",
    "additionalProperties", "std::atomic<bool> authenticated",
    "std::atomic<bool> counted_external",
]:
    check(token in automation, f"Automation guard: {token}")
check(automation.find("const auto auth_deadline") < automation.find("const bool upgraded = Upgrade"), "auth deadline covers handshake and first frame")
check("first_byte_deadline" in automation and "WaitReadable(socket_value, first_byte_deadline)" in automation, "authenticated idle is distinct from partial-frame timeout")
check("std::lock_guard<std::mutex> state_lock(client->state_mutex)" in automation, "event filters are read under client lock")
check("RootedModulesAuthorize(module_id, method, &reason)" in automation, "module methods and event subscriptions are permission checked")
check("RootedModulesSetAttachedTab(module_id, tab)" in automation and "RootedModulesAttachedTab(module_id)" in automation, "devtools attach/send share module-scoped target")
check("params->SetBool(\"background\", true)" in automation, "tabs.open has explicit safe background default")

# Module trust, persistence, policy and broker hardening.
for token in [
    "ModuleFingerprint", "BCRYPT_SHA256_ALGORITHM", "fingerprint",
    "PathWithin", "module source resolves outside", "ValidHeaderName",
    "ValidHeaderValue", "rule.action != \"modify\"", "kStorageQuota = 4 * 1024 * 1024",
    "kLogRotateAt = 1024 * 1024", "pszVerificationText", "FOF_ALLOWUNDO",
    "JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE", "DuplicateHandle", ".rooted-ai-stage-",
    "previous files were restored", "Host control methods are not exposed",
    "unknown manifest field", "select options must be unique non-empty strings",
    "CREATE_NO_WINDOW | CREATE_SUSPENDED", "ResumeThread(g_host_thread)",
    "cannot create module host watchdog", "cannot start module host watchdog",
    "std::filesystem::remove(launch_path, cleanup_error)",
]:
    check(token in modules, f"Module guard: {token}")
check("state->SetString(\"fingerprint\", it->second.fingerprint)" in modules, "trust approval pins the current fingerprint")
check("if (!SaveState())" in modules and "previous_copy" in modules, "settings mutations roll back on persistence failure")
check("item->HasKey(\"setHeaders\") && !set" in modules, "interceptor validates header object shape")
check("name == \"host\" || name == \"content-length\"" in modules, "interceptor protects transport headers")
check("it->second.manifest\n                           ? it->second.manifest->Copy(false)" in modules, "AI read handles invalid manifests without null dereference")

# Isolated host framing, lifecycle, COM restriction and per-module events.
for token in [
    "std::atomic<SOCKET> socket_", "socket_.exchange(INVALID_SOCKET)",
    "started_.exchange(false)", "HeartbeatLoop", "SO_RCVTIMEO", "SO_SNDTIMEO",
    "expected_accept.empty() || accept != expected_accept", "header[0] & 0x70",
    "length >> 63", "length > kMaxMessage", "candidate_subscriptions",
    "subscription_update_mutex_", "IsSubscribed", "denyGlobal('ActiveXObject')",
    "site->had_error()", "Initialization exceeded 5 seconds", "ExitProcess(0)",
]:
    check(token in host, f"Module host guard: {token}")
check("bridge.IsSubscribed(runtime->id(), name)" in host, "events are delivered only to subscribed modules")
check("wire_method = \"events.unsubscribe\"" in host, "events.off can clear the last subscription")
check("if (!Execute(parser, Utf8ToWide(expression), L\"event\")" in host, "runtime stops after event script failure")

# UI: no token in HTML, auth gate, source-of-truth examples, and settings namespace.
check("ROOTED_TOKEN" not in read("ui/automation.html"), "built Automation HTML has no plaintext token")
for token in [
    "showAutomationExample", "payload.result.authenticated===true",
    "!authenticated", "item.requestExample?.params", "moduleSettingsRoot",
    "settingsModuleSections", 'page === "settings"', "moduleSettingSet",
]:
    check(token in phase6 or token in builder or token in settings_html, f"Phase 6 UI invariant: {token}")
check(".innerHTML" not in phase6 and "insertAdjacentHTML" not in phase6, "Phase 6 dynamic UI is text-only DOM")
check("moduleSettingsRoot" in settings_html and "settingsModuleSections" in settings_html, "built Settings contains module-owned sections")
for setting_type in ["bool", "select", "number", "color", "text"]:
    check(setting_type in phase6, f"Settings UI supports {setting_type}")

# Skills/subagents and AI write boundaries.
ai = read("ui-source/ai.js") + read("ui-source/ai-core.js")
agent = read("ui-source/agent-runtime.js")
for token in ["subagents:false", "subagentSteps:150", "clamp(v.subagentSteps,1,500,150)"]:
    check(token in agent, f"subagent safe default: {token}")
for token in ["tools_allowlist", "max_steps", 'name!=="modulesCreate"', 'name!=="modulesWrite"', "controller.abort"]:
    check(token in ai, f"subagent isolation: {token}")
check('slice(0,12000)' in agent and 'this.limit=5' in agent, 'bounded reports and five background tasks in task pool')
for token in ["seen_skills", "seen_tools", "256 * 1024", "Trim(body).empty()"]:
    check(token in modules, f"skill parser bound: {token}")

# Built documentation bundle is path-safe and complete.
with zipfile.ZipFile(ROOT / "ui/phase6-docs.zip") as archive:
    names = archive.namelist()
    check(all(not Path(name).is_absolute() and ".." not in Path(name).parts for name in names), "docs ZIP has safe paths")
    for required in [
        "docs/AUTOMATION-API.md", "docs/MODULE-API.md",
        "docs/rooted-module-manifest.schema.json", "automation-openapi.json",
        "examples/automation/rooted_rpc.py", "examples/modules/hello-world/main.js",
        "examples/modules/settings-counter/main.js",
    ]:
        check(required in names, f"docs ZIP includes {required}")

# Syntax-check every shipped script that can be checked off-Windows.
commands = [
    ([sys.executable, "-m", "py_compile", "examples/automation/rooted_rpc.py", "tools/generate_phase6_artifacts.py", "tools/phase6_docs.py"], "Python scripts compile"),
    (["node", "--check", "ui-source/phase6.js"], "Phase 6 UI parses"),
    (["node", "--check", "examples/automation/node-jsonrpc.mjs"], "Node Automation example parses"),
    (["node", "--check", "examples/automation/playwright-cdp.mjs"], "Playwright example parses"),
]
for script in sorted((ROOT / "examples/modules").glob("*/main.js")):
    commands.append((["node", "--check", str(script.relative_to(ROOT))], f"Module example parses: {script.parent.name}"))
for command, label in commands:
    result = subprocess.run(command, cwd=ROOT, text=True, capture_output=True)
    check(result.returncode == 0, label + ("" if result.returncode == 0 else f": {result.stderr.strip()}"))

print(f"Phase 6 deep static: {len(passed)} passed, {len(failed)} failed")
for label in failed:
    print("FAIL:", label)
if failed:
    raise SystemExit(1)
