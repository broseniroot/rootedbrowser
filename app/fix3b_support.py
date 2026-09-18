#!/usr/bin/env python3
# r8945 patch 3b: support functions for the new RPC surface
#  - RootedModuleV2ApplyChromeConfig writes browser.chrome.setConfig through to
#    the design document (real effect for tabsPosition, persisted + readable
#    for windowControls/omniboxWidth)
#  - RootedAiModelsJson: real ai.model.list from the configured providers
#  - RootedModuleV2SystemChanged() is fired from the settings broadcast
#  - new exported declarations in module_api_v2.h / ai.h
import sys

# ------------------------------------------------- 1. chrome config appliance
P = 'src/module_api_v2.cc'
s = open(P, encoding='utf-8').read()
anchor = 'bool knownSystemVar(const std::string&n){return systemValue(n).find("\\"value\\"")!=std::string::npos;}'
assert s.count(anchor) == 1, 'anchor: knownSystemVar helper'
apply_fn = anchor + '\n' + (
    '// browser.chrome.setConfig is a real write: the keys live in design.layout,\n'
    '// so getConfig reads back exactly what a module stored and the chrome picks\n'
    '// up tabsPosition immediately.\n'
    'bool RootedModuleV2ApplyChromeConfig(CefRefPtr<CefDictionaryValue> layout,std::string* error){\n'
    '  auto design=obj(RootedDesignJson());auto current=design?design->GetDictionary("layout"):nullptr;\n'
    '  auto merged=current?current->Copy(false):CefDictionaryValue::Create();\n'
    '  CefDictionaryValue::KeyList keys;layout->GetKeys(keys);\n'
    '  for(const auto& k:keys)merged->SetString(k,layout->GetString(k));\n'
    '  auto patch=CefDictionaryValue::Create();patch->SetDictionary("layout",merged);\n'
    '  std::string saved;return RootedDesignPatch(patch,-1,&saved,error);\n'
    '}'
)
s = s.replace(anchor, apply_fn)
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

# ------------------------------------------------------------- 2. header decls
P = 'src/module_api_v2.h'
s = open(P, encoding='utf-8').read()
anchor = 'bool RootedModuleV2BeforeRequest(CefRefPtr<CefRequest>,std::string*,bool*);'
assert s.count(anchor) == 1, 'anchor: module_api_v2.h tail'
s = s.replace(anchor, anchor + '\n\n' + (
    '// Read-only DOM outline of an internal page, pushed by common.js so modules\n'
    '// and tools can inspect (never script) the surface they decorate.\n'
    'void RootedModuleV2StoreSnapshot(const std::string& page,const std::string& snapshot);\n'
    '// Re-evaluates system.watch subscriptions and emits system.changed.\n'
    'void RootedModuleV2SystemChanged();\n'))
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

# ------------------------------------------------------------ 3. ai model list
P = 'src/ai.cc'
s = open(P, encoding='utf-8').read()
assert 'RootedAiModelsJson' not in s
s = s.rstrip('\n') + '\n\n' + (
    '// Module API ai.model.list: the real catalog, built from the providers the\n'
    '// user configured. Secrets never leave Config(); only ids and kinds do.\n'
    'std::string RootedAiModelsJson(){\n'
    '  auto out=CefDictionaryValue::Create();auto list=CefListValue::Create();size_t n=0;\n'
    '  auto providers=Config()->GetList("providers");\n'
    '  for(size_t i=0;providers&&i<providers->GetSize();++i){\n'
    '    auto p=providers->GetDictionary(i);if(!p)continue;\n'
    '    const std::string pid=p->GetString("id");const std::string kind=p->GetString("kind");\n'
    '    auto models=p->GetList("models");\n'
    '    for(size_t j=0;models&&j<models->GetSize();++j){\n'
    '      auto d=CefDictionaryValue::Create();\n'
    '      d->SetString("id",models->GetString(j));d->SetString("provider",pid);d->SetString("kind",kind);\n'
    '      list->SetDictionary(n++,d);\n'
    '    }\n'
    '  }\n'
    '  out->SetList("models",list);out->SetInt("count",(int)n);\n'
    '  out->SetString("selected",RootedStorage::Setting("ai.model"));\n'
    '  auto v=CefValue::Create();v->SetDictionary(out);return CefWriteJSON(v,JSON_WRITER_DEFAULT);\n'
    '}\n')
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

P = 'src/ai.h'
s = open(P, encoding='utf-8').read()
anchor = 'bool HandleAIUsage(CefRefPtr<CefDictionaryValue>,CefRefPtr<AiCallback>);'
assert s.count(anchor) == 1, 'anchor: ai.h tail'
s = s.replace(anchor, anchor + '\n\n'
              '// Module API: ai.model.list without secrets (ids, provider, kind).\n'
              'std::string RootedAiModelsJson();\n')
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

# --------------------------------------------- 4. fire system.changed on change
P = 'src/shell.cc'
s = open(P, encoding='utf-8').read()
anchor = ('  const std::string e="{\\"type\\":\\"settingsChanged\\",\\"design\\":"+RootedDesignJson()'
          '+",\\"moduleDesignOverrides\\":"+RootedModuleV2DesignJson()+"}";')
assert s.count(anchor) == 1, 'anchor: SettingsChanged payload'
s = s.replace(anchor, anchor + '\n  RootedModuleV2SystemChanged();  // system.watch subscribers')
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)
