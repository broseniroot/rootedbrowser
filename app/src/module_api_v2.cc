#include "module_api_v2.h"
#include "module_ext.h"
#include "api_contract.generated.h"
#include <cctype>
#include <regex>
#include "automation.h"
#include "modules.h"
#include "shell.h"
#include "ai.h"
#include "design.h"
#include "design_catalog.inc"
#include "storage.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <vector>
#include "include/cef_parser.h"

namespace {
struct Entry{std::string id,module,type,target;CefRefPtr<CefDictionaryValue> data;uint64_t order=0;};
std::recursive_mutex mu;std::vector<Entry> entries;std::atomic<uint64_t> serial{0};std::map<int,CefRefPtr<CefListValue>> media;
std::string json(CefRefPtr<CefDictionaryValue>d){auto v=CefValue::Create();v->SetDictionary(d);return CefWriteJSON(v,JSON_WRITER_DEFAULT);}
std::string json(CefRefPtr<CefListValue>d){auto v=CefValue::Create();v->SetList(d);return CefWriteJSON(v,JSON_WRITER_DEFAULT);}
CefRefPtr<CefDictionaryValue> obj(const std::string&s){auto v=CefParseJSON(s,JSON_PARSER_RFC);return v&&v->GetType()==VTYPE_DICTIONARY?v->GetDictionary():nullptr;}
bool fail(std::string*e,const std::string&m){if(e)*e=m;return true;}
std::string id(const char*p){std::ostringstream o;o<<p<<'-'<<std::hex<<GetTickCount64()<<'-'<<++serial;return o.str();}
bool hookGlob(const std::string& pattern,const std::string& text){size_t p=0,t=0,star=std::string::npos,match=0;while(t<text.size()){if(p<pattern.size()&&(pattern[p]=='?'||pattern[p]==text[t])){++p;++t;}else if(p<pattern.size()&&pattern[p]=='*'){star=p++;match=t;}else if(star!=std::string::npos){p=star+1;t=++match;}else return false;}while(p<pattern.size()&&pattern[p]=='*')++p;return p==pattern.size();}
bool denied(std::string n){std::transform(n.begin(),n.end(),n.begin(),[](unsigned char c){return(char)std::tolower(c);});for(const char*x:{"token","key","secret","password","credential","auth","dpapi","nonce","cookie"})if(n.find(x)!=std::string::npos)return true;return false;}
Entry* own(const std::string&m,const std::string&i){for(auto&x:entries)if(x.module==m&&x.id==i)return &x;return nullptr;}
void add(const std::string&m,const std::string&t,const std::string&target,CefRefPtr<CefDictionaryValue>d,std::string*out){Entry x;x.id=id("ovr");x.module=m;x.type=t;x.target=target;x.data=d?d->Copy(false):CefDictionaryValue::Create();x.order=++serial;entries.push_back(x);if(out)*out=x.id;}
std::string page(const std::string&u){auto p=u.find('/',9);std::string x=p==std::string::npos?"":u.substr(p+1);if(x.rfind("app/",0)==0)x=x.substr(4);auto q=x.find_first_of(".?#");if(q!=std::string::npos)x.resize(q);return x;}
// Mount targets are a closed set so a typo answers with the allowed list
const char* const kMountPages[]={"ai","automation","bookmarks","confirm","data","design","downloads","downloads-popup","error","history","hotkeys","import","index","menu","modules","newtab","omnibox-popup","password-manager","providers","session","settings","shields","shields-popup"};
const char* const kMountSlots[]={"top","main","bottom","sidebar","widget"};
std::map<std::string,std::string> snaps;
std::map<std::string,std::set<std::string>> watches;std::map<std::string,std::string> watchLast;
std::string joinNames(const char* const* a,size_t n){std::string out;for(size_t i=0;i<n;++i){if(i)out+=", ";out+=a[i];}return out;}
std::string mountPagesText(){return joinNames(kMountPages,sizeof(kMountPages)/sizeof(kMountPages[0]));}
std::string mountSlotsText(){return joinNames(kMountSlots,sizeof(kMountSlots)/sizeof(kMountSlots[0]));}
bool validMountPage(const std::string&v){for(const char* x:kMountPages)if(v==x)return true;return false;}
bool validMountSlot(const std::string&v){for(const char* x:kMountSlots)if(v==x)return true;return false;}
std::string systemValue(const std::string&n);
bool knownSystemVar(const std::string&n){return systemValue(n).find("\"value\"")!=std::string::npos;}
// browser.chrome.setConfig is a real write: the keys live in design.layout,
// so getConfig reads back exactly what a module stored and the chrome picks
// up tabsPosition immediately.
bool RootedModuleV2ApplyChromeConfig(CefRefPtr<CefDictionaryValue> layout,std::string* error){
  auto design=obj(RootedDesignJson());auto current=design?design->GetDictionary("layout"):nullptr;
  auto merged=current?current->Copy(false):CefDictionaryValue::Create();
  CefDictionaryValue::KeyList keys;layout->GetKeys(keys);
  for(const auto& k:keys)merged->SetString(k,layout->GetString(k));
  auto patch=CefDictionaryValue::Create();patch->SetDictionary("layout",merged);
  std::string saved;return RootedDesignPatch(patch,-1,&saved,error);
}
std::string systemValue(const std::string&n){auto d=CefDictionaryValue::Create();if(n=="app.apiVersion")d->SetInt("value",2);else if(n=="app.apiRevision")d->SetString("value",kRootedApiRevision);else if(n=="user.name")d->SetString("value",RootedStorage::Setting("displayName"));else if(n=="theme.current")d->SetString("value",RootedStorage::Setting("theme"));else if(n=="theme.accent")d->SetString("value",RootedStorage::Setting("accent"));else if(n=="automation.enabled")d->SetBool("value",RootedAutomationExternalEnabled());else if(n=="automation.port")d->SetInt("value",RootedAutomationPort());else if(n=="modules.overrides")d->SetInt("value",(int)entries.size());else return "";return json(d);}
// Event names and permissions are generated; no hand-maintained parallel set.
void designChanged() {
  if (auto* shell = RootedShell::Primary()) shell->SettingsChanged();
}
bool safeCssValue(const std::string& value) {
  if (value.size() > 2048) return false;
  std::string lower = value;
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  // No rules, escapes, comments, resource loading, expressions or priorities.
  return lower.find_first_of("{};<>@\\\\!\r\n") == std::string::npos &&
         lower.find("url(") == std::string::npos &&
         lower.find("expression(") == std::string::npos &&
         lower.find("/*") == std::string::npos &&
         lower.find("image-set(") == std::string::npos;
}
bool validateDesign(CefRefPtr<CefDictionaryValue> p, std::string* error) {
  if (json(p).size() > 64 * 1024) { *error = "Scoped design payload exceeds 64 KiB"; return false; }
  const std::string scope = p->GetString("scope");
  // Scope membership and parameter types are checked by the shared RPC schema.
  if (scope.empty()) { *error = "scope is required"; return false; }
  if (p->HasKey("selector") && p->HasKey("elementId")) {
    *error = "Choose selector or elementId, not both"; return false;
  }
  const std::string selector = p->GetString("selector");
  if (selector.size() > 512 || selector.find_first_of("{}<>@\\\\\r\n") != std::string::npos) {
    *error = selector.size() > 512
                 ? "selector is " + std::to_string(selector.size()) +
                       " characters long, the limit is 512"
                 : "selector may not contain { } < > @ backslash or line breaks; "
                   "got '" + selector.substr(0, 80) + "'";
    return false;
  }
  static const std::regex property("(--)?[A-Za-z_][A-Za-z0-9_-]*");
  for (const char* field : {"css", "vars"}) {
    auto values = p->GetDictionary(field);
    if (!values) continue;
    CefDictionaryValue::KeyList keys; values->GetKeys(keys);
    if (keys.size() > 64) { *error = "At most 64 CSS properties per field"; return false; }
    for (const auto& key : keys) {
      const std::string name = key.ToString();
      if (!std::regex_match(name, property) || values->GetType(key) != VTYPE_STRING ||
          !safeCssValue(values->GetString(key))) {
        *error = "Unsafe scoped CSS property/value: " + name; return false;
      }
    }
  }
  return true;
}
}
void RootedModuleV2Initialize(){std::lock_guard<std::recursive_mutex>l(mu);entries.clear();serial=0;}
void RootedModuleV2Shutdown(){{std::lock_guard<std::recursive_mutex>l(mu);entries.clear();media.clear();}RootedModuleExtRemove("");}
void RootedModuleV2Remove(const std::string& m, const std::string&) {
  RootedModuleExtRemove(m);
  { std::lock_guard<std::recursive_mutex> lock(mu);
    entries.erase(std::remove_if(entries.begin(), entries.end(),
      [&](const Entry& x) { return x.module == m; }), entries.end()); }
  designChanged();
}
void RootedModuleV2RevertAll() {
  RootedModuleExtRemove("");
  { std::lock_guard<std::recursive_mutex> lock(mu); entries.clear(); }
  designChanged();
}
std::string RootedModuleV2DesignJson() {
  std::lock_guard<std::recursive_mutex> lock(mu);
  auto list = CefListValue::Create(); size_t n = 0;
  for (const auto& entry : entries) if (entry.type == "design") {
    auto item = entry.data->Copy(false);
    item->SetString("overrideId", entry.id); item->SetString("moduleId", entry.module);
    list->SetDictionary(n++, item);
  }
  return json(list);
}
int RootedModuleV2OverrideCount(const std::string&m){std::lock_guard<std::recursive_mutex>l(mu);return(int)std::count_if(entries.begin(),entries.end(),[&](const Entry&x){return m.empty()||x.module==m;});}
std::string RootedModuleV2OverridesJson(const std::string&m){std::lock_guard<std::recursive_mutex>l(mu);auto d=CefDictionaryValue::Create();auto a=CefListValue::Create();size_t n=0;for(auto&x:entries)if(m.empty()||x.module==m){auto v=CefDictionaryValue::Create();v->SetString("id",x.id);v->SetString("moduleId",x.module);v->SetString("type",x.type);v->SetString("target",x.target);a->SetDictionary(n++,v);}d->SetList("overrides",a);return json(d);}
void RootedModuleV2Emit(const std::string&e,CefRefPtr<CefDictionaryValue>p){if(!RootedApiIsKnownEvent(e))return;if(!p)p=CefDictionaryValue::Create();p->SetDouble("ts",(double)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());RootedAutomationEmit(e,json(p));}

