#!/usr/bin/env python3
"""Generate/check the compiled API, public docs and AI schema (stdlib only).

api/rooted-api.source.json owns permissions, schemas, availability and events.
Native dispatch is checked in BOTH directions; undocumented/internal methods are
never silently inferred from a prefix. Add a handler and a contract entry, then
run build.py: all enumerations are regenerated without editing prose.

Normal builds reject tampered generated files, then regenerate if source changed.
--check is read-only, including on stale revisions. --write is an explicit repair.
"""
from pathlib import Path
import argparse
import hashlib
import json
import re
import sys

ROOT = Path(__file__).resolve().parent.parent
SOURCE = "api/rooted-api.source.json"
LOCK = "api/api-generation.lock.json"

# Prose for a contract a module author cannot guess from the method tables:
# manifest.settings is validated in src/modules.cc (ValidateSettings), so the
# limits below must stay in step with that function.
# English reference prose stays separate from localized runtime summaries.
MODULE_SUMMARIES_EN = {
    "ai.chat": "Open ROOTED AI with a draft without sending it.",
    "ai.status": "Read panel and task status without conversation content.",
    "app.info": "Read the browser version, API version and active ports.",
    "cookies.delete": "Delete a cookie for the current URL.",
    "cookies.list": "Read cookies for the current URL, including HttpOnly cookies.",
    "cookies.set": "Set a cookie within the current URL's scope.",
    "crash.list": "List local crash files without reading their contents.",
    "devtools.attach": "Attach to a web tab for restricted CDP calls.",
    "devtools.send": "Call an allowed CDP method on the attached tab.",
    "dom.click": "Click an existing element.",
    "dom.fill": "Fill a regular text field. Password and file inputs are excluded.",
    "dom.findText": "Find literal text in a document.",
    "dom.inspect": "Read one element and its safe state.",
    "dom.query": "Query a CSS selector with pagination.",
    "dom.scroll": "Scroll the document or an element by up to 3000 pixels per call.",
    "dom.select": "Select a value in a native select control.",
    "dom.snapshot": "Read a filtered snapshot of DOM content, text and element IDs.",
    "dom.waitFor": "Wait locally for a selector, text or state for up to 6000 ms.",
    "events.unsubscribe": "Unsubscribe on this WebSocket connection.",
    "interceptor.register": "Register declarative rules to observe, modify or block requests after native filtering.",
    "logs.read": "Read the end of debug.log or modules.log. Arbitrary paths are unavailable.",
    "nav.back": "Go back.",
    "nav.forward": "Go forward.",
    "nav.navigate": "Navigate a specific tab to an HTTP or HTTPS URL.",
    "nav.reload": "Reload a tab.",
    "net.log": "Read network events recorded since net.start.",
    "net.responseBody": "Read the body of a previously captured response.",
    "net.start": "Start bounded network, console and script monitoring.",
    "page.extract": "Extract element text with pagination.",
    "page.screenshot": "Capture the viewport with fields and frames masked.",
    "page.source": "Read live HTML with password values removed.",
    "ping": "Check API availability.",
    "settings.get": "Read the current module settings.",
    "settings.register": "Retrieve the validated settings schema and current values.",
    "settings.set": "Update one of this module's settings according to its manifest.",
    "storage.delete": "Delete a key in this module's storage.",
    "storage.get": "Read a value from this module's storage namespace.",
    "storage.set": "Store a JSON value within the total quota of 4 MiB.",
    "tabs.activate": "Activate a tab and its window.",
    "tabs.close": "Close a tab by stable tabId.",
    "tabs.list": "List HTTP and HTTPS tabs across windows, excluding internal pages.",
    "tabs.open": "Open an HTTP or HTTPS tab in the background by default.",
    "ui.badge": "Set a short module badge.",
    "ui.notify": "Show a local system notification."
}

