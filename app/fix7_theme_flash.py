#!/usr/bin/env python3
# r8945 patch 7 (theme flash / FOUC):
#  - rooted:// HTML is served with the live theme already written into the
#    document (resolved data-theme/data-accent + the user's tokens), so the
#    first paint is the user's theme instead of the baked-in dark default
#  - every native surface (window, tabs, menu, omnibox popup, panels, overlays)
#    paints the theme background color instead of a hard-coded green
#  - the pre-paint copy removes itself once the compiled theme is applied
import io

BOOT_CPP = r'''
namespace {
// Design tokens are camelCase in the document and kebab-case in CSS.
std::string BootKebab(const std::string& name){
 std::string out;
 for(char ch:name){if(ch>='A'&&ch<='Z'){out+='-';out+=static_cast<char>(ch-'A'+'a');}else out+=ch;}
 return out;
}
bool BootNameSafe(const std::string& name){
 if(name.empty()||name.size()>48)return false;
 for(char ch:name)
  if(!((ch>='a'&&ch<='z')||(ch>='A'&&ch<='Z')||(ch>='0'&&ch<='9')||ch=='-'||ch=='_'))return false;
 return true;
}
// The boot sheet is inline CSS inside a trusted page: no quotes, no statement
// separators and no fetching constructs may pass through it.
bool BootValueSafe(const std::string& value){
 if(value.empty()||value.size()>240)return false;
 if(value.find_first_of("{}<>;\\\"'")!=std::string::npos)return false;
 std::string lower=value;
 for(auto& ch:lower)ch=static_cast<char>(::tolower(static_cast<unsigned char>(ch)));
 return lower.find("url(")==std::string::npos&&lower.find("expression(")==std::string::npos&&
        lower.find("/*")==std::string::npos&&lower.find("@import")==std::string::npos&&
        lower.find("image-set(")==std::string::npos;
}
}  // namespace

std::string RootedThemeBootAttributes(){
 std::string theme=RootedStorage::Setting("theme"),accent=RootedStorage::Setting("accent");
 if(theme=="system"){
  DWORD value=0,size=sizeof(value);bool light=false;
  if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&value,&size)==ERROR_SUCCESS)light=value!=0;
  theme=light?"light":"dark";
 }
 if(theme!="light")theme="dark";
 if(accent!="mint"&&accent!="ice"&&accent!="sand"&&accent!="lilac")accent="mint";
 return "data-theme=\""+theme+"\" data-accent=\""+accent+"\"";
}

std::string RootedThemeBootStyle(){
 RootedColors colors=RootedCurrentColors();
 char bg[8];sprintf_s(bg,"#%02x%02x%02x",GetRValue(colors.bg),GetGValue(colors.bg),GetBValue(colors.bg));
 std::string vars,page;
 CefRefPtr<CefValue> parsed=CefParseJSON(RootedDesignJson(),JSON_PARSER_RFC);
 CefRefPtr<CefDictionaryValue> design=
     parsed&&parsed->GetType()==VTYPE_DICTIONARY?parsed->GetDictionary():nullptr;
 if(design){
  CefRefPtr<CefDictionaryValue> tokens=design->GetDictionary("tokens");
  if(tokens){
   CefDictionaryValue::KeyList keys;tokens->GetKeys(keys);
   for(const auto& key:keys){
    if(tokens->GetType(key)!=VTYPE_STRING)continue;
    const std::string name=key.ToString(),value=tokens->GetString(key);
    if(!BootNameSafe(name)||!BootValueSafe(value))continue;
    vars+="--"+BootKebab(name)+":"+value+" !important;";
   }
  }
  CefRefPtr<CefDictionaryValue> background=design->GetDictionary("background");
  if(background){
   const std::string type=background->GetString("type"),
                     color=background->GetString("color"),
                     gradient=background->GetString("gradient");
   if(type=="color"&&BootValueSafe(color))page="background:"+color+" !important;";
   else if(type=="gradient"&&BootValueSafe(gradient))page="background-image:"+gradient+" !important;";
  }
 }
 std::string style="<style id=\"rooted-boot\">html{background-color:";
 style+=bg;style+="}";
 if(!vars.empty())style+=":root{"+vars+"}";
 if(!page.empty())style+="html,body{"+page+"}";
 style+="</style>";
 return style;
}
'''

P = 'src/appearance.cc'
s = open(P, encoding='utf-8').read()
assert 'RootedThemeBootStyle' not in s, 'already patched'
old = '#include <cstdio>\n#include <vector>\n'
assert s.count(old) == 1, 'anchor: appearance includes'
s = s.replace(old, '#include "include/cef_parser.h"\n#include "include/cef_values.h"\n'
                   '#include <cctype>\n#include <cstdio>\n#include <string>\n#include <vector>\n')
s = s.rstrip('\n') + '\n' + BOOT_CPP
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

P = 'src/desktop_services.h'
s = open(P, encoding='utf-8').read()
old = '\nvoid RootedApplyAllScrollbars(CefRefPtr<CefBrowser>);'
assert s.count(old) == 1, 'anchor: desktop_services scrollbars'
s = s.replace(old, (
'\n// Pre-paint theme for internal pages. Served rooted:// HTML gets the resolved\n'
'// theme/accent attributes and the user\'s design tokens before the document is\n'
'// parsed, which is what removes the default-theme flash on startup, on new\n'
'// tabs, on tab switches and in every panel or menu.\n'
'std::string RootedThemeBootAttributes();\n'
'std::string RootedThemeBootStyle();\n'
) + old)
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

