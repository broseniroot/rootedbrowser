#include "desktop_services.h"
#include "design.h"
#include "storage.h"
#include "include/cef_parser.h"
#include "include/cef_values.h"
#include <cctype>
#include <cstdio>
#include <string>
#include <vector>
namespace {
bool HexColor(const std::string& value,COLORREF* out){
 if(!out||value.size()!=7||value[0]!='#')return false;unsigned int rgb=0;
 if(sscanf_s(value.c_str()+1,"%06x",&rgb)!=1)return false;
 *out=RGB((rgb>>16)&255,(rgb>>8)&255,rgb&255);return true;
}
void TokenColor(const char* token,COLORREF* target){COLORREF parsed;if(HexColor(RootedDesignToken(token),&parsed))*target=parsed;}
}
RootedColors RootedCurrentColors(){
 std::string theme=RootedStorage::Setting("theme"),accent=RootedStorage::Setting("accent");bool light=theme=="light";
 if(theme=="system"){DWORD value=0,size=sizeof(value);if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&value,&size)==ERROR_SUCCESS)light=value!=0;}
 RootedColors c=light?RootedColors{RGB(243,245,239),RGB(252,253,249),RGB(33,49,39),RGB(123,140,123),RGB(44,104,65)}:RootedColors{RGB(19,25,22),RGB(29,37,33),RGB(237,241,236),RGB(105,123,110),RGB(182,233,199)};
 if(accent=="ice")c.accent=light?RGB(44,94,157):RGB(179,211,255);else if(accent=="sand")c.accent=light?RGB(130,86,37):RGB(237,200,160);else if(accent=="lilac")c.accent=light?RGB(114,83,154):RGB(210,195,245);
 // Rooted Design tokens override the preset palette for native surfaces too.
 TokenColor("bg",&c.bg);TokenColor("raised",&c.raised);TokenColor("text",&c.text);TokenColor("line",&c.line);TokenColor("accent",&c.accent);return c;
}
// Defined below with the same scope inheritance as the HTML boot stylesheet.
void RootedApplyPageScrollbars(CefRefPtr<CefFrame> frame){
 if(!frame)return;const std::string url=frame->GetURL();if(url.rfind("http://",0)!=0&&url.rfind("https://",0)!=0)return;
 auto c=RootedCurrentColors();char thumb[8],track[8];sprintf_s(thumb,"#%02x%02x%02x",GetRValue(c.line),GetGValue(c.line),GetBValue(c.line));sprintf_s(track,"#%02x%02x%02x",GetRValue(c.bg),GetGValue(c.bg),GetBValue(c.bg));
 // Set only scrollbar properties, not the site's color-scheme, layout or palette.
 std::string js="(()=>{if(!document.documentElement)return;document.documentElement.style.scrollbarColor='"+std::string(thumb)+" "+track+"';const s=document.createElement('style');s.dataset.rootedScrollbar='5';s.textContent='*{scrollbar-color:"+thumb+" "+track+";scrollbar-width:thin}::-webkit-scrollbar{width:10px;height:10px}::-webkit-scrollbar-track,::-webkit-scrollbar-corner{background:"+track+"}::-webkit-scrollbar-thumb{background:"+thumb+";border:2px solid "+track+";border-radius:8px}';document.querySelectorAll('style[data-rooted-scrollbar=\"5\"]').forEach(x=>x.remove());(document.head||document.documentElement).append(s);})()";
 frame->ExecuteJavaScript(js,url,0);
}

