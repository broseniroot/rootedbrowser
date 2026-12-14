#!/usr/bin/env python3
"""Offline contract regression tests. No ROOTED build, network or CEF required."""
from pathlib import Path
import copy
import json
import os
import re
import sys
import tempfile
import unittest
import zipfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "ui-source"))
import api_contract as api

EXPECTED = "tabs nav dom page.read net.read net.write cookies events storage settings ui devtools logs crash ai internal memory ai.control ai.raw design.scoped chrome media hooks hooks.modify hotkeys.write downloads page.observe shields.override popups notify.remote".split()

def data(path): return json.loads((ROOT/path).read_text(encoding="utf-8"))
def text(path): return (ROOT/path).read_text(encoding="utf-8")

def cpp_json(path, function):
    tokens = api.block(api.cpp_tokens(text(path)), function)
    return json.loads("".join(value for kind,value in tokens if kind == "raw"))

class ContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = data(api.SOURCE)
        cls.help = data("docs/browser-help.source.json")
        cls.inventory = api.dispatch_inventory(ROOT)
        cls.catalog = data("api/rooted-api.catalog.json")
        cls.methods = {m["name"]:m for m in cls.catalog["moduleMethods"]}

    def test_generated_bytes_and_lock(self):
        api.synchronize(ROOT, "check")

    def test_exact_26_permissions(self):
        self.assertEqual(self.source["permissions"], EXPECTED)
        self.assertNotIn("design", EXPECTED)
        schema = data("docs/rooted-module-manifest.schema.json")
        self.assertEqual(schema["properties"]["permissions"]["items"]["enum"], EXPECTED)
        header = api.block(api.cpp_tokens(text("src/api_contract.generated.h")), "RootedApiPermissions")
        self.assertEqual([v for k,v in header if k == "string"], EXPECTED)

    def test_permission_help_and_markdown_order(self):
        for topic in data("docs/browser-help.json")["topics"]:
            if topic["id"] in {"modules-v1", "module-api-v2"}: self.assertEqual(topic["permissions"], EXPECTED)
        section = text("docs/MODULE-API.md").split("<!-- generated:permissions -->")[1].split("<!-- /generated:permissions -->")[0]
        self.assertEqual(re.findall(r"\| `([^`]+)` \|", section), EXPECTED)

    def test_native_catalog_json(self):
        self.assertEqual(cpp_json("src/automation_catalog.generated.h", "RootedAutomationCatalogJson"), self.catalog)

    def test_system_list_full_schema_and_legacy_vars(self):
        module = cpp_json("src/api_contract.generated.h", "RootedModuleApiSchemaJson")
        self.assertEqual(module["methods"], self.catalog["moduleMethods"])
        self.assertEqual([v["name"] for v in module["vars"]], self.source["systemVars"])
        self.assertEqual(module["events"], self.source["events"])
        self.assertNotIn("host.plan", {m["name"] for m in module["methods"]})
        self.assertIn("system.list", self.methods)
        self.assertEqual(self.methods["system.list"]["permissions"], [])

    def test_automation_schema(self):
        value = cpp_json("src/api_contract.generated.h", "RootedAutomationApiSchemaJson")
        self.assertEqual(value["methods"], self.catalog["methods"])
        self.assertIn("app.apiSchema", {m["name"] for m in value["methods"]})

    def test_one_revision_in_all_help_topics(self):
        help_ = data("docs/browser-help.json")
        source_ids = [topic["id"] for topic in self.help["topics"]]
        generated_ids = [topic["id"] for topic in help_["topics"]]
        self.assertEqual(generated_ids, source_ids)
        self.assertEqual(len(generated_ids), len(set(generated_ids)))
        self.assertIn("omnibox", generated_ids)
        self.assertEqual(help_["apiRevision"], self.catalog["apiRevision"])
        self.assertTrue(all(t["apiRevision"] == help_["apiRevision"] for t in help_["topics"]))
        self.assertEqual(cpp_json("src/browser_help.generated.h", "RootedBrowserHelpJson"), help_)

    def test_scoped_only_design(self):
        methods = {n for n in self.methods if n.startswith("design.")}
        writes = {"design.scopedApply", "design.scopedList", "design.scopedRevert"}
        # Discovery is read-only, so it is intentionally reachable without a permission;
        # every method that can change anything still requires design.scoped.
        reads = {"design.elements", "design.scopes", "design.validate"}
        self.assertEqual(methods, writes | reads)
        for name in writes: self.assertEqual(self.methods[name]["permissions"], ["design.scoped"])
        for name in reads:
            self.assertEqual(self.methods[name]["permissions"], [])
            self.assertEqual(self.methods[name]["status"], "available")
        self.assertEqual(self.methods["design.scopedApply"]["params"]["required"], ["scope"])
        self.assertEqual(self.methods["design.validate"]["params"]["required"], [])
        topic = next(t for t in data("docs/browser-help.json")["topics"] if t["id"] == "design-api")
        self.assertTrue(topic["internalPageMethods"])
        self.assertEqual({m["name"] for m in topic["moduleMethods"]}, writes)
        self.assertNotIn("разрешением design;", topic["text"])

    def test_unknown_design_diagnostic_and_base_sentinel(self):
        native = text("src/modules.cc")
        self.assertIn('candidate.rfind(value + ".", 0) == 0', native)
        self.assertIn('distance(value, candidate)', native)
        self.assertIn('"unknown permission: " + permission + nearest(permission)', native)
        self.assertIn('if (required == "base") return true;', native)
        self.assertNotIn("base", self.source["permissions"])
        self.assertIn("newtab.registerWidget", self.methods)

    def test_actual_availability_and_memory_transport(self):
        for name in ("ai.raw.complete", "ai.skills.run", "ai.subagent.spawn"):
            self.assertEqual(self.methods[name]["status"], "unavailable")
        # Implemented surfaces must not advertise themselves as reserved stubs.
        for name in ("system.watch", "system.unwatch", "ui.mount", "ui.update", "ui.unmount",
                     "ui.unmountAll", "ui.pages", "ui.snapshot", "browser.window.getState",
                     "browser.window.setTitle"):
            self.assertEqual(self.methods[name]["status"], "available", name)
        v2 = text("src/module_api_v2.cc")
        self.assertIn('o->SetString("event","system.changed")', v2)
        self.assertIn("RootedModuleV2SystemChanged", v2)
        for name in ("memory.modules", "memory.read", "memory.write", "memory.scan"):
            self.assertEqual(self.methods[name]["transport"], "host-memory")
            self.assertEqual(self.methods[name]["additionalGrant"], "memory")
        self.assertEqual(self.methods["hooks.register"]["permissions"], ["hooks", "hooks.modify"])

    def test_dispatch_addition_is_rejected_until_registered(self):
        mutated = copy.deepcopy(self.inventory); mutated["v2"].add("design.unregistered")
        with patch.object(api, "dispatch_inventory", return_value=mutated):
            with self.assertRaisesRegex(api.ContractError, "missing contract"):
                api.verify_source(ROOT, self.source, self.help)

    def test_dispatch_removal_is_rejected(self):
        mutated = copy.deepcopy(self.inventory); mutated["v2"].remove("design.scopedApply")
        with patch.object(api, "dispatch_inventory", return_value=mutated):
            with self.assertRaisesRegex(api.ContractError, "missing implementation"):
                api.verify_source(ROOT, self.source, self.help)

    def test_new_registered_method_propagates_without_prose_edit(self):
        source = copy.deepcopy(self.source)
        method = copy.deepcopy(next(m for m in source["methods"] if m["name"] == "design.scopedList"))
        method["name"] = "design.scopedProbe"; source["methods"].append(method)
        inventory = copy.deepcopy(self.inventory); inventory["v2"].add(method["name"])
        with patch.object(api, "dispatch_inventory", return_value=inventory):
            api.verify_source(ROOT, source, self.help)
            _, files = api.render(ROOT, source, self.help, inventory)
        for path in ("docs/browser-help.json", "api/rooted-api.catalog.json", "docs/MODULE-API.md", "src/api_contract.generated.h"):
            self.assertIn(b"design.scopedProbe", files[path], path)

    def test_deleted_renamed_method_in_prose_is_rejected(self):
        help_ = copy.deepcopy(self.help); help_["topics"][0]["text"] += " design.scopedReset()"
        with self.assertRaisesRegex(api.ContractError, "Unknown method/event"):
            api.verify_source(ROOT, self.source, help_)

    def test_unknown_permission_in_prose_is_rejected(self):
        help_ = copy.deepcopy(self.help); help_["topics"][0]["text"] += " permission `design`"
        with self.assertRaisesRegex(api.ContractError, "Unknown permission"):
            api.verify_source(ROOT, self.source, help_)

    def test_unknown_ai_tool_in_prose_is_rejected(self):
        help_ = copy.deepcopy(self.help); help_["topics"][0]["text"] += " inventedTool()"
        with self.assertRaisesRegex(api.ContractError, "Unknown callable"):
            api.verify_source(ROOT, self.source, help_)

    def test_dispatch_lexer_ignores_comments_and_strings(self):
        tokens = api.cpp_tokens('/* method == "fake.one" */ if(method=="real.one") return true; const char* x=R"TAG(method=="fake.two")TAG";')
        self.assertEqual(api.compared(tokens), {"real.one"})

    def test_generated_tamper_is_rejected(self):
        with tempfile.TemporaryDirectory(prefix="api-tamper-", dir=ROOT/"tests") as folder:
            root = Path(folder); (root/"bad.json").write_bytes(b"bad")
            with self.assertRaisesRegex(api.ContractError, "Generated API drift"):
                api.verify_generated(root, {"bad.json": b"good"})

    def test_parameter_schema_and_css_dictionary_gate(self):
        native = text("src/automation.cc")
        dispatch = native[native.index("void DispatchOnUi("):]
        self.assertLess(dispatch.index("ValidateParams(method"), dispatch.index("RootedModulesRpc("))
        self.assertIn('auto additional_schema = schema->GetDictionary("additionalProperties");', native)
        self.assertIn('ValueMatchesSchema(object->GetValue(key), additional_schema, error)', native)
        self.assertEqual(self.methods["design.scopedApply"]["params"]["properties"]["css"]["additionalProperties"]["type"], "string")

    def test_cleanup_wiring_and_no_theme_persistence(self):
        modules=text("src/modules.cc"); v2=text("src/module_api_v2.cc"); shell=text("src/shell.cc")
        stop=api.block(api.cpp_tokens(modules),"StopHost")
        self.assertIn(("code","RootedModuleV2RevertAll"), stop)
        crash=api.block(api.cpp_tokens(modules),"RootedModulesHostState")
        self.assertIn(("code","RootedModuleV2Remove"), crash)
        self.assertIn('x.type == "design"', v2)
        self.assertIn("RootedModuleV2DesignJson()", shell)
        for forbidden in ("RootedDesignSave(","RootedDesignReset("):
            self.assertNotIn(forbidden,v2)
        # The only persistent design write available to modules is the chrome layout
        # helper, and it may only merge the three documented layout keys.
        self.assertEqual(v2.count("RootedDesignPatch("), 1)
        helper = v2.split("bool RootedModuleV2ApplyChromeConfig", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("RootedDesignPatch(", helper)
        self.assertIn('patch->SetDictionary("layout",merged)', helper)
        config = v2.split('if(method=="browser.chrome.setConfig")', 1)[1][:2600]
        for key in ("windowControls", "tabsPosition", "omniboxWidth"):
            self.assertIn(key, config)

    def test_example_exact_permission_and_es5_length(self):
        manifest=data("examples/modules/newtab-night/manifest.json")
        self.assertEqual(manifest["permissions"], ["design.scoped"])
        self.assertEqual(manifest["minApi"], 2)
        code=text("examples/modules/newtab-night/main.js")
        self.assertEqual(len(code.splitlines()),20)
        self.assertNotRegex(code,r"\b(?:const|let|async|await)\b|=>")

    def test_ui_build_includes_overlay_and_generated_ai_schema(self):
        build=text("ui-source/build.py")
        self.assertLess(build.index("synchronize(WORK.parent"),build.index("UI.mkdir"))
        self.assertIn("(WORK/'module-design.js').read_text",build)
        html=text("ui-source/ai.html")
        self.assertEqual(html.count('<script src="api-contract.generated.js">'),1)
        self.assertLess(html.index("api-contract.generated.js"),html.index("ai-core.js"))
        self.assertIn("rooted_resources",text("CMakeLists.txt"))

    def test_native_and_ui_revision_guard(self):
        self.assertIn('d->GetString("apiRevision")!=kRootedApiRevision',text("src/ai.cc"))
        self.assertIn("apiRevision: C.apiRevision",text("ui-source/ai.js"))
        self.assertIn("nativeRevision !== contract.apiRevision",text("ui-source/ai-core.js"))

    def test_shipped_ai_resources_match_sources(self):
        # The served HTML now carries a compiled catalog. Compare every byte,
        # not just a few translated labels, and preserve the original scripts.
        from i18n_build import catalogs, compile_page
        source = text("ui-source/ai.html")
        messages = catalogs(ROOT / "ui-source" / "locales")
        expected = compile_page("ai", source, messages, text("ui-source/i18n.js"))
        shipped = text("ui/ai.html")
        self.assertEqual((ROOT / "ui/ai.html").read_bytes(),
                         expected.replace("\n", os.linesep).encode("utf-8"))
        scripts = r'<script\s+src="[^"]+"'
        self.assertEqual(re.findall(scripts, shipped), re.findall(scripts, source))
        self.assertLess(shipped.index("window.RootedI18n"), shipped.index("<body"))
        for name in ("ai.js", "ai-core.js", "api-contract.generated.js"):
            self.assertEqual((ROOT/"ui"/name).read_bytes(), (ROOT/"ui-source"/name).read_bytes(), name)

    def test_shipped_pages_include_current_scoped_runtime(self):
        common = "\n".join(text("ui-source/"+name) for name in
                           ("common.js", "module-design.js", "design-api.js"))
        self.assertEqual(text("ui/common.js"), common)
        inline = "<script>" + common.replace("</script", "<\\/script") + "</script>"
        for name in ("data", "downloads", "shields", "automation", "modules", "settings",
                     "import", "hotkeys", "menu", "error", "session", "confirm", "newtab",
                     "index", "design"):
            self.assertIn(inline, text("ui/"+name+".html"), name)

    def test_downloadable_docs_match_current_sources(self):
        pairs = {"rooted-automation-api.md": "AUTOMATION-API.md",
                 "rooted-module-api.md": "MODULE-API.md",
                 "rooted-design-api.md": "ROOTED-DESIGN-API.md",
                 "rooted-module-manifest.schema.json": "rooted-module-manifest.schema.json",
                 "rooted-design-theme.schema.json": "rooted-design-theme.schema.json"}
        for served, source in pairs.items():
            self.assertEqual((ROOT/"ui"/served).read_bytes(), (ROOT/"docs"/source).read_bytes(), served)
        with zipfile.ZipFile(ROOT/"ui/phase6-docs.zip") as archive:
            self.assertIsNone(archive.testzip())
            self.assertIn("examples/modules/newtab-night/main.js", archive.namelist())
            for name in archive.namelist():
                if name.endswith("/"): continue
                source = ROOT/("ui/automation-openapi.json" if name == "automation-openapi.json" else name)
                self.assertEqual(archive.read(name), source.read_bytes(), name)
        with zipfile.ZipFile(ROOT/"ui/rooted-design-docs.zip") as archive:
            self.assertIsNone(archive.testzip())
            for name in archive.namelist():
                if not name.endswith("/"):
                    self.assertEqual(archive.read(name), (ROOT/"docs"/name).read_bytes(), name)

    def test_resource_whitelist_has_no_duplicates_or_missing_files(self):
        match = re.search(r'static const std::set<std::string> files=\{(.*?)\};', text("src/scheme.cc"), re.S)
        self.assertIsNotNone(match)
        names = re.findall(r'"(/[^\"]+)"', match[1])
        self.assertEqual(len(names), len(set(names)))
        shipped = {"/"+p.name for p in (ROOT/"ui").iterdir() if p.is_file()}
        self.assertFalse(shipped - set(names), str(shipped - set(names)))

    def test_cpp_raw_chunks_within_msvc_byte_limit(self):
        for file in ("src/api_contract.generated.h","src/browser_help.generated.h","src/automation_catalog.generated.h"):
            chunks=[v for k,v in api.cpp_tokens(text(file)) if k=="raw"]
            self.assertTrue(chunks)
            self.assertTrue(all(len(c.encode("utf-8"))<16000 for c in chunks))

if __name__ == "__main__": unittest.main(verbosity=2)