SETTINGS_DESCRIPTOR_DOC = """## Settings descriptor (`manifest.settings`)

A module can declare up to 64 controls. Unknown fields cause installation to fail.

| Field | Required | Rules |
|---|---|---|
| `key` | Yes | Unique within the module, matching `[A-Za-z0-9][A-Za-z0-9._-]{0,79}` |
| `type` | Yes | One of `bool`, `string`, `number`, `select`, `color` |
| `label` | Yes | Nonempty, up to 160 bytes |
| `description` | No | Up to 1000 bytes |
| `options` | Only for `select` | 1..64 unique nonempty strings of up to 160 bytes each. Other types reject this field. |
| `default` | No | Must match the type and options |

Defaults are false, zero, the first option, `#5e9fe8` or an empty string for boolean, number, select, color and string controls respectively. The same rules apply to defaults and `settings.set`. Strings and colors allow up to 2048 bytes. Colors must match `#RRGGBB` or `#RRGGBBAA`. Numbers can include fractions. A selection must be one of the declared options.

Settings apply to the entire module. A change emits `modules.changed` with `reason=settings`. Read the new value immediately with `settings.get`. Existing mounts receive the updated `api.settings` on the next application.

```json
"settings": [
  {"key": "text", "type": "string", "label": "Badge text", "default": "Sample item"},
  {"key": "accent", "type": "color", "label": "Accent", "default": "#5e9fe8"},
  {"key": "corner", "type": "select", "label": "Corner", "options": ["top", "bottom"]}
]
```

Validation errors include `unknown settings field: <name>`, `invalid or duplicate settings key/type`, `settings label is required and limited to 160 bytes`, `settings description must be a string up to 1000 bytes`, `select setting requires 1..64 options`, `select options must be unique non-empty strings up to 160 bytes`, `settings options are only valid for select controls`, `setting default does not match its type/options`.

"""
CODE = ("src/modules.cc", "src/module_api_v2.cc", "src/automation.cc",
        "src/module_host_main.cc", "src/ai.cc", "ui-source/design-api.js",
        "ui-source/ai-core.js", "ui-source/ai.js", "ui-source/module-design.js",
        "src/shell.cc", "src/module_ext.cc", "ui-source/build.py")

class ContractError(RuntimeError): pass

def encoded(value):
    return (json.dumps(value, ensure_ascii=False, indent=2) + "\n").encode("utf-8")

def digest(value): return hashlib.sha256(value).hexdigest()

def require(condition, message):
    if not condition: raise ContractError(message)

def load(root, path): return json.loads((root/path).read_text(encoding="utf-8"))

def cpp_tokens(text):
    """Minimal C++ lexer: ignore comments and treat quoted/raw strings atomically.

    This deliberately does not parse arbitrary C++ expressions. Dispatch must use
    exact method comparisons or the checked operations map; unknown patterns fail
    closed instead of pretending to extract methods from comments/JS strings.
    """
    tokens = []
    i = 0
    while i < len(text):
        if text[i].isspace(): i += 1; continue
        if text.startswith("//", i):
            end = text.find("\n", i); i = len(text) if end < 0 else end; continue
        if text.startswith("/*", i):
            end = text.find("*/", i+2); require(end >= 0, "Unclosed C++ comment")
            i = end+2; continue
        if text.startswith('R"', i):
            end = text.find("(", i+2); require(end >= 0, "Invalid C++ raw string")
            delimiter = text[i+2:end]; finish = text.find(")"+delimiter+'"', end+1)
            require(finish >= 0, "Unclosed C++ raw string")
            tokens.append(("raw", text[end+1:finish])); i = finish+len(delimiter)+2; continue
        if text[i] in "\"'":
            quote = text[i]; j = i+1
            while j < len(text):
                if text[j] == "\\": j += 2; continue
                if text[j] == quote: break
                j += 1
            require(j < len(text), "Unclosed C++ string")
            tokens.append(("string" if quote == '"' else "char", text[i+1:j])); i = j+1; continue
        match = re.match(r"[A-Za-z_]\w*|==|!=|::|&&|\|\||->|[^\s]", text[i:])
        value = match.group(); tokens.append(("code", value)); i += len(value)
    return tokens