void RootedApplyAllScrollbars(CefRefPtr<CefBrowser> b){if(!b)return;std::vector<CefString> ids;b->GetFrameIdentifiers(ids);for(const auto& id:ids)RootedApplyPageScrollbars(b->GetFrameByIdentifier(id));}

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
// Слои boot-листа повторяют RootedDesign.effective(): глобальная тема, затем
// наследование internal/error/popup, затем сам scope страницы. Иначе первый
// кадр отличался бы от кадра, который применяет design-api.js.
struct BootLayer{std::string type,color,gradient;};
bool BootHasBackground(CefRefPtr<CefDictionaryValue> holder){
 return holder&&holder->GetType("background")==VTYPE_DICTIONARY;
}
void BootTokens(CefRefPtr<CefDictionaryValue> holder,std::string* vars,std::string* surface){
 if(!holder||!vars)return;
 CefRefPtr<CefDictionaryValue> tokens=holder->GetDictionary("tokens");
 if(!tokens)return;
 CefDictionaryValue::KeyList keys;tokens->GetKeys(keys);
 for(const auto& key:keys){
  if(tokens->GetType(key)!=VTYPE_STRING)continue;
  const std::string name=key.ToString(),value=tokens->GetString(key);
  if(!BootNameSafe(name)||!BootValueSafe(value))continue;
  *vars+="--"+BootKebab(name)+":"+value+" !important;";
  if(surface&&name=="bg")*surface=value;
 }
}
void BootBackground(CefRefPtr<CefDictionaryValue> holder,BootLayer* bg){
 if(!holder||!bg)return;
 CefRefPtr<CefDictionaryValue> background=holder->GetDictionary("background");
 if(!background)return;
 if(background->GetType("type")==VTYPE_STRING)bg->type=background->GetString("type");
 if(background->GetType("color")==VTYPE_STRING)bg->color=background->GetString("color");
 if(background->GetType("gradient")==VTYPE_STRING)bg->gradient=background->GetString("gradient");
}
std::string BootPageBackground(const BootLayer& bg){
 if(bg.type=="color"&&BootValueSafe(bg.color))return "background:"+bg.color+" !important;";
 if(bg.type=="gradient"&&BootValueSafe(bg.gradient))return "background-image:"+bg.gradient+" !important;";
 return std::string();
}
// customCSS уже проверен при записи (design.cc CssIsSafe). В inline-лист он
// попадает только без разметки, чтобы из <style> нельзя было выйти.
bool BootCssSafe(const std::string& css){
 if(css.empty()||css.size()>65536)return false;
 if(css.find('<')!=std::string::npos)return false;
 std::string lower=css;
 for(auto& ch:lower)ch=static_cast<char>(::tolower(static_cast<unsigned char>(ch)));
 return lower.find("@import")==std::string::npos;
}
void BootCss(CefRefPtr<CefDictionaryValue> holder,std::string* css){
 if(!holder||!css||holder->GetType("customCSS")!=VTYPE_STRING)return;
 const std::string value=holder->GetString("customCSS");
 *css=BootCssSafe(value)?value:std::string();
}
CefRefPtr<CefDictionaryValue> BootScope(CefRefPtr<CefDictionaryValue> scopes,const std::string& name){
 if(!scopes||name.empty()||scopes->GetType(name)!=VTYPE_DICTIONARY)return nullptr;
 return scopes->GetDictionary(name);
}
void BootLayerApply(CefRefPtr<CefDictionaryValue> layer,std::string* vars,std::string* surface,BootLayer* bg,std::string* css){
 if(!layer)return;
 BootTokens(layer,vars,surface);BootBackground(layer,bg);BootCss(layer,css);
}
}  // namespace

