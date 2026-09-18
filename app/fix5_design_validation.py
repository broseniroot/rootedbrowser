#!/usr/bin/env python3
# r8945 patch 5 (Design API):
#  - unknown "elements" ids and "scopes" names are rejected on write with an
#    actionable message instead of being silently stored and ignored
#  - RootedDesignValidate / RootedDesignValidatePatch: real dry-run available
#    outside the internal pages (used by the module API design.validate)
#  - design.validate exposed through the module RPC and the module host bridge
import re

# the catalog is included from several translation units; static keeps it
# compatible with pre-C++17 tool chains
P = 'src/design_catalog.inc'
s = open(P, encoding='utf-8').read()
s = s.replace('inline const RootedDesignElement kRootedDesignElements[]',
               'static const RootedDesignElement kRootedDesignElements[]')
s = s.replace('inline const char* const kRootedDesignScopeNames[]',
               'static const char* const kRootedDesignScopeNames[]')
open(P, 'w', encoding='utf-8').write(s)
P = 'fix4_catalog_bridge.py'
s = open(P, encoding='utf-8').read()
s = s.replace("'inline const RootedDesignElement kRootedDesignElements[] = {'",
              "'static const RootedDesignElement kRootedDesignElements[] = {'")
s = s.replace("'inline const char* const kRootedDesignScopeNames[] = {'",
              "'static const char* const kRootedDesignScopeNames[] = {'")
open(P, 'w', encoding='utf-8').write(s)
print('catalog linkage: static')

# ------------------------------------------------------------- design.cc
P = 'src/design.cc'
s = open(P, encoding='utf-8').read()

assert s.count('\nnamespace {\n') == 1, 'anchor: design.cc namespace'
s = s.replace('\nnamespace {\n', '\n#include "design_catalog.inc"\n\nnamespace {\n', 1)

anchor = 'bool Validate(CefRefPtr<CefDictionaryValue> dict, std::string* error) {\n  if (!dict) {'
assert s.count(anchor) == 1, 'anchor: Validate'
helpers = (
'bool DesignElementKnown(const std::string& id) {\n'
'  for (const auto& item : kRootedDesignElements)\n'
'    if (id == item.id) return true;\n'
'  return false;\n'
'}\n'
'\n'
'bool DesignScopeKnown(const std::string& name) {\n'
'  for (const char* item : kRootedDesignScopeNames)\n'
'    if (name == item) return true;\n'
'  return false;\n'
'}\n'
'\n'
'// "chrome.tab.klose" is far more useful as "did you mean chrome.tab.close"\n'
'// than as a silent no-op, so unknown ids answer with the family they belong to.\n'
'std::string ElementFamilyHint(const std::string& id) {\n'
'  const std::string prefix = id.substr(0, id.find(\'.\'));\n'
'  std::string out;\n'
'  int shown = 0;\n'
'  for (const auto& item : kRootedDesignElements) {\n'
'    const std::string candidate(item.id);\n'
'    if (prefix.empty() || candidate.rfind(prefix, 0) != 0) continue;\n'
'    if (shown++) out += ", ";\n'
'    out += candidate;\n'
'    if (shown >= 6) { out += ", ..."; break; }\n'
'  }\n'
'  return out;\n'
'}\n'
'\n'
'// Write-time only: loading stays lenient so an older document never costs the\n'
'// user their theme, but a new write cannot invent element ids or scope names.\n'
'bool CatalogKeysAreKnown(CefRefPtr<CefDictionaryValue> dict, std::string* error) {\n'
'  if (!dict) return true;\n'
'  CefRefPtr<CefDictionaryValue> elements = dict->GetDictionary("elements");\n'
'  if (elements) {\n'
'    CefDictionaryValue::KeyList keys;\n'
'    elements->GetKeys(keys);\n'
'    for (const auto& key : keys) {\n'
'      const std::string id = key.ToString();\n'
'      if (DesignElementKnown(id)) continue;\n'
'      if (error) {\n'
'        *error = "elements: unknown element id \'" + id +\n'
'                 "\'; the module API design.elements({}) and RootedDesign.elements() "\n'
'                 "list every valid id";\n'
'        const std::string hint = ElementFamilyHint(id);\n'
'        if (!hint.empty()) *error += ". Ids in that family: " + hint;\n'
'      }\n'
'      return false;\n'
'    }\n'
'  }\n'
'  CefRefPtr<CefDictionaryValue> scopes = dict->GetDictionary("scopes");\n'
'  if (scopes) {\n'
'    CefDictionaryValue::KeyList keys;\n'
'    scopes->GetKeys(keys);\n'
'    for (const auto& key : keys) {\n'
'      const std::string name = key.ToString();\n'
'      if (DesignScopeKnown(name)) continue;\n'
'      if (error)\n'
'        *error = "scopes: unknown scope name \'" + name +\n'
'                 "\'; the module API design.scopes({}) and RootedDesign.scopes() "\n'
'                 "list every valid scope name";\n'
'      return false;\n'
'    }\n'
'  }\n'
'  return true;\n'
'}\n'
'\n')
s = s.replace(anchor, helpers + anchor)