def block(tokens, name):
    indexes = [i for i,t in enumerate(tokens) if t == ("code", name)]
    for i in indexes:
        j = i+1
        if j >= len(tokens) or tokens[j][1] != "(": continue
        depth = 1; j += 1
        while j < len(tokens) and depth:
            if tokens[j] == ("code", "("): depth += 1
            if tokens[j] == ("code", ")"): depth -= 1
            j += 1
        if j >= len(tokens) or tokens[j] != ("code", "{"): continue
        start = j+1; depth = 1; j += 1
        while j < len(tokens) and depth:
            if tokens[j] == ("code", "{"): depth += 1
            if tokens[j] == ("code", "}"): depth -= 1
            j += 1
        require(depth == 0, "Unclosed function: " + name)
        return tokens[start:j-1]
    raise ContractError("Dispatcher function not found: " + name)

def compared(tokens, variable="method"):
    found = set()
    for i in range(len(tokens)-2):
        a,b,c = tokens[i:i+3]
        if a == ("code", variable) and b[1] in {"==","!="} and c[0] == "string": found.add(c[1])
        if c == ("code", variable) and b[1] in {"==","!="} and a[0] == "string": found.add(a[1])
    return found

def initializer(tokens, name):
    for i,t in enumerate(tokens):
        if t != ("code", name): continue
        j=i+1
        if j >= len(tokens) or tokens[j][1] != "=": continue
        j += 1
        if tokens[j][1] != "{": continue
        start=j+1;depth=1;j+=1
        while j < len(tokens) and depth:
            if tokens[j] == ("code","{"):depth+=1
            if tokens[j] == ("code","}"):depth-=1
            j+=1
        return tokens[start:j-1]
    raise ContractError("Checked initializer missing: " + name)

def map_keys(tokens):
    return {tokens[i+1][1] for i in range(len(tokens)-3)
            if tokens[i] == ("code","{") and tokens[i+1][0] == "string"
            and tokens[i+2] == ("code",",") and tokens[i+3][0] == "string"}

def dispatch_inventory(root):
    def tokens(file): return cpp_tokens((root/file).read_text(encoding="utf-8"))
    module=block(tokens("src/modules.cc"),"RootedModulesRpc")
    v2=block(tokens("src/module_api_v2.cc"),"RootedModuleV2Rpc")
    auto=block(tokens("src/automation.cc"),"DispatchOnUi")
    wire=block(tokens("src/automation.cc"),"HandleRequest")
    memory=block(tokens("src/module_host_main.cc"),"MemoryCall")
    memory_names=compared(memory)
    # Prefix branches are delegation/denial gates, never a method registry.
    # Any new prefix handler must be made explicit before it can pass coverage.
    for label, body, permitted in (
        ("module",module,{"host.","storage."}),
        ("v2",v2,set()),
        ("automation",auto,{"system.","media.","browser.chrome.","browser.window.","design."}),
        ("transport",wire,set()), ("host-memory",memory,set())):
        prefixes={body[i+4][1] for i in range(len(body)-4)
                  if body[i:i+4]==[("code","method"),("code","."),("code","rfind"),("code","(")]
                  and body[i+4][0]=="string"}
        require(prefixes <= permitted,"Undeclared prefix dispatch in "+label+": "+str(sorted(prefixes-permitted)))
    # Host-local memory is deliberately rejected at the browser RPC boundary.
    result={"module":compared(module),"v2":compared(v2)-memory_names,
            "automation":compared(auto)|map_keys(initializer(auto,"operations")),
            "transport":compared(wire),"host-memory":memory_names}
    native=block(tokens("src/ai.cc"),"Tool")
    ai=compared(native,"op")|{v for k,v in initializer(native,"methods") if k=="string"}|map_keys(initializer(native,"module_ops"))
    result["ai-native"]=ai
    return result