unsigned int RootedThemeSurfaceArgb(const std::string& scope){
 COLORREF color=RootedCurrentColors().bg;
 auto parsed=CefParseJSON(RootedDesignJson(),JSON_PARSER_RFC);
 auto design=parsed&&parsed->GetType()==VTYPE_DICTIONARY?parsed->GetDictionary():nullptr;
 std::string vars,surface,css;BootLayer background;
 if(design){
  BootLayerApply(design,&vars,&surface,&background,&css);
  auto scopes=design->GetDictionary("scopes");auto own=BootScope(scopes,scope);
  const bool error=scope.rfind("error",0)==0;
  const bool internal=!scope.empty()&&!error&&scope!="chrome"&&scope!="newtab"&&scope!="ai"&&scope!="popup";
  auto shared=BootScope(scopes,"internal");
  if(internal&&!BootHasBackground(shared))BootBackground(BootScope(scopes,"newtab"),&background);
  if(internal)BootLayerApply(shared,&vars,&surface,&background,&css);
  if(error&&scope!="error")BootLayerApply(BootScope(scopes,"error"),&vars,&surface,&background,&css);
  if(scope=="shieldsPopup"&&!BootHasBackground(own))BootLayerApply(BootScope(scopes,"shields"),&vars,&surface,&background,&css);
  if(scope=="downloadsPopup"&&!BootHasBackground(own))BootLayerApply(BootScope(scopes,"downloads"),&vars,&surface,&background,&css);
  BootLayerApply(own,&vars,&surface,&background,&css);
  HexColor(surface,&color);
  // Images/videos have a configured backing color too; don't use mint while decoding.
  if(!background.type.empty()&&background.type!="default")HexColor(background.color,&color);
 }
 return 0xff000000u|(static_cast<unsigned int>(GetRValue(color))<<16)|
        (static_cast<unsigned int>(GetGValue(color))<<8)|static_cast<unsigned int>(GetBValue(color));
}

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

std::string RootedThemeBootStyle(const std::string& scope){
 RootedColors colors=RootedCurrentColors();
 char bg[8];sprintf_s(bg,"#%02x%02x%02x",GetRValue(colors.bg),GetGValue(colors.bg),GetBValue(colors.bg));
 std::string vars,surface,css;BootLayer background;
 CefRefPtr<CefValue> parsed=CefParseJSON(RootedDesignJson(),JSON_PARSER_RFC);
 CefRefPtr<CefDictionaryValue> design=
     parsed&&parsed->GetType()==VTYPE_DICTIONARY?parsed->GetDictionary():nullptr;
 if(design){
  BootLayerApply(design,&vars,&surface,&background,&css);
  CefRefPtr<CefDictionaryValue> scopes=design->GetDictionary("scopes");
  const bool error_surface=scope.rfind("error",0)==0;
  const bool internal_surface=!scope.empty()&&!error_surface&&scope!="chrome"&&
                              scope!="newtab"&&scope!="ai"&&scope!="popup";
  CefRefPtr<CefDictionaryValue> internal=BootScope(scopes,"internal");
  CefRefPtr<CefDictionaryValue> own=BootScope(scopes,scope);
  if(internal_surface&&!BootHasBackground(internal))BootBackground(BootScope(scopes,"newtab"),&background);
  if(internal_surface)BootLayerApply(internal,&vars,&surface,&background,&css);
  if(error_surface&&scope!="error")BootLayerApply(BootScope(scopes,"error"),&vars,&surface,&background,&css);
  if(scope=="shieldsPopup"&&!BootHasBackground(own))BootLayerApply(BootScope(scopes,"shields"),&vars,&surface,&background,&css);
  if(scope=="downloadsPopup"&&!BootHasBackground(own))BootLayerApply(BootScope(scopes,"downloads"),&vars,&surface,&background,&css);
  BootLayerApply(own,&vars,&surface,&background,&css);
 }
 const std::string page=BootPageBackground(background);
 // color-scheme в первом кадре: нативные контролы и скроллбары не мигают светлым.
 const bool boot_light=RootedThemeBootAttributes().find("data-theme=\"light\"")!=std::string::npos;
 std::string style="<style id=\"rooted-boot\">html{background-color:";
 // Match the persistent HTML canvas while an image/video is still decoding.
 style+=background.type!="default"&&BootValueSafe(background.color)?background.color:
        (BootValueSafe(surface)?surface:std::string(bg));
 style+=";color-scheme:";style+=boot_light?"light":"dark";style+="}";
 if(!vars.empty())style+=":root{"+vars+"}";
 if(!page.empty())style+="html,body{"+page+"}";
 if(!css.empty())style+=css;
 style+="</style>";
 return style;
}