anchor = '  Load();\n  if (!Validate(design, error)) return false;\n  const int current_revision = RevisionOf(g_json);'
assert s.count(anchor) == 1, 'anchor: RootedDesignSave'
s = s.replace(anchor, '  Load();\n  if (!Validate(design, error)) return false;\n'
                      '  if (!CatalogKeysAreKnown(design, error)) return false;\n'
                      '  const int current_revision = RevisionOf(g_json);')

anchor = 'std::string RootedDesignJson() {\n  Load();\n  return g_json;\n}\n'
assert s.count(anchor) == 1, 'anchor: RootedDesignJson'
dry_run = anchor + '\n' + (
'// Dry-run validation. Same rules as a real write, nothing is stored, so any\n'
'// caller (module, tool, internal page) can check a document or a patch first.\n'
'bool RootedDesignValidate(CefRefPtr<CefDictionaryValue> design,\n'
'                          int* revision,\n'
'                          std::string* error) {\n'
'  Load();\n'
'  if (revision) *revision = RevisionOf(g_json);\n'
'  if (!design) {\n'
'    if (error) *error = "design must be an object";\n'
'    return false;\n'
'  }\n'
'  CefRefPtr<CefDictionaryValue> candidate = design->Copy(false);\n'
'  candidate->SetString("api", "rooted.design/v1");\n'
'  if (!Validate(candidate, error)) return false;\n'
'  return CatalogKeysAreKnown(candidate, error);\n'
'}\n'
'\n'
'bool RootedDesignValidatePatch(CefRefPtr<CefDictionaryValue> patch,\n'
'                               int* revision,\n'
'                               std::string* error) {\n'
'  Load();\n'
'  if (revision) *revision = RevisionOf(g_json);\n'
'  if (!patch) {\n'
'    if (error) *error = "patch must be an object";\n'
'    return false;\n'
'  }\n'
'  CefRefPtr<CefDictionaryValue> current = ParseDictionary(g_json);\n'
'  if (!current) {\n'
'    if (error) *error = "active design is unavailable";\n'
'    return false;\n'
'  }\n'
'  CefRefPtr<CefDictionaryValue> next = current->Copy(false);\n'
'  MergeDictionary(next, patch);\n'
'  next->SetString("api", "rooted.design/v1");\n'
'  if (!Validate(next, error)) return false;\n'
'  return CatalogKeysAreKnown(next, error);\n'
'}\n')
s = s.replace(anchor, dry_run)
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

# -------------------------------------------------------------- design.h
P = 'src/design.h'
s = open(P, encoding='utf-8').read()
anchor = 'bool RootedDesignReset(int expected_revision,'
assert s.count(anchor) == 1, 'anchor: design.h reset'
s = s.replace(anchor, (
'// Dry-run validation: identical rules to a write, but nothing is persisted.\n'
'// revision receives the revision the check ran against (for expectedRevision).\n'
'bool RootedDesignValidate(CefRefPtr<CefDictionaryValue> design,\n'
'                          int* revision,\n'
'                          std::string* error);\n'
'bool RootedDesignValidatePatch(CefRefPtr<CefDictionaryValue> patch,\n'
'                               int* revision,\n'
'                               std::string* error);\n'
) + anchor)
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

# ------------------------------------------------------- module_api_v2.cc
P = 'src/module_api_v2.cc'
s = open(P, encoding='utf-8').read()
anchor = ' if(method=="design.elements"){'
assert s.count(anchor) == 1, 'anchor: design.elements'
validate = (
  ' if(method=="design.validate"){auto design=p->GetDictionary("design"),patch=p->GetDictionary("patch");'
  'if(!design&&!patch)return fail(e,"design.validate: pass \'design\' (a full document) or \'patch\' (a partial document) as an object");'
  'if(design&&patch)return fail(e,"design.validate: pass either \'design\' or \'patch\', not both");'
  'int rev=-1;std::string err;bool ok=design?RootedDesignValidate(design,&rev,&err):RootedDesignValidatePatch(patch,&rev,&err);'
  'auto o=CefDictionaryValue::Create();o->SetBool("valid",ok);o->SetInt("revision",rev);'
  'if(!ok)o->SetString("error",err.empty()?"invalid design":err);'
  'o->SetString("mode",design?"design":"patch");if(r)*r=json(o);return true;}\n'
)
s = s.replace(anchor, validate + anchor)
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

# ----------------------------------------------------- module host bridge
P = 'src/module_host_main.cc'
s = open(P, encoding='utf-8').read()
old = "    design:bind('design',['scopedApply','scopedList','scopedRevert','elements','scopes']),"
assert s.count(old) == 1, 'anchor: design bind'
s = s.replace(old, "    design:bind('design',['scopedApply','scopedList','scopedRevert','elements','scopes','validate']),")
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)