// Read-only DOM outline pushed by each internal page (see common.js).
void RootedModuleV2StoreSnapshot(const std::string&pg,const std::string&snapshot){if(pg.empty()||snapshot.size()>256*1024)return;std::lock_guard<std::recursive_mutex>l(mu);snaps[pg]=snapshot;}
// system.watch subscriptions: emit system.changed when a watched value moves.
void RootedModuleV2SystemChanged(){std::vector<std::pair<std::string,std::string>> changed;{std::lock_guard<std::recursive_mutex>l(mu);std::set<std::string> names;for(const auto&w:watches)for(const auto&n:w.second)names.insert(n);for(const auto&n:names){std::string v=systemValue(n);auto it=watchLast.find(n);if(it==watchLast.end()||it->second!=v){watchLast[n]=v;changed.push_back({n,v});}}}for(const auto&c:changed){auto d=CefDictionaryValue::Create();d->SetString("name",c.first);auto v=obj(c.second);if(v&&v->HasKey("value"))d->SetValue("value",v->GetValue("value"));RootedModuleV2Emit("system.changed",d);}}
bool RootedModuleV2Rpc(const std::string&m,const std::string&method,CefRefPtr<CefDictionaryValue>p,std::string*r,std::string*e){
 if(!p)p=CefDictionaryValue::Create();if(r)*r="{}";
 // §9 extensions live in module_ext.cc with their own lock.
 if(method=="page.observe"||method=="page.unobserve"||method=="page.observers"||method=="shields.override"||method=="shields.overrides"||method=="shields.clearOverride"||method=="popups.intercept"||method=="popups.list"||method=="popups.unintercept"||method=="cookies.watch"||method=="cookies.unwatch"||method=="notify.remote")return RootedModuleExtRpc(m,method,p,r,e);
 std::lock_guard<std::recursive_mutex>l(mu);
 if(method=="registry.list"||method=="registry.own"){if(r)*r=RootedModuleV2OverridesJson(method=="registry.own"?m:"");return true;}
 if(method=="registry.revert"){std::string i=p->GetString("overrideId");if(!i.empty()&&!own(m,i))return fail(e,"Override is not owned by module");if(i.empty())RootedModuleExtRemove(m);entries.erase(std::remove_if(entries.begin(),entries.end(),[&](const Entry&x){return x.module==m&&(i.empty()||x.id==i);}),entries.end());designChanged();return true;}
 if(method=="ui.mount"||method=="newtab.registerWidget"){std::string html=p->GetString("html"),css=p->GetString("css"),js=p->GetString("js"),pg=method=="newtab.registerWidget"?"newtab":p->GetString("page").ToString(),slot=p->GetString("slot");if(slot.empty())slot="bottom";if(pg.empty())return fail(e,"ui.mount: parameter 'page' is required. Allowed values: "+mountPagesText());if(!validMountPage(pg))return fail(e,"ui.mount: parameter 'page' got unknown value '"+pg+"'. Allowed values: "+mountPagesText());if(!validMountSlot(slot))return fail(e,"ui.mount: parameter 'slot' got unknown value '"+slot+"'. Allowed values: "+mountSlotsText());if(html.empty()&&css.empty()&&js.empty())return fail(e,"ui.mount: pass at least one of 'html', 'css' or 'js'");size_t bytes=html.size()+css.size()+js.size();if(bytes>256*1024)return fail(e,"ui.mount: payload is "+std::to_string(bytes)+" bytes, the limit for 'html'+'css'+'js' is 262144");std::string low=html+css;if(low.find("<script src")!=std::string::npos)return fail(e,"ui.mount: external <script src> is not allowed in 'html'; put the code in the 'js' parameter");if(low.find("http://")!=std::string::npos||low.find("https://")!=std::string::npos)return fail(e,"ui.mount: remote URLs are not allowed in 'html'/'css'; inline the asset or use a data: URI");std::string i;auto d=p->Copy(false);d->SetString("page",pg);d->SetString("slot",slot);add(m,"ui_mount",pg+":"+slot,d,&i);designChanged();auto o=CefDictionaryValue::Create();o->SetString("mountId",i);o->SetString("page",pg);o->SetString("slot",slot);o->SetBool("live",true);o->SetBool("scriptExecuted",!js.empty());if(r)*r=json(o);return true;}
 if(method=="ui.update"){std::string mid=p->GetString("mountId");if(mid.empty())return fail(e,"ui.update: parameter 'mountId' is required (the value returned by ui.mount); registry.own({}) lists your mounts");auto*x=own(m,mid);if(!x||x->type!="ui_mount")return fail(e,"ui.update: unknown mountId '"+mid+"'; registry.own({}) lists the mounts owned by this module");bool touched=false;for(const char*k:{"html","css","js"})if(p->HasKey(k)){x->data->SetString(k,p->GetString(k));touched=true;}if(p->HasKey("slot")){std::string slot=p->GetString("slot");if(!validMountSlot(slot))return fail(e,"ui.update: parameter 'slot' got unknown value '"+slot+"'. Allowed values: "+mountSlotsText());x->data->SetString("slot",slot);x->target=x->data->GetString("page").ToString()+":"+slot;touched=true;}if(!touched)return fail(e,"ui.update: nothing to update; pass 'html', 'css', 'js' or 'slot'");designChanged();auto o=CefDictionaryValue::Create();o->SetString("mountId",mid);o->SetBool("live",true);if(r)*r=json(o);return true;}
 if(method=="ui.unmount"||method=="ui.unmountAll"){std::string i=p->GetString("mountId");if(method=="ui.unmount"&&i.empty())return fail(e,"ui.unmount: parameter 'mountId' is required; call ui.unmountAll({}) to remove every mount of this module");size_t before=entries.size();entries.erase(std::remove_if(entries.begin(),entries.end(),[&](const Entry&x){return x.module==m&&x.type=="ui_mount"&&(method=="ui.unmountAll"||x.id==i);}),entries.end());size_t removed=before-entries.size();if(method=="ui.unmount"&&removed==0)return fail(e,"ui.unmount: unknown mountId '"+i+"'; registry.own({}) lists the mounts owned by this module");designChanged();auto o=CefDictionaryValue::Create();o->SetInt("removed",(int)removed);o->SetBool("live",true);if(r)*r=json(o);return true;}
 if(method=="design.validate"){auto design=p->GetDictionary("design"),patch=p->GetDictionary("patch");if(!design&&!patch)return fail(e,"design.validate: pass 'design' (a full document) or 'patch' (a partial document) as an object");if(design&&patch)return fail(e,"design.validate: pass either 'design' or 'patch', not both");int rev=-1;std::string err;bool ok=design?RootedDesignValidate(design,&rev,&err):RootedDesignValidatePatch(patch,&rev,&err);auto o=CefDictionaryValue::Create();o->SetBool("valid",ok);o->SetInt("revision",rev);if(!ok)o->SetString("error",err.empty()?"invalid design":err);o->SetString("mode",design?"design":"patch");if(r)*r=json(o);return true;}
 if(method=="design.elements"){auto a=CefListValue::Create();size_t n=0;std::string prefix=p->GetString("prefix");for(const auto& x:kRootedDesignElements){if(!prefix.empty()&&std::string(x.id).rfind(prefix,0)!=0)continue;auto d=CefDictionaryValue::Create();d->SetString("id",x.id);d->SetString("selector",x.selector);a->SetDictionary(n++,d);}auto o=CefDictionaryValue::Create();o->SetList("elements",a);o->SetInt("count",(int)n);o->SetString("usage","design.elements ids are the keys of design.json \"elements\"; each value is a CSS property object");if(r)*r=json(o);return true;}
 if(method=="design.scopes"){auto a=CefListValue::Create();size_t n=0;for(const char* x:kRootedDesignScopeNames)a->SetString(n++,x);auto o=CefDictionaryValue::Create();o->SetList("scopes",a);o->SetInt("count",(int)n);o->SetString("usage","design.json \"scopes\" maps a scope name to {selector:{cssProperty:value}}; design.scopedApply(scope,selector,css) is the ephemeral form");if(r)*r=json(o);return true;}
 if(method=="ui.pages"){auto a=CefListValue::Create();size_t n=0;{for(const char* q:kMountPages){auto d=CefDictionaryValue::Create();d->SetString("page",q);d->SetString("url",std::string("rooted://app/")+q+".html");d->SetBool("hasSnapshot",snaps.count(q)>0);size_t mounted=0;for(const auto&x:entries)if(x.type=="ui_mount"&&x.target.rfind(std::string(q)+":",0)==0)++mounted;d->SetInt("mounts",(int)mounted);a->SetDictionary(n++,d);}}auto slots=CefListValue::Create();size_t sn=0;for(const char* q:kMountSlots)slots->SetString(sn++,q);auto o=CefDictionaryValue::Create();o->SetList("pages",a);o->SetList("slots",slots);if(r)*r=json(o);return true;}
 if(method=="ui.snapshot"){std::string pg=p->GetString("page");if(pg.empty())return fail(e,"ui.snapshot: parameter 'page' is required. Allowed values: "+mountPagesText());if(!validMountPage(pg))return fail(e,"ui.snapshot: parameter 'page' got unknown value '"+pg+"'. Allowed values: "+mountPagesText());auto it=snaps.find(pg);if(it==snaps.end())return fail(e,"ui.snapshot: no snapshot captured for page '"+pg+"' yet; open that page once (ui.pages({}) reports hasSnapshot)");if(r)*r=it->second;return true;}
 if(method=="system.list"){if(r)*r=RootedModuleApiSchemaJson();return true;}
 if(method=="system.get"){std::string n=p->GetString("name");if(denied(n))return fail(e,"System variable denied");std::string v=systemValue(n);if(v.empty())return fail(e,"Unknown system variable");if(r)*r=v;return true;}
 if(method=="system.watch"||method=="system.unwatch"){std::vector<std::string> want;auto names=p->GetList("names");if(names)for(size_t i=0;i<names->GetSize();++i)want.push_back(names->GetString(i));else if(p->HasKey("name"))want.push_back(p->GetString("name"));if(want.empty())return fail(e,method+": pass parameter 'name' (string) or 'names' (array of strings); system.list({}) returns every readable variable");for(const auto&n:want)if(!knownSystemVar(n))return fail(e,method+": unknown system variable '"+n+"'; system.list({}) returns every readable variable");auto&set=watches[m];for(const auto&n:want){if(method=="system.watch"){set.insert(n);watchLast[n]=systemValue(n);}else set.erase(n);}auto a=CefListValue::Create();size_t n2=0;for(const auto&x:set)a->SetString(n2++,x);auto o=CefDictionaryValue::Create();o->SetList("watching",a);o->SetString("event","system.changed");if(r)*r=json(o);return true;}
 if(method=="ai.chat.send"){std::string text=p->GetString("text");if(text.empty())return fail(e,"text required");auto q=CefDictionaryValue::Create();q->SetString("type","aiModulePrompt");q->SetString("data",text);q->SetBool("autoSend",!p->HasKey("autoSend")||p->GetBool("autoSend"));q->SetString("requestId",id("ai"));RootedShell::BroadcastAI(json(q));if(r)*r=json(q);return true;}
 if(method=="ai.model.list"){if(r)*r=RootedAiModelsJson();return true;}
 if(method=="ai.effort.list"){auto d=CefDictionaryValue::Create();auto a=CefListValue::Create();const char*x[]={"default","none","low","medium","high","xhigh"};for(size_t i=0;i<6;i++)a->SetString(i,x[i]);d->SetList("levels",a);if(r)*r=json(d);return true;}
 if(method=="ai.mode.get"){auto d=CefDictionaryValue::Create();d->SetString("mode",RootedStorage::Setting("ai.mode"));if(r)*r=json(d);return true;}
 if(method=="ai.model.set"||method=="ai.effort.set"||method=="ai.mode.set"){std::string k=method.substr(3,method.find('.',3)-3),v=p->GetString(k=="model"?"modelId":k=="effort"?"level":"mode");auto d=CefDictionaryValue::Create();d->SetString("previous",RootedStorage::Setting("ai."+k));RootedStorage::SetSetting("ai."+k,v);add(m,"ai_pref",k,p,nullptr);if(r)*r=json(d);return true;}
 if(method=="ai.raw.complete")return fail(e,"ai.raw.complete requires the native provider bridge");
 if(method=="ai.skills.list"){if(r)*r=RootedSkillsListJson();return true;}
 if(method=="ai.skills.run"||method=="ai.subagent.spawn")return fail(e,"Module skill/subagent execution is not implemented in this build");
 if(method=="browser.chrome.getConfig"){auto design=obj(RootedDesignJson());auto layout=design?design->GetDictionary("layout"):nullptr;auto d=CefDictionaryValue::Create();d->SetString("windowControls",layout&&layout->HasKey("windowControls")?layout->GetString("windowControls"):CefString("right"));d->SetString("tabsPosition",layout&&layout->HasKey("tabsPosition")?layout->GetString("tabsPosition"):CefString("top"));d->SetString("omniboxWidth",layout&&layout->HasKey("omniboxWidth")?layout->GetString("omniboxWidth"):CefString("normal"));d->SetString("source","design.layout");if(r)*r=json(d);return true;}
 if(method=="browser.window.setTitle"){std::string t=p->GetString("title");if(t.empty())return fail(e,"browser.window.setTitle: parameter 'title' is required (1-200 characters)");if(t.size()>200)return fail(e,"browser.window.setTitle: parameter 'title' is "+std::to_string(t.size())+" characters, the limit is 200");auto*sh=RootedShell::Primary();if(!sh||!sh->NativeWindow())return fail(e,"browser.window.setTitle: no browser window is open");std::string i;add(m,"title",method,p,&i);SetWindowTextW(sh->NativeWindow(),CefString(t).ToWString().c_str());auto d=CefDictionaryValue::Create();d->SetString("overrideId",i);d->SetString("title",t);d->SetBool("applied",true);if(r)*r=json(d);return true;}
 if(method=="browser.chrome.setConfig"){static const char* const kControls[]={"left","right"};static const char* const kTabs[]={"top","bottom","left","right"};static const char* const kWidths[]={"normal","wide","full"};bool any=false;auto patch=CefDictionaryValue::Create();if(p->HasKey("windowControls")){std::string v=p->GetString("windowControls");bool ok=false;for(const char* x:kControls)if(v==x)ok=true;if(!ok)return fail(e,"browser.chrome.setConfig: parameter 'windowControls' got '"+v+"'. Allowed values: "+joinNames(kControls,2));patch->SetString("windowControls",v);any=true;}if(p->HasKey("tabsPosition")){std::string v=p->GetString("tabsPosition");bool ok=false;for(const char* x:kTabs)if(v==x)ok=true;if(!ok)return fail(e,"browser.chrome.setConfig: parameter 'tabsPosition' got '"+v+"'. Allowed values: "+joinNames(kTabs,4));patch->SetString("tabsPosition",v);any=true;}if(p->HasKey("omniboxWidth")){std::string v=p->GetString("omniboxWidth");bool ok=false;for(const char* x:kWidths)if(v==x)ok=true;if(!ok)return fail(e,"browser.chrome.setConfig: parameter 'omniboxWidth' got '"+v+"'. Allowed values: "+joinNames(kWidths,3));patch->SetString("omniboxWidth",v);any=true;}if(!any)return fail(e,"browser.chrome.setConfig: pass at least one of 'windowControls', 'tabsPosition' or 'omniboxWidth'");std::string i;add(m,"chrome",method,p,&i);std::string applyError;bool applied=RootedModuleV2ApplyChromeConfig(patch,&applyError);auto d=CefDictionaryValue::Create();d->SetString("overrideId",i);d->SetBool("applied",applied);if(!applied&&!applyError.empty())d->SetString("warning",applyError);if(r)*r=json(d);return true;}
 if(method=="browser.window.getTitle"){wchar_t b[512]={};auto*s=RootedShell::Primary();if(s)GetWindowTextW(s->NativeWindow(),b,512);auto d=CefDictionaryValue::Create();d->SetString("title",CefString(b));if(r)*r=json(d);return true;}
 if(method=="browser.window.getState"){auto*sh=RootedShell::Primary();std::string st="normal";bool focused=false;int w=0,h=0;if(sh){HWND hw=sh->NativeWindow();if(hw){if(IsIconic(hw))st="minimized";else if(sh->IsFullscreen())st="fullscreen";else if(IsZoomed(hw))st="maximized";focused=(GetForegroundWindow()==hw);RECT rc{};if(GetWindowRect(hw,&rc)){w=(int)(rc.right-rc.left);h=(int)(rc.bottom-rc.top);}}}auto d=CefDictionaryValue::Create();d->SetString("state",st);d->SetBool("focused",focused);d->SetInt("width",w);d->SetInt("height",h);if(r)*r=json(d);return true;}
 if(method=="browser.window.restore"||method=="browser.window.minimize"){auto*s=RootedShell::Primary();if(s)ShowWindow(s->NativeWindow(),method=="browser.window.minimize"?SW_MINIMIZE:SW_RESTORE);return true;}
 if(method=="media.list"||method=="media.get"){int tab=p->GetInt("tabId");if(!tab&&m!="@external")tab=RootedModulesAttachedTab(m);auto d=CefDictionaryValue::Create();auto list=media.count(tab)?media[tab]->Copy():CefListValue::Create();if(method=="media.get"){int index=p->GetInt("index");if(index<0||!list||static_cast<size_t>(index)>=list->GetSize())return fail(e,"Media item not found");d->SetDictionary("item",list->GetDictionary(index)->Copy(false));}else d->SetList("items",list);if(r)*r=json(d);return true;}
 if(method=="media.control"){int tab=p->GetInt("tabId");if(!tab)tab=RootedModulesAttachedTab(m);std::string action=p->GetString("action");if(action!="play"&&action!="pause"&&action!="seek"&&action!="volume"&&action!="mute")return fail(e,"Unknown media action");auto sh=RootedShell::OwnerForTab(tab);auto b=sh?sh->BrowserForAI(tab):nullptr;if(!b||!b->GetMainFrame())return fail(e,"Tab not found");b->GetMainFrame()->ExecuteJavaScript("window.__rootedMediaControl&&window.__rootedMediaControl("+json(p)+")",b->GetMainFrame()->GetURL(),0);return true;}
 if(method=="hooks.register"){std::string point=p->GetString("point"),action=p->GetString("action"),pattern=p->GetString("match");if(point!="request.before")return fail(e,"Only request.before modification hooks are supported");if(action!="block"&&action!="redirect"&&action!="headers"&&action!="respond")return fail(e,"Hook action must be block, redirect, headers or respond");if(action=="respond"&&!RootedModuleExtValidResponse(p->GetDictionary("response"),e))return true;if(pattern.size()>2048)return fail(e,"Hook match is too long");if(action=="redirect"){std::string to=p->GetString("redirectUrl");if(to.rfind("http://",0)!=0&&to.rfind("https://",0)!=0)return fail(e,"redirectUrl must be HTTP(S)");}int count=0;for(const auto& x:entries)if(x.module==m&&x.type=="hook")++count;if(count>=64)return fail(e,"At most 64 hooks per module");auto headers=p->GetDictionary("setHeaders");if(headers){CefDictionaryValue::KeyList keys;headers->GetKeys(keys);if(keys.size()>64)return fail(e,"Too many hook headers");for(const auto& key:keys){std::string lower=key.ToString();std::transform(lower.begin(),lower.end(),lower.begin(),[](unsigned char c){return(char)std::tolower(c);});if(lower=="host"||lower=="content-length"||headers->GetString(key).ToString().find_first_of("\r\n")!=std::string::npos)return fail(e,"Unsafe hook header");}}auto stored=p->Copy(false);if(stored->GetList("removeHeaders")&&!stored->GetDictionary("setHeaders"))stored->SetDictionary("setHeaders",CefDictionaryValue::Create());std::string i;add(m,"hook",point,stored,&i);auto d=CefDictionaryValue::Create();d->SetString("hookId",i);d->SetString("point",point);d->SetInt("timeoutMs",500);if(r)*r=json(d);return true;}
 if(method=="hooks.unregister"){std::string hook=p->GetString("hookId");if(!own(m,hook))return fail(e,"Hook is not owned by module");entries.erase(std::remove_if(entries.begin(),entries.end(),[&](const Entry&x){return x.module==m&&x.type=="hook"&&x.id==hook;}),entries.end());return true;}
 if(method=="hooks.list"){auto d=CefDictionaryValue::Create();auto a=CefListValue::Create();size_t n=0;for(const auto& x:entries)if(x.module==m&&x.type=="hook"){auto item=x.data->Copy(false);item->SetString("hookId",x.id);a->SetDictionary(n++,item);}d->SetList("hooks",a);if(r)*r=json(d);return true;}
 if(method=="memory.modules"||method=="memory.read"||method=="memory.write"||method=="memory.scan")return fail(e,"Experimental memory API requires the separately granted host-local transport, not browser RPC");
 if (method == "design.scopedApply") {
   std::string error;
   if (!validateDesign(p, &error)) return fail(e, error);
   size_t count = 0; for (const auto& x : entries) if (x.module == m && x.type == "design") ++count;
   if (count >= 64) return fail(e, "At most 64 design overlays per module");
   std::string override_id; add(m, "design", p->GetString("scope"), p, &override_id);
   auto out = CefDictionaryValue::Create(); out->SetString("overrideId", override_id);
   if (r) *r = json(out);
   designChanged(); return true;
 }
 if (method == "design.scopedList") {
   auto out = CefDictionaryValue::Create(); auto list = CefListValue::Create(); size_t n = 0;
   for (const auto& x : entries) if (x.module == m && x.type == "design") {
     auto item = x.data->Copy(false); item->SetString("overrideId", x.id); item->SetString("moduleId", m);
     list->SetDictionary(n++, item);
   }
   out->SetList("overrides", list); if (r) *r = json(out); return true;
 }
 if (method == "design.scopedRevert") {
   const std::string override_id = p->GetString("overrideId");
   auto* entry = override_id.empty() ? nullptr : own(m, override_id);
   if (!override_id.empty() && (!entry || entry->type != "design")) return fail(e, "Design override is not owned by module");
   entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const Entry& x) {
     return x.module == m && x.type == "design" && (override_id.empty() || x.id == override_id);
   }), entries.end());
   designChanged(); return true;
 }
 return false;
}
bool RootedModuleV2ExternalRpc(const std::string&method,CefRefPtr<CefDictionaryValue>p,std::string*r,std::string*e){if(method=="system.list"||method=="system.get"||method=="browser.chrome.getConfig"||method=="browser.window.getState"||method=="media.list"||method=="media.get"||method=="design.scopedList")return RootedModuleV2Rpc("@external",method,p,r,e);return false;}
// Embedded frames (players on another domain, e.g. a film site with the video
// in an iframe): only «is something audible here» for the tab sound state and
// the visualizer; media.list / media.control stay main-frame only.
static void InjectFrameAudio(CefRefPtr<CefFrame>f){std::string url=f->GetURL();if(url.rfind("http://",0)!=0&&url.rfind("https://",0)!=0)return;const char* js=R"FRAMEAUDIO((()=>{if(window.__rootedFrameAudio||typeof window.cefQuery!=='function')return;window.__rootedFrameAudio=1;const q=window.cefQuery;let last=false;const post=a=>{last=a;try{q({request:JSON.stringify({cmd:'frameAudio',audible:a}),onSuccess:()=>{},onFailure:()=>{}})}catch(e){}};const check=()=>{let a=false;for(const m of document.querySelectorAll('video,audio'))if(!m.paused&&!m.ended&&!m.muted&&m.volume>0){a=true;break}if(a!==last)post(a)};for(const e of ['play','playing','pause','ended','volumechange','emptied'])document.addEventListener(e,check,{capture:true,passive:true});addEventListener('pagehide',()=>{if(last)post(false)});setInterval(check,2000);check()})();)FRAMEAUDIO";f->ExecuteJavaScript(js,url,0);}
void RootedModuleV2InjectFrame(CefRefPtr<CefFrame>f){if(!f)return;if(!f->IsMain()){InjectFrameAudio(f);return;}std::string url=f->GetURL();if(url.rfind("http://",0)==0||url.rfind("https://",0)==0){RootedModuleExtInjectObservers(f);const char* js=R"MEDIA((()=>{if(window.__rootedMediaV2)return;window.__rootedMediaV2=1;const send=(event='',index=0)=>{const items=[...document.querySelectorAll('video,audio')].slice(0,128).map((m,i)=>({id:'media-'+i,index:i,kind:m.tagName.toLowerCase(),state:m.ended?'ended':m.paused?'paused':'playing',duration:Number.isFinite(m.duration)?m.duration:0,position:m.currentTime||0,volume:m.volume,muted:m.muted,width:m.videoWidth||0,height:m.videoHeight||0,codecHint:(m.currentSrc||m.src||'').split('?')[0].split('.').pop().slice(0,16),eme:!!m.mediaKeys,readyState:m.readyState,networkState:m.networkState,decodedFrames:m.webkitVideoDecodedByteCount||0,droppedFrames:(m.getVideoPlaybackQuality?m.getVideoPlaybackQuality().droppedVideoFrames:0)||0}));if(typeof window.cefQuery==='function')window.cefQuery({request:JSON.stringify({cmd:'moduleMediaReport',items,event,index}),onSuccess:()=>{},onFailure:()=>{}})};const bind=()=>document.querySelectorAll('video,audio').forEach((m,i)=>{if(m.dataset.rootedMediaV2)return;m.dataset.rootedMediaV2='1';for(const e of ['play','pause','ended','seeked'])m.addEventListener(e,()=>send('media.'+e,i),{passive:true})});new MutationObserver(()=>{bind();send()}).observe(document.documentElement,{subtree:true,childList:true});window.__rootedMediaControl=q=>{const m=document.querySelectorAll('video,audio')[q.index];if(!m)return;if(q.action==='play')m.play().catch(()=>{});else if(q.action==='pause')m.pause();else if(q.action==='seek')m.currentTime=Math.max(0,+q.value||0);else if(q.action==='volume')m.volume=Math.max(0,Math.min(1,+q.value||0));else if(q.action==='mute')m.muted=!!q.value;send()};bind();send();if(typeof window.cefQuery==='function')setInterval(send,2000)})();)MEDIA";f->ExecuteJavaScript(js,url,0);
 // «Только на вкладке со звуком»: the spectrum of this tab alone. captureStream()
 // taps the element without changing what is played; the analyser is never
 // connected to the speakers. Cross-origin/WebAudio-only pages report
 // "unsupported" (silence while audible) and the shell falls back to loopback.
 // Bands are summed power with an automatic gain (like audio_visualizer.cc),
 // so quiet pages and low element volume still drive the visualizer.
 // "level" (OWNER-REQUESTS-8.9.10.6 §4): RMS × element volume (captureStream
 // is taken before element.volume), −50…−6 dBFS → 0..1, attack ~50 / release ~300 ms.
 const char* viz=R"VIZ((()=>{if(window.__rootedVizTap)return;const V={on:false,ctx:null,an:null,taps:new Map(),timer:0,quiet:0,sentSilence:true,ref:-66,lv:0,td:null};const send=(bands,unsupported,level)=>{if(typeof window.cefQuery==='function')window.cefQuery({request:JSON.stringify({cmd:'audioVizBands',bands,unsupported:!!unsupported,level:Math.round((level||0)*100)/100}),onSuccess:()=>{},onFailure:()=>{}})};const attach=()=>{for(const m of document.querySelectorAll('video,audio')){let t=V.taps.get(m);if(t===null)continue;if(m.paused&&!t)continue;try{if(!t){const st=(m.captureStream||m.mozCaptureStream).call(m);t={st,src:null,key:''};V.taps.set(m,t);}const tracks=t.st.getAudioTracks(),key=tracks.map(x=>x.id).join(',');if(key!==t.key){if(t.src){try{t.src.disconnect()}catch(_){}t.src=null;}t.key=key;if(tracks.length){t.src=V.ctx.createMediaStreamSource(new MediaStream(tracks));t.src.connect(V.an);}}}catch(_){V.taps.set(m,null);}}};const bands=(buf,rate)=>{const db=[],bin=rate/(V.an.fftSize);let top=-Infinity;for(let b=0;b<24;b++){const lo=40*Math.pow(400,b/24),hi=40*Math.pow(400,(b+1)/24);let from=Math.max(1,Math.floor(lo/bin)),to=Math.min(buf.length,Math.max(from+1,Math.floor(hi/bin))),p=0;for(let k=from;k<to;k++)if(buf[k]>-200)p+=Math.pow(10,buf[k]/10);const d=10*Math.log10(p+1e-14);db.push(d);if(d>top)top=d;}if(top<-100){V.ref=Math.max(-66,V.ref-.2);return null;}V.ref=Math.min(0,Math.max(-66,top>V.ref?top:V.ref-.2));const out=[];let loud=false;for(const d of db){const v=Math.max(0,Math.min(1,(d-V.ref+48)/54));if(v>.02)loud=true;out.push(Math.round(v*100)/100);}return loud?out:null;};const tick=()=>{if(!V.on)return;if(V.ctx.state==='suspended')V.ctx.resume().catch(()=>{});attach();const buf=new Float32Array(V.an.frequencyBinCount);V.an.getFloatFrequencyData(buf);const b=bands(buf,V.ctx.sampleRate);const media=[...document.querySelectorAll('video,audio')],playing=media.some(m=>!m.paused&&!m.muted&&m.volume>0);if(!V.td||V.td.length!==V.an.fftSize)V.td=new Float32Array(V.an.fftSize);V.an.getFloatTimeDomainData(V.td);let sq=0;for(let i=0;i<V.td.length;i++)sq+=V.td[i]*V.td[i];let vol=0;for(const m of media)if(!m.paused&&!m.muted)vol=Math.max(vol,m.volume);const goal=Math.max(0,Math.min(1,(20*Math.log10(Math.sqrt(sq/V.td.length)*vol+1e-7)+50)/44));V.lv+=(goal-V.lv)*(goal>V.lv?.48:.1);if(b){V.quiet=0;V.sentSilence=false;send(b,false,V.lv);return;}if(!V.sentSilence){V.sentSilence=true;send([]);}if(playing&&++V.quiet===45)send([],true);};window.__rootedVizTap=(on)=>{on=!!on;if(on===V.on)return;V.on=on;if(!on){clearInterval(V.timer);V.timer=0;for(const t of V.taps.values())if(t&&t.src)try{t.src.disconnect()}catch(_){}V.taps.clear();if(V.ctx){V.ctx.suspend().catch(()=>{});}return;}try{V.ctx=V.ctx||new AudioContext();V.an=V.an||V.ctx.createAnalyser();V.an.fftSize=2048;V.an.smoothingTimeConstant=.45;V.ctx.resume().catch(()=>{});}catch(_){V.on=false;send([],true);return;}V.quiet=0;V.sentSilence=true;V.timer=setInterval(tick,33);};})();)VIZ";
 f->ExecuteJavaScript(viz,url,0);return;}if(url.rfind("rooted://",0)!=0)return;f->ExecuteJavaScript("window.__rootedApplyModuleDesign&&window.__rootedApplyModuleDesign("+RootedModuleV2DesignJson()+");",url,0);std::string pg=page(f->GetURL());auto a=CefListValue::Create();size_t n=0;{std::lock_guard<std::recursive_mutex>l(mu);for(auto&x:entries)if(x.type=="ui_mount"&&x.target.rfind(pg+":",0)==0){auto d=x.data->Copy(false);d->SetString("moduleId",x.module);d->SetString("mountId",x.id);a->SetDictionary(n++,d);}}std::string js=std::string("(()=>{const mounts=")+json(a)+R"MV2(;const SHADOW=['cefQuery','RootedDesign','rooted','fetch','XMLHttpRequest','WebSocket','localStorage','sessionStorage','indexedDB','importScripts'];const push=(level,text)=>{try{if(typeof window.cefQuery==='function')window.cefQuery({request:JSON.stringify({cmd:'debugPush',level:String(level),err:'[rooted-module] '+String(text)}),onSuccess:()=>{},onFailure:()=>{}})}catch(_){}try{(level==='error'?console.error:console.log)('[rooted-module]',String(text))}catch(_){}};const SLOTS={top:'header,.page-head,.topbar,.head',bottom:'footer,.page-foot,.foot',sidebar:'aside,.sidebar,.side,nav.side',main:'main,.page-main',widget:'.widgets,main,.page-main'};const host=(slot)=>document.querySelector(SLOTS[String(slot||'main')]||SLOTS.main)||document.querySelector('main,.page-main')||document.body;const rect=(el)=>{if(!el)return null;const r=el.getBoundingClientRect();return{x:r.x,y:r.y,width:r.width,height:r.height,top:r.top,left:r.left}};const run=(m,x)=>{if(!m.js)return;const api={mountId:String(m.mountId||''),moduleId:String(m.moduleId||''),page:String(m.page||''),slot:String(m.slot||'main'),settings:m.settings||{},root:x,log:(t)=>push('info',(m.moduleId||'module')+': '+String(t)),error:(t)=>push('error',(m.moduleId||'module')+': '+String(t)),query:(sel)=>{try{return x.querySelector(String(sel))}catch(_){return null}},queryAll:(sel)=>{try{return[...x.querySelectorAll(String(sel))]}catch(_){return[]}},readPage:(sel)=>{try{return[...document.querySelectorAll(String(sel))].slice(0,200).map(el=>({tag:el.tagName.toLowerCase(),id:el.id||'',className:typeof el.className==='string'?el.className:'',text:(el.textContent||'').trim().slice(0,160),rect:rect(el)}))}catch(_){return[]}},measure:(sel)=>{try{return rect(sel?document.querySelector(String(sel)):x)}catch(_){return null}},count:(sel)=>{try{return document.querySelectorAll(String(sel)).length}catch(_){return 0}}};try{const fn=new Function('root','api',...SHADOW,String(m.js));fn(x,api,...SHADOW.map(()=>undefined))}catch(err){push('error',(m.moduleId||'module')+' ui.mount js: '+String(err&&err.message||err))}};const apply=(list)=>{const live=Array.isArray(list)?list:[];document.querySelectorAll('[data-rooted-v2]').forEach(x=>x.remove());for(const m of live){const x=document.createElement('section');x.dataset.rootedV2='1';x.dataset.mountId=String(m.mountId||'');x.dataset.rootedSlot=String(m.slot||'main');x.dataset.designId='module.'+m.moduleId+'.'+m.slot;x.innerHTML='<style>'+String(m.css||'')+'</style>'+String(m.html||'');host(m.slot).append(x);run(m,x)}window.__rootedModuleMounts=live;try{window.dispatchEvent(new CustomEvent('rooted-module-mounts',{detail:{count:live.length}}))}catch(_){}};window.__rootedApplyModuleMounts=apply;apply(mounts)})();)MV2";f->ExecuteJavaScript(js,f->GetURL(),0);}