# ------------------------------------------------------------- scheme.cc
SCHEME_HELPERS = r'''std::string ReadFileUtf8(const std::wstring& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::string();
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

// Internal pages ship with the dark default baked into <html data-theme=...>
// and into their own <style>, so a light theme or custom tokens used to arrive
// one frame late. The live theme is written into the document before it is
// parsed; the injected sheet removes itself once design-api.js applies the
// compiled theme.
bool InjectThemeBoot(std::string* body) {
  if (!body || body->size() > 4u * 1024u * 1024u) return false;
  const size_t html = body->find("<html");
  if (html == std::string::npos || html > 2048u) return false;
  const size_t tag_end = body->find('>', html);
  if (tag_end == std::string::npos) return false;
  std::string tag = body->substr(html, tag_end - html + 1);
  for (const char* attr : {"data-theme", "data-accent"}) {
    for (size_t at = tag.find(attr); at != std::string::npos; at = tag.find(attr)) {
      const size_t open = tag.find('"', at);
      const size_t close =
          open == std::string::npos ? std::string::npos : tag.find('"', open + 1);
      if (close == std::string::npos) break;
      tag.erase(at, close - at + 1);
    }
  }
  const size_t insert_at = tag.rfind('>');
  if (insert_at == std::string::npos) return false;
  tag.insert(insert_at, " " + RootedThemeBootAttributes());
  body->replace(html, tag_end - html + 1, tag);
  // Last in <head>: the page's own defaults must not win the cascade.
  const size_t head_end = body->find("</head>");
  if (head_end != std::string::npos)
    body->insert(head_end, RootedThemeBootStyle() + "\n");
  return true;
}

'''

P = 'src/scheme.cc'
s = open(P, encoding='utf-8').read()
assert 'InjectThemeBoot' not in s, 'already patched'
old = '#include <cstdio>\n#include <set>\n'
assert s.count(old) == 1, 'anchor: scheme includes'
s = s.replace(old, '#include <cstdio>\n#include <fstream>\n#include <iterator>\n#include <set>\n#include <string>\n\n#include "desktop_services.h"\n')

old = 'std::string MimeFor(const std::string& path) {'
assert s.count(old) == 1, 'anchor: MimeFor'
s = s.replace(old, SCHEME_HELPERS + old)

old = ('  const std::string mime = MimeFor(path);\n'
       '  LOG(INFO) << "rooted ui: " << url << " -> mime " << mime;\n')
assert s.count(old) == 1, 'anchor: mime log'
s = s.replace(old, old + (
'  // Pre-paint theme. CefStreamReader::CreateForData copies the buffer, so the\n'
'  // local string may go out of scope right after this block.\n'
'  std::string themed_body;\n'
'  if (mime == "text/html") {\n'
'    themed_body = ReadFileUtf8(file);\n'
'    if (!themed_body.empty() && InjectThemeBoot(&themed_body)) {\n'
'      CefRefPtr<CefStreamReader> themed = CefStreamReader::CreateForData(\n'
'          const_cast<char*>(themed_body.data()), themed_body.size());\n'
'      if (themed) stream = themed;\n'
'    }\n'
'  }\n'))
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

# --------------------------------------------------- native surface colors
P = 'src/shell.cc'
s = open(P, encoding='utf-8').read()
old = '  settings.background_color = CefColorSetARGB(255, 0x14, 0x1b, 0x17);'
assert s.count(old) == 3, 'anchor: shell dark surfaces (%d)' % s.count(old)
s = s.replace(old, '  settings.background_color = RootedThemeSurfaceArgb();')
old = '  settings.background_color = CefColorSetARGB(255, 0x12, 0x15, 0x1b);\n'
assert s.count(old) == 1, 'anchor: shell confirm override'
s = s.replace(old, '')
for old in ('bs.background_color=CefColorSetARGB(255,0x0f,0x14,0x12);',
            'bs.background_color=CefColorSetARGB(255,0x0a,0x0c,0x10);'):
    assert s.count(old) == 1, 'anchor: %s' % old
    s = s.replace(old, 'bs.background_color=RootedThemeSurfaceArgb();')
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

old = 'bs.background_color=CefColorSetARGB(255,20,27,23);'
for P, count in (('src/omnibox.cc', 1), ('src/panels.cc', 3)):
    s = open(P, encoding='utf-8').read()
    assert s.count(old) == count, 'anchor: %s surfaces' % P
    s = s.replace(old, 'bs.background_color=RootedThemeSurfaceArgb();')
    if 'desktop_services.h' not in s:
        marker = '#include "design.h"\n'
        assert s.count(marker) == 1, 'anchor: %s includes' % P
        s = s.replace(marker, marker + '#include "desktop_services.h"\n')
    open(P, 'w', encoding='utf-8').write(s)
    print('patched', P)

# ---------------------------------------------------------- design-api.js
P = 'ui-source/design-api.js'
s = open(P, encoding='utf-8').read()
old = '`;\n    renderModuleDesign();'
assert s.count(old) == 1, 'anchor: design-api apply tail'
s = s.replace(old, ('`;\n'
                    '    // The native pre-paint copy must not outlive the compiled theme: its\n'
                    '    // !important tokens would freeze live theme switches until a reload.\n'
                    '    document.getElementById("rooted-boot")?.remove();\n'
                    '    renderModuleDesign();'))
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)