def design_methods(root):
    text=(root/"ui-source/design-api.js").read_text(encoding="utf-8")
    match=re.search(r"window\.RootedDesign\s*=\s*Object\.freeze\(\{(.*?)\}\);",text,re.S)
    require(match,"RootedDesign public registry missing")
    # Commas inside calls/arrow expressions are not method separators.
    parts=[];depth=0;start=0
    for i,c in enumerate(match[1]):
        if c in "({[":depth+=1
        elif c in ")}]":depth-=1
        elif c=="," and depth==0:parts.append(match[1][start:i].strip());start=i+1
    parts.append(match[1][start:].strip())
    return sorted({re.match(r"[A-Za-z_]\w*",x)[0] for x in parts if x and re.match(r"[A-Za-z_]\w*",x)}-{"api","version"})

def verify_source(root, source, help_data):
    permissions=source["permissions"]
    require(len(permissions)==len(set(permissions)),"Duplicate permission")
    require("design" not in permissions and "design.scoped" in permissions,"Design must remain scoped-only")
    entries=source["methods"];names=[m["name"] for m in entries]
    require(len(names)==len(set(names)),"Duplicate method in authoritative contract")
    inventory=dispatch_inventory(root)
    modules_cpp=(root/"src/modules.cc").read_text(encoding="utf-8")
    require("const auto& allowed = RootedApiPermissions();" in modules_cpp,
            "Manifest validator must consume generated permissions")
    require(block(cpp_tokens(modules_cpp), "PermissionFor") == cpp_tokens("return RootedModulePermissionFor(method);"),
            "PermissionFor must consume the exact generated method table")
    require("RootedModulePermissionTable().at(method)" in modules_cpp,
            "Authorization must enforce all generated permissions")
    for dispatcher in ("module","v2","automation","transport","host-memory"):
        expected={m["name"] for m in entries if m["dispatcher"]==dispatcher}
        actual=inventory[dispatcher]
        require(expected==actual,"Dispatch coverage drift in %s: missing contract=%s; missing implementation=%s" %
                (dispatcher,sorted(actual-expected),sorted(expected-actual)))
    for m in entries:
        require(m.get("status") in {"available","limited","unavailable","experimental"},"Missing availability: "+m["name"])
        require(all(p in permissions for p in m["permissions"]),"Unknown permission for "+m["name"])
        require(m["permission"]==(m["permissions"][0] if m["permissions"] else ""),"Primary permission drift: "+m["name"])
        params=m["params"]
        require(params.get("type")=="object" and "required" in params,"Missing explicit parameter schema: "+m["name"])
        require(set(params["required"])<=set(params.get("properties",{})),"Required parameter is not declared: "+m["name"])
        require(m["internal"] or any(s in {"module","automation"} for s in m["surfaces"]),"Method is neither documented nor internal: "+m["name"])
    ai_names={t["name"] for t in source["aiTools"]}
    require(len(ai_names)==len(source["aiTools"]),"Duplicate AI tool")
    internal_ai=set(source.get("internalAiTools",["designElement"]))
    ui_only={"askUser","plan","runSubagent","handoff","otpWait","toolResultRead","attachMedia"}
    require(ai_names-ui_only == inventory["ai-native"]-internal_ai,
            "AI schema/native dispatch drift: missing schema=%s; missing native=%s" %
            (sorted(inventory["ai-native"]-internal_ai-ai_names),sorted(ai_names-ui_only-inventory["ai-native"])))
    ui=(root/"ui-source/ai.js").read_text(encoding="utf-8")
    for name in ui_only:
        require(re.search(r'["\']'+name+r'["\']',ui),"UI-only AI handler missing: "+name)
    event_names=[e["name"] for e in source["events"]]
    require(len(set(event_names))==len(event_names),"Duplicate event")
    v2_cpp=(root/"src/module_api_v2.cc").read_text(encoding="utf-8")
    require(compared(block(cpp_tokens(v2_cpp),"systemValue"),"n")==set(source["systemVars"]),
            "System variable registry drift")
    require("RootedApiIsKnownEvent(e)" in v2_cpp and
            "return RootedApiIsKnownEvent(name);" in (root/"src/automation.cc").read_text(encoding="utf-8"),
            "Both event registries must consume the generated event table")
    known=set(names)|set(event_names)|set(source["systemVars"])|set(permissions)
    namespaces={name.split(".")[0] for name in names if "." in name}
    pattern=r"\b(?:"+"|".join(sorted(namespaces))+r")\.[A-Za-z_]\w*(?:\.[A-Za-z_]\w*)*"
    # Non-method file references are explicit, tiny and checked in regression tests.
    non_methods={"design.json"}
    identifiers=ai_names | {name.rsplit(".",1)[-1] for name in known}
    def schema_identifiers(value):
        if isinstance(value,dict):
            identifiers.update(value.get("properties",{}))
            for child in value.values(): schema_identifiers(child)
        elif isinstance(value,list):
            for child in value: schema_identifiers(child)
    schema_identifiers(source)
    # External service calls / result-field names are not ROOTED methods.
    identifiers.update({"getUpdates","sendRichMessage","totalElements","nextOffset","customCSS","mediaError","apiRevision"})
    for topic in help_data["topics"]:
        for p in topic.get("permissionRefs",[]):
            require(p in permissions,"Unknown permission in topic "+topic["id"]+": "+p)
        text=topic["text"]
        for name in re.findall(pattern,text):
            require(name in known or name in non_methods,"Unknown method/event in topic "+topic["id"]+": "+name)
        for p in re.findall(r'(?:permission|разрешени[а-я]*)\s+[`"\']([a-z][a-z.]*)[`"\']',text,re.I):
            require(p in permissions,"Unknown permission in topic "+topic["id"]+": "+p)
        for name in re.findall(r'\b([a-z][a-zA-Z]+)\(',text):
            require(name in ai_names or name in design_methods(root) or name == "http","Unknown callable in topic "+topic["id"]+": "+name)
        for name in re.findall(r'\b[a-z]+[A-Z][A-Za-z0-9]*\b',text):
            require(name in identifiers,"Unrecognized API identifier in topic "+topic["id"]+": "+name)
    return inventory