bool RootedModuleV2MediaReport(RootedShell* shell,CefRefPtr<CefBrowser> browser,CefRefPtr<CefDictionaryValue> request,CefRefPtr<CefMessageRouterBrowserSide::Callback> callback){int tab=shell?shell->TabIdForBrowser(browser):0;auto items=request->GetList("items");if(!tab||!items||items->GetSize()>128){callback->Failure(-2,"invalid media report");return true;}for(size_t i=0;i<items->GetSize();++i){auto x=items->GetDictionary(i);if(!x||x->GetString("kind").ToString().size()>8){callback->Failure(-2,"invalid media item");return true;}}{{std::lock_guard<std::recursive_mutex>l(mu);media[tab]=items->Copy();}}bool audible=false;for(size_t i=0;i<items->GetSize();++i){auto x=items->GetDictionary(i);if(x&&x->GetString("state").ToString()=="playing"&&!x->GetBool("muted")&&(x->GetType("volume")==VTYPE_INT?x->GetInt("volume")>0:x->GetDouble("volume")>0))audible=true;}if(shell)shell->OnAudioState(tab,audible);std::string event=request->GetString("event");if(event=="media.play"||event=="media.pause"||event=="media.ended"||event=="media.seeked"){auto d=CefDictionaryValue::Create();d->SetInt("tabId",tab);d->SetInt("index",request->GetInt("index"));RootedModuleV2Emit(event,d);}callback->Success("{}");return true;}
bool RootedModuleV2BeforeRequest(CefRefPtr<CefRequest> request,std::string* redirect,bool* block,CefRefPtr<CefDictionaryValue>* respond){if(block)*block=false;if(redirect)redirect->clear();if(!request)return false;std::lock_guard<std::recursive_mutex>l(mu);bool changed=false;for(const auto& x:entries){if(x.type!="hook"||x.target!="request.before")continue;std::string pattern=x.data->GetString("match");if(!pattern.empty()&&!hookGlob(pattern,request->GetURL().ToString()))continue;std::string action=x.data->GetString("action");if(action=="respond"){if(respond&&!*respond){auto spec=x.data->GetDictionary("response");*respond=spec?spec->Copy(false):CefDictionaryValue::Create();changed=true;}continue;}if(action=="block"){if(block)*block=true;changed=true;}else if(action=="redirect"){std::string to=x.data->GetString("redirectUrl");if(to.rfind("https://",0)==0||to.rfind("http://",0)==0){request->SetURL(to);if(redirect)*redirect=to;changed=true;}}auto set=x.data->GetDictionary("setHeaders");if(set){CefRequest::HeaderMap h;request->GetHeaderMap(h);auto remove=x.data->GetList("removeHeaders");for(size_t j=0;remove&&j<remove->GetSize();++j){std::string name=remove->GetString(j);for(auto it=h.begin();it!=h.end();){if(_stricmp(it->first.ToString().c_str(),name.c_str())==0)it=h.erase(it);else ++it;}changed=true;}CefDictionaryValue::KeyList keys;set->GetKeys(keys);for(const auto& k:keys){for(auto it=h.begin();it!=h.end();){if(_stricmp(it->first.ToString().c_str(),k.ToString().c_str())==0)it=h.erase(it);else ++it;}h.insert({k,set->GetString(k)});}request->SetHeaderMap(h);changed=true;}if(block&&*block)break;}return changed;}
