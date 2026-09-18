#!/usr/bin/env python3
# r8945 patch 4:
#  - src/design_catalog.inc: the public element/scope catalog, extracted from
#    ui-source/design-api.js so native code and modules share one source
#  - design.elements / design.scopes become readable from the module API
#  - the module host bridge exposes every method the contract advertises
#    (ui.unmountAll / ui.pages / ui.snapshot / design.elements / design.scopes)
#  - "params must be a JSON object" now names the method and what arrived
import re, sys

src = open('ui-source/design-api.js', encoding='utf-8').read()

block = src.split('const ELEMENTS', 1)[1].split('});', 1)[0]
elements = re.findall(r'"([A-Za-z0-9._-]+)"\s*:\s*"([^"]+)"', block)
assert len(elements) >= 70, len(elements)

scopes_block = src.split('const SCOPES', 1)[1].split(']', 1)[0]
scopes = re.findall(r'"([A-Za-z0-9._-]+)"', scopes_block)
assert len(scopes) >= 30, len(scopes)

out = ['// GENERATED from ui-source/design-api.js by fix4_catalog_bridge.py.',
       '// The public Rooted design element catalog: stable ids a theme or module',
       '// may target, plus the scope names accepted by design.scopedApply and the',
       '// "scopes" section of design.json. tests/design_catalog_offline.py keeps',
       '// this table and design-api.js in sync.',
       '#pragma once',
       '',
       'struct RootedDesignElement { const char* id; const char* selector; };',
       '',
       'static const RootedDesignElement kRootedDesignElements[] = {']
for eid, sel in elements:
    out.append('  {"%s", "%s"},' % (eid, sel.replace('\\', '\\\\').replace('"', '\\"')))
out.append('};')
out.append('')
out.append('static const char* const kRootedDesignScopeNames[] = {')
out.append('  ' + ', '.join('"%s"' % s for s in scopes))
out.append('};')
out.append('')
open('src/design_catalog.inc', 'w', encoding='utf-8').write('\n'.join(out))
print('wrote src/design_catalog.inc:', len(elements), 'elements,', len(scopes), 'scopes')

# ------------------------------------------------- module_api_v2.cc additions
P = 'src/module_api_v2.cc'
s = open(P, encoding='utf-8').read()
anchor = '#include "design.h"'
assert s.count(anchor) == 1
s = s.replace(anchor, anchor + '\n#include "design_catalog.inc"')

anchor = ' if(method=="ui.pages"){'
assert s.count(anchor) == 1, 'anchor: ui.pages'
handlers = (
  ' if(method=="design.elements"){auto a=CefListValue::Create();size_t n=0;'
  'std::string prefix=p->GetString("prefix");'
  'for(const auto& x:kRootedDesignElements){if(!prefix.empty()&&std::string(x.id).rfind(prefix,0)!=0)continue;'
  'auto d=CefDictionaryValue::Create();d->SetString("id",x.id);d->SetString("selector",x.selector);a->SetDictionary(n++,d);}'
  'auto o=CefDictionaryValue::Create();o->SetList("elements",a);o->SetInt("count",(int)n);'
  'o->SetString("usage","design.elements ids are the keys of design.json \\"elements\\"; each value is a CSS property object");'
  'if(r)*r=json(o);return true;}\n'
  ' if(method=="design.scopes"){auto a=CefListValue::Create();size_t n=0;for(const char* x:kRootedDesignScopeNames)a->SetString(n++,x);'
  'auto o=CefDictionaryValue::Create();o->SetList("scopes",a);o->SetInt("count",(int)n);'
  'o->SetString("usage","design.json \\"scopes\\" maps a scope name to {selector:{cssProperty:value}}; design.scopedApply(scope,selector,css) is the ephemeral form");'
  'if(r)*r=json(o);return true;}\n'
)
s = s.replace(anchor, handlers + anchor)
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

# ----------------------------------------------------- module host bridge
P = 'src/module_host_main.cc'
s = open(P, encoding='utf-8').read()

old = "    design:bind('design',['scopedApply','scopedList','scopedRevert']),"
assert s.count(old) == 1, 'anchor: design bind'
s = s.replace(old, "    design:bind('design',['scopedApply','scopedList','scopedRevert','elements','scopes']),")

old = ("  rooted.ui.mount=function(p){return call('ui.mount',p||{});};"
       "rooted.ui.update=function(p){return call('ui.update',p||{});};"
       "rooted.ui.unmount=function(p){return call('ui.unmount',p||{});};")
assert s.count(old) == 1, 'anchor: ui bridge'
s = s.replace(old, old + ("rooted.ui.unmountAll=function(p){return call('ui.unmountAll',p||{});};"
                          "rooted.ui.pages=function(p){return call('ui.pages',p||{});};"
                          "rooted.ui.snapshot=function(p){return call('ui.snapshot',p||{});};"))

old = '      *error = "params must be a JSON object";'
assert s.count(old) == 1, 'anchor: params error'
new = ('      *error = method + ": params must be a JSON object such as {} or {\\"page\\":\\"newtab\\"}; received " +\n'
       '               (params_json.empty() ? std::string("no argument at all")\n'
       '                                    : std::string("`") + params_json.substr(0, 160) + "`");')
s = s.replace(old, new)
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)