def cpp_string_function(name, value):
    text=json.dumps(value,ensure_ascii=False,separators=(",",":"))
    delimiter="ROOTED_API"
    require(')'+delimiter+'"' not in text,"C++ raw delimiter collision")
    parts=["inline std::string "+name+"() {\n  std::string result;\n  result.reserve("+str(len(text.encode("utf-8")))+");\n"]
    for i in range(0,len(text),2048):parts.append('  result += R"'+delimiter+'('+text[i:i+2048]+')'+delimiter+'";\n')
    return "".join(parts)+"  return result;\n}\n"

def compact(method):
    keys=("name","permission","permissions","params","status","summary","transport","minApi","externalGuard","additionalGrant")
    return {k:method[k] for k in keys if k in method}

def render(root, source, help_data, inventory):
    files={}
    evidence={p:digest((root/p).read_text(encoding="utf-8").encode("utf-8")) for p in CODE}
    revision="api-"+digest(encoded({"contract":source,"help":help_data,"code":evidence,"generator":digest(Path(__file__).read_bytes())}))[:20]
    modules=[compact(m) for m in source["methods"] if "module" in m["surfaces"] and not m["internal"]]
    automation=[compact(m) for m in source["methods"] if "automation" in m["surfaces"] and not m["internal"]]
    common={"apiRevision":revision,"permissions":source["permissions"],"events":source["events"]}
    vars=[{"name":v,"type":"value"} for v in source["systemVars"]]
    module_schema={"api":"rooted.module/v2",**common,"methods":modules,"vars":vars,"source":"compiled system.list"}
    auto_schema={"api":"rooted.automation/v2",**common,"methods":automation,"source":"compiled app.apiSchema"}
    ai_schema={"api":"rooted.ai-tools/v1","apiRevision":revision,"tools":source["aiTools"]}
    catalog={k:source[k] for k in ("schemaVersion","product","automationApiVersion","moduleApiVersion","transport","errors")}
    catalog.update(common,methods=automation,moduleMethods=modules,
                   hostMethods=[compact(m) for m in source["methods"] if m["internal"]],aiTools=source["aiTools"])
    for path in ("api/rooted-api.catalog.json","rooted-api.catalog.json","ui/rooted-api.catalog.json"):
        files[path]=encoded(catalog)
    schema=json.loads(json.dumps(source["manifestSchema"]))
    schema["properties"]["permissions"]["items"]["enum"]=source["permissions"]
    files["docs/rooted-module-manifest.schema.json"]=encoded(schema)
    files["ui/rooted-module-manifest.schema.json"]=encoded(schema)
    openapi={"openapi":"3.1.0","info":{"title":"ROOTED JSON-RPC API","version":revision,"description":"WebSocket JSON-RPC; x-rooted-methods is the method schema, not HTTP routes."},"paths":{},"x-rooted-methods":automation,"x-rooted-events":source["events"],"x-rooted-apiRevision":revision}
    files["ui/automation-openapi.json"]=encoded(openapi)
    help_data=json.loads(json.dumps(help_data));help_data["apiRevision"]=revision
    help_data["generatedFrom"]=SOURCE+" + docs/browser-help.source.json + checked native dispatch"
    help_data["automaticallyRegenerated"]=True
    perm_text="Разрешения (точно "+str(len(source["permissions"]))+"): "+", ".join(source["permissions"])+"."
    for t in help_data["topics"]:
        t["apiRevision"]=revision;t["generated"]=True
        identifier=t["id"]
        if identifier in {"modules-v1","module-api-v2"}:
            t["permissions"]=source["permissions"]
            selected=modules if identifier=="module-api-v2" else [m for m in modules if m["minApi"]==1]
            t["methods"]=selected
            t["text"]+="\n\n"+perm_text+"\nМетоды, параметры, транспорт и статус: см. сгенерированное поле methods."
            if identifier=="module-api-v2": t["events"]=source["events"]
        if identifier=="automation-v1":t["methods"]=automation;t["events"]=source["events"]
        if identifier=="browser-capabilities":t["tools"]=source["aiTools"]
        if identifier=="design-api":
            t["internalPageMethods"]=["RootedDesign."+m for m in design_methods(root)]
            t["moduleMethods"]=[m for m in modules if m["name"].startswith("design.scoped")]
    files["docs/browser-help.json"]=encoded(help_data)
    # Each serialized line/chunk is individually below MSVC's literal limit.
    help_json=json.dumps(help_data,ensure_ascii=False,separators=(",",":"))
    files["src/browser_help.generated.h"]=("#pragma once\n#include <string>\n"+cpp_string_function("RootedBrowserHelpJson",help_data)).encode("utf-8")
    header=["// Generated by ui-source/api_contract.py. Do not edit.\n#pragma once\n#include <map>\n#include <set>\n#include <string>\n#include <vector>\n",
            'inline constexpr const char* kRootedApiRevision = "'+revision+'";\n']
    header.append("inline const std::set<std::string>& RootedApiPermissions() {\n  static const std::set<std::string> values = {"+",".join(json.dumps(p) for p in source["permissions"])+"};\n  return values;\n}\n")
    header.append("inline const std::map<std::string, std::vector<std::string>>& RootedModulePermissionTable() {\n  static const std::map<std::string, std::vector<std::string>> values = {\n")
    for m in modules:header.append("    {"+json.dumps(m["name"])+", {"+",".join(json.dumps(p) for p in m["permissions"])+"}},\n")
    header.append("  };\n  return values;\n}\ninline std::string RootedModulePermissionFor(const std::string& method) {\n  const auto& table = RootedModulePermissionTable();\n  auto it = table.find(method);\n  if (it == table.end()) return \"\";\n  return it->second.empty() ? \"base\" : it->second.front();\n}\n")
    header.append("inline bool RootedApiIsKnownEvent(const std::string& name) {\n  static const std::set<std::string> values = {"+",".join(json.dumps(e["name"]) for e in source["events"])+"};\n  return values.count(name) != 0;\n}\n")
    for name,value in (("RootedModuleApiSchemaJson",module_schema),("RootedAutomationApiSchemaJson",auto_schema),("RootedAiApiSchemaJson",ai_schema)):
        header.append(cpp_string_function(name,value))
    header.append("inline std::string RootedApiSchemaJson(const std::string& surface) {\n  if (surface == \"automation\") return RootedAutomationApiSchemaJson();\n  if (surface == \"ai\") return RootedAiApiSchemaJson();\n  return RootedModuleApiSchemaJson();\n}\n")
    files["src/api_contract.generated.h"]="".join(header).encode("utf-8")
    files["src/automation_catalog.generated.h"]=("#pragma once\n#include <string>\n"+cpp_string_function("RootedAutomationCatalogJson",catalog)).encode("utf-8")
    js="// Generated from the checked native API contract. Do not edit.\n(function(root) {\n  \"use strict\";\n  const contract = "+json.dumps({"apiRevision":revision,"aiTools":source["aiTools"],"moduleDesign":[{"name":m["name"],"permissions":m["permissions"]} for m in modules if m["name"].startswith("design.scoped")]},ensure_ascii=False,indent=2)+";\n  if (typeof module !== \"undefined\") module.exports = contract;\n  root.RootedAPIContract = contract;\n})(typeof globalThis !== \"undefined\" ? globalThis : this);\n"
    for path in ("ui-source/api-contract.generated.js","ui/api-contract.generated.js"):files[path]=js.encode("utf-8")
    md = [f"""# ROOTED Module API v2

Generated from `api/rooted-api.source.json` and checked against native dispatch. API revision: `{revision}`.

## Inspect the current contract

Use `rooted.system.list()` or `rooted.call("system.list", {{}})` for methods, permissions, required parameters and availability. AI tools use `apiSchema` with `surface: "module"`. External clients use `app.apiSchema`. The legacy `vars` field remains available. A listed method still requires the appropriate grants. Check its status before calling it. Unavailable methods are placeholders, limited methods are partial implementations and experimental methods have additional restrictions.

From `app`, run `python ui-source/api_contract.py --check` to validate the contract without writing files. After updating native handlers and the source contract, regenerate with `python ui-source/api_contract.py --write` and run `python ui-source/build.py .`. Edit browser help in `docs/browser-help.source.json`. The build checks both directions of dispatch coverage, permissions and help topics.

## Manifest, trust and SDK

Required fields are `id`, `name`, `version`, `entry` and `permissions`. Optional fields include `minApi`, `description` and `settings`. The manifest does not accept hooks or mounts. New and modified modules require user confirmation. Windows JScript runs ES5 CommonJS synchronously in a separate host. This isolates process crashes but provides no security boundary between modules. RPC calls via `rooted.call(name, params)` return a JSON object or throw. Use `rooted.memory` for local memory operations.

""", SETTINGS_DESCRIPTOR_DOC, """## Permissions

<!-- generated:permissions -->
| Permission | Purpose |
|---|---|
"""]
    for p in source["permissions"]:md.append("| `"+p+"` | "+source["permissionDescriptions"][p]+" |\n")
    md.append("""<!-- /generated:permissions -->

Base methods require no additional permission. Neither `base` nor `design` is a valid manifest permission.

## Scoped design

Use `design.scopedApply`, `design.scopedList` and `design.scopedRevert` with `design.scoped`. Supply the exact `scope`. Use string values in the `css` property map and CSS variables in `vars`. Target a `selector` or `elementId` inside the scope, or omit both to target its root. Global themes, profiles and network CSS are excluded.

The Override Registry keeps overlays separate from design.json and the theme cache. Module overlays take priority over user settings and defaults. The most recent overlay wins. Native cleanup removes overlays on unload, crash, disable or host restart without a JavaScript callback. A module can revert only its own overlays. See `examples/modules/newtab-night/manifest.json` and `main.js`. Modules cannot access the full internal RootedDesign v1 API.

## Methods in this build

| Method | Permissions (all required) | Required params | Transport | Status |
|---|---|---|---|---|
""")
    for m in modules:
        md.append("| `"+m["name"]+"` | "+(", ".join("`"+p+"`" for p in m["permissions"]) or "—")+" | "+(", ".join("`"+p+"`" for p in m["params"]["required"]) or "—")+" | "+m["transport"]+" | "+m["status"]+" |\n")
    md.append("<!-- /generated:methods -->\n\n## Contracts and limits\n\n")
    for m in modules:
        md.extend(["### `"+m["name"]+"`\n\n",MODULE_SUMMARIES_EN.get(m["name"], m["summary"])+"\n\n","```json\n",json.dumps(m["params"],ensure_ascii=False,indent=2),"\n```\n\n"])
    md.append("## Events\n\n"+", ".join("`"+e["name"]+"`" for e in source["events"])+".\n\nRegistered event names do not guarantee active producers. Subscriptions require `events`. The host combines subscriptions across modules.\n")
    for path in ("docs/MODULE-API.md","ui/rooted-module-api.md"):files[path]="".join(md).encode("utf-8")
    return revision,files

def verify_generated(root, expected):
    errors=[]
    for path,content in expected.items():
        p=root/path
        if not p.exists() or p.read_bytes()!=content:errors.append(path)
    require(not errors,"Generated API drift (run api_contract.py --write after reviewing source): "+", ".join(errors))

def synchronize(root=ROOT, mode="auto"):
    root=Path(root)
    source=load(root,SOURCE);help_data=load(root,"docs/browser-help.source.json")
    inventory=verify_source(root,source,help_data)
    revision,files=render(root,source,help_data,inventory)
    state={"apiRevision":revision,"generatedFiles":{p:digest(v) for p,v in files.items()}}
    if mode=="check":
        verify_generated(root,files)
        require((root/LOCK).exists() and load(root,LOCK)==state,"API generation lock is stale")
    else:
        if mode=="auto" and (root/LOCK).exists():
            old=load(root,LOCK);modified=[]
            for p,hash_ in old["generatedFiles"].items():
                if not (root/p).exists() or digest((root/p).read_bytes())!=hash_:modified.append(p)
            require(not modified,"Generated files were edited outside their source; build refused: "+", ".join(modified))
        for path,content in files.items():
            target=root/path;target.parent.mkdir(parents=True,exist_ok=True)
            if not target.exists() or target.read_bytes()!=content:target.write_bytes(content)
        if not (root/LOCK).exists() or (root/LOCK).read_bytes()!=encoded(state):(root/LOCK).write_bytes(encoded(state))
        verify_generated(root,files)
    return revision,len(source["permissions"]),len(source["methods"]),len(help_data["topics"])

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    group=parser.add_mutually_exclusive_group();group.add_argument("--check",action="store_true");group.add_argument("--write",action="store_true")
    parser.add_argument("--root",type=Path,default=ROOT)
    args=parser.parse_args()
    try:
        r,p,m,t=synchronize(args.root,"check" if args.check else "write" if args.write else "auto")
        print("API contract OK:",r,"|",p,"permissions |",m,"methods |",t,"help topics")
    except (ContractError,ValueError,KeyError,OSError) as error:
        print("API contract ERROR:",error,file=sys.stderr);return 1
    return 0

if __name__=="__main__":sys.exit(main())
