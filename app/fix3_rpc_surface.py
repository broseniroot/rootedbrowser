#!/usr/bin/env python3
# r8945 patch 3: module RPC surface
#  - ui.mount / ui.update / ui.unmount(-All): concrete parameter errors with
#    argument name + allowed values, live application, real result payloads
#  - ui.pages / ui.snapshot: read-only view of the internal pages
#  - system.watch / system.unwatch: real subscriptions (system.changed)
#  - ai.model.list, browser.window.getState, browser.window.setTitle,
#    browser.chrome.getConfig: real data instead of placeholders
import glob, os, sys

P = 'src/module_api_v2.cc'
s = open(P, encoding='utf-8').read()

pages = sorted({os.path.basename(f)[:-5] for f in glob.glob('ui/*.html')})
for extra in ('newtab', 'index', 'menu', 'ai', 'settings', 'design', 'modules'):
    if extra not in pages:
        pages.append(extra)
pages = sorted(set(pages))
assert 'newtab' in pages and len(pages) > 5, pages
pages_cpp = ','.join('"%s"' % p for p in pages)

# ------------------------------------------------------------- 1. includes
old = '#include "shell.h"\n#include "storage.h"'
assert s.count(old) == 1, 'anchor: includes'
s = s.replace(old, '#include "shell.h"\n#include "ai.h"\n#include "design.h"\n#include "storage.h"')

# ------------------------------------------------------- 2. helper toolbox
anchor = ('std::string page(const std::string&u){auto p=u.find(\'/\',9);std::string x=p==std::string::npos?"":u.substr(p+1);'
          'if(x.rfind("app/",0)==0)x=x.substr(4);auto q=x.find_first_of(".?#");if(q!=std::string::npos)x.resize(q);return x;}')
assert s.count(anchor) == 1, 'anchor: page() helper'
helpers = anchor + '\n' + (
    '// Mount targets are a closed set so a typo answers with the allowed list\n'
    'const char* const kMountPages[]={%s};\n'
    'const char* const kMountSlots[]={"top","main","bottom","sidebar","widget"};\n'
    'std::map<std::string,std::string> snaps;\n'
    'std::map<std::string,std::set<std::string>> watches;std::map<std::string,std::string> watchLast;\n'
    'std::string joinNames(const char* const* a,size_t n){std::string out;for(size_t i=0;i<n;++i){if(i)out+=", ";out+=a[i];}return out;}\n'
    'std::string mountPagesText(){return joinNames(kMountPages,sizeof(kMountPages)/sizeof(kMountPages[0]));}\n'
    'std::string mountSlotsText(){return joinNames(kMountSlots,sizeof(kMountSlots)/sizeof(kMountSlots[0]));}\n'
    'bool validMountPage(const std::string&v){for(const char* x:kMountPages)if(v==x)return true;return false;}\n'
    'bool validMountSlot(const std::string&v){for(const char* x:kMountSlots)if(v==x)return true;return false;}\n'
    'bool knownSystemVar(const std::string&n){return systemValue(n).find("\\"value\\"")!=std::string::npos;}'
) % pages_cpp
s = s.replace(anchor, helpers)

# --------------------------------------------- 3. exported snapshot/watch API
rpc_head = 'bool RootedModuleV2Rpc(const std::string&m,const std::string&method,CefRefPtr<CefDictionaryValue>p,std::string*r,std::string*e){'
assert s.count(rpc_head) == 1, 'anchor: rpc head'
exports = (
    '// Read-only DOM outline pushed by each internal page (see common.js).\n'
    'void RootedModuleV2StoreSnapshot(const std::string&pg,const std::string&snapshot){if(pg.empty()||snapshot.size()>256*1024)return;'
    'std::lock_guard<std::recursive_mutex>l(mu);snaps[pg]=snapshot;}\n'
    '// system.watch subscriptions: emit system.changed when a watched value moves.\n'
    'void RootedModuleV2SystemChanged(){std::vector<std::pair<std::string,std::string>> changed;'
    '{std::lock_guard<std::recursive_mutex>l(mu);std::set<std::string> names;'
    'for(const auto&w:watches)for(const auto&n:w.second)names.insert(n);'
    'for(const auto&n:names){std::string v=systemValue(n);auto it=watchLast.find(n);'
    'if(it==watchLast.end()||it->second!=v){watchLast[n]=v;changed.push_back({n,v});}}}'
    'for(const auto&c:changed){auto d=CefDictionaryValue::Create();d->SetString("name",c.first);'
    'auto v=obj(c.second);if(v&&v->HasKey("value"))d->SetValue("value",v->GetValue("value"));'
    'RootedModuleV2Emit("system.changed",d);}}\n'
)
s = s.replace(rpc_head, exports + rpc_head)

# ------------------------------------------------------------- 4. ui.mount
old_mount = ' if(method=="ui.mount"||method=="newtab.registerWidget"){std::string html=p->GetString("html"),css=p->GetString("css"),js=p->GetString("js"),pg=method=="newtab.registerWidget"?"newtab":p->GetString("page").ToString(),slot=p->GetString("slot");if(slot.empty())slot="bottom";std::string low=html+css;if(html.size()+css.size()+js.size()>256*1024||low.find("<script src")!=std::string::npos||low.find("http://")!=std::string::npos||low.find("https://")!=std::string::npos)return fail(e,"Unsafe or oversized mount payload");std::string i;auto d=p->Copy(false);d->SetString("page",pg);d->SetString("slot",slot);add(m,"ui_mount",pg+":"+slot,d,&i);auto o=CefDictionaryValue::Create();o->SetString("mountId",i);if(r)*r=json(o);return true;}'
assert s.count(old_mount) == 1, 'anchor: ui.mount'
new_mount = (' if(method=="ui.mount"||method=="newtab.registerWidget"){std::string html=p->GetString("html"),css=p->GetString("css"),js=p->GetString("js"),'
  'pg=method=="newtab.registerWidget"?"newtab":p->GetString("page").ToString(),slot=p->GetString("slot");if(slot.empty())slot="bottom";'
  'if(pg.empty())return fail(e,"ui.mount: parameter \'page\' is required. Allowed values: "+mountPagesText());'
  'if(!validMountPage(pg))return fail(e,"ui.mount: parameter \'page\' got unknown value \'"+pg+"\'. Allowed values: "+mountPagesText());'
  'if(!validMountSlot(slot))return fail(e,"ui.mount: parameter \'slot\' got unknown value \'"+slot+"\'. Allowed values: "+mountSlotsText());'
  'if(html.empty()&&css.empty()&&js.empty())return fail(e,"ui.mount: pass at least one of \'html\', \'css\' or \'js\'");'
  'size_t bytes=html.size()+css.size()+js.size();'
  'if(bytes>256*1024)return fail(e,"ui.mount: payload is "+std::to_string(bytes)+" bytes, the limit for \'html\'+\'css\'+\'js\' is 262144");'
  'std::string low=html+css;'
  'if(low.find("<script src")!=std::string::npos)return fail(e,"ui.mount: external <script src> is not allowed in \'html\'; put the code in the \'js\' parameter");'
  'if(low.find("http://")!=std::string::npos||low.find("https://")!=std::string::npos)return fail(e,"ui.mount: remote URLs are not allowed in \'html\'/\'css\'; inline the asset or use a data: URI");'
  'std::string i;auto d=p->Copy(false);d->SetString("page",pg);d->SetString("slot",slot);add(m,"ui_mount",pg+":"+slot,d,&i);designChanged();'
  'auto o=CefDictionaryValue::Create();o->SetString("mountId",i);o->SetString("page",pg);o->SetString("slot",slot);o->SetBool("live",true);'
  'o->SetBool("scriptExecuted",!js.empty());if(r)*r=json(o);return true;}')
s = s.replace(old_mount, new_mount)

# ------------------------------------------------------------ 5. ui.update
old_update = ' if(method=="ui.update"){auto*x=own(m,p->GetString("mountId"));if(!x||x->type!="ui_mount")return fail(e,"Unknown mountId");for(const char*k:{"html","css","js"})if(p->HasKey(k))x->data->SetString(k,p->GetString(k));return true;}'
assert s.count(old_update) == 1, 'anchor: ui.update'
new_update = (' if(method=="ui.update"){std::string mid=p->GetString("mountId");'
  'if(mid.empty())return fail(e,"ui.update: parameter \'mountId\' is required (the value returned by ui.mount); registry.own({}) lists your mounts");'
  'auto*x=own(m,mid);if(!x||x->type!="ui_mount")return fail(e,"ui.update: unknown mountId \'"+mid+"\'; registry.own({}) lists the mounts owned by this module");'
  'bool touched=false;for(const char*k:{"html","css","js"})if(p->HasKey(k)){x->data->SetString(k,p->GetString(k));touched=true;}'
  'if(p->HasKey("slot")){std::string slot=p->GetString("slot");'
  'if(!validMountSlot(slot))return fail(e,"ui.update: parameter \'slot\' got unknown value \'"+slot+"\'. Allowed values: "+mountSlotsText());'
  'x->data->SetString("slot",slot);x->target=x->data->GetString("page").ToString()+":"+slot;touched=true;}'
  'if(!touched)return fail(e,"ui.update: nothing to update; pass \'html\', \'css\', \'js\' or \'slot\'");designChanged();'
  'auto o=CefDictionaryValue::Create();o->SetString("mountId",mid);o->SetBool("live",true);if(r)*r=json(o);return true;}')
s = s.replace(old_update, new_update)

# ----------------------------------------------------------- 6. ui.unmount
old_unmount = ' if(method=="ui.unmount"||method=="ui.unmountAll"){std::string i=p->GetString("mountId");entries.erase(std::remove_if(entries.begin(),entries.end(),[&](const Entry&x){return x.module==m&&x.type=="ui_mount"&&(method=="ui.unmountAll"||x.id==i);}),entries.end());return true;}'
assert s.count(old_unmount) == 1, 'anchor: ui.unmount'
new_unmount = (' if(method=="ui.unmount"||method=="ui.unmountAll"){std::string i=p->GetString("mountId");'
  'if(method=="ui.unmount"&&i.empty())return fail(e,"ui.unmount: parameter \'mountId\' is required; call ui.unmountAll({}) to remove every mount of this module");'
  'size_t before=entries.size();'
  'entries.erase(std::remove_if(entries.begin(),entries.end(),[&](const Entry&x){return x.module==m&&x.type=="ui_mount"&&(method=="ui.unmountAll"||x.id==i);}),entries.end());'
  'size_t removed=before-entries.size();'
  'if(method=="ui.unmount"&&removed==0)return fail(e,"ui.unmount: unknown mountId \'"+i+"\'; registry.own({}) lists the mounts owned by this module");'
  'designChanged();auto o=CefDictionaryValue::Create();o->SetInt("removed",(int)removed);o->SetBool("live",true);if(r)*r=json(o);return true;}\n'
  ' if(method=="ui.pages"){auto a=CefListValue::Create();size_t n=0;{for(const char* q:kMountPages){auto d=CefDictionaryValue::Create();d->SetString("page",q);'
  'd->SetString("url",std::string("rooted://app/")+q+".html");d->SetBool("hasSnapshot",snaps.count(q)>0);'
  'size_t mounted=0;for(const auto&x:entries)if(x.type=="ui_mount"&&x.target.rfind(std::string(q)+":",0)==0)++mounted;'
  'd->SetInt("mounts",(int)mounted);a->SetDictionary(n++,d);}}'
  'auto slots=CefListValue::Create();size_t sn=0;for(const char* q:kMountSlots)slots->SetString(sn++,q);'
  'auto o=CefDictionaryValue::Create();o->SetList("pages",a);o->SetList("slots",slots);if(r)*r=json(o);return true;}\n'
  ' if(method=="ui.snapshot"){std::string pg=p->GetString("page");'
  'if(pg.empty())return fail(e,"ui.snapshot: parameter \'page\' is required. Allowed values: "+mountPagesText());'
  'if(!validMountPage(pg))return fail(e,"ui.snapshot: parameter \'page\' got unknown value \'"+pg+"\'. Allowed values: "+mountPagesText());'
  'auto it=snaps.find(pg);'
  'if(it==snaps.end())return fail(e,"ui.snapshot: no snapshot captured for page \'"+pg+"\' yet; open that page once (ui.pages({}) reports hasSnapshot)");'
  'if(r)*r=it->second;return true;}')
s = s.replace(old_unmount, new_unmount)

# -------------------------------------------------------- 7. system.watch
old_watch = ' if(method=="system.watch"||method=="system.unwatch")return fail(e,"System watch subscriptions are not implemented in this build");'
assert s.count(old_watch) == 1, 'anchor: system.watch'
new_watch = (' if(method=="system.watch"||method=="system.unwatch"){std::vector<std::string> want;auto names=p->GetList("names");'
  'if(names)for(size_t i=0;i<names->GetSize();++i)want.push_back(names->GetString(i));else if(p->HasKey("name"))want.push_back(p->GetString("name"));'
  'if(want.empty())return fail(e,method+": pass parameter \'name\' (string) or \'names\' (array of strings); system.list({}) returns every readable variable");'
  'for(const auto&n:want)if(!knownSystemVar(n))return fail(e,method+": unknown system variable \'"+n+"\'; system.list({}) returns every readable variable");'
  'auto&set=watches[m];for(const auto&n:want){if(method=="system.watch"){set.insert(n);watchLast[n]=systemValue(n);}else set.erase(n);}'
  'auto a=CefListValue::Create();size_t n2=0;for(const auto&x:set)a->SetString(n2++,x);'
  'auto o=CefDictionaryValue::Create();o->SetList("watching",a);o->SetString("event","system.changed");if(r)*r=json(o);return true;}')
s = s.replace(old_watch, new_watch)

# ------------------------------------------------------- 8. ai.model.list
old_models = ' if(method=="ai.model.list"){auto d=CefDictionaryValue::Create();d->SetList("models",CefListValue::Create());if(r)*r=json(d);return true;}'
assert s.count(old_models) == 1, 'anchor: ai.model.list'
new_models = ' if(method=="ai.model.list"){if(r)*r=RootedAiModelsJson();return true;}'
s = s.replace(old_models, new_models)

# ------------------------------------------------------------ 9. getConfig
old_get = ' if(method=="browser.chrome.getConfig"){auto d=CefDictionaryValue::Create();d->SetString("windowControls","right");d->SetString("tabsPosition","top");d->SetString("omniboxWidth","normal");if(r)*r=json(d);return true;}'
assert s.count(old_get) == 1, 'anchor: getConfig'
new_get = (' if(method=="browser.chrome.getConfig"){auto design=obj(RootedDesignJson());auto layout=design?design->GetDictionary("layout"):nullptr;'
  'auto d=CefDictionaryValue::Create();'
  'd->SetString("windowControls",layout&&layout->HasKey("windowControls")?layout->GetString("windowControls"):CefString("right"));'
  'd->SetString("tabsPosition",layout&&layout->HasKey("tabsPosition")?layout->GetString("tabsPosition"):CefString("top"));'
  'd->SetString("omniboxWidth",layout&&layout->HasKey("omniboxWidth")?layout->GetString("omniboxWidth"):CefString("normal"));'
  'd->SetString("source","design.layout");if(r)*r=json(d);return true;}')
s = s.replace(old_get, new_get)

# --------------------------------------------- 10. setConfig / setTitle split
old_set = ' if(method=="browser.chrome.setConfig"||method=="browser.window.setTitle"){std::string i;add(m,method=="browser.chrome.setConfig"?"chrome":"title",method,p,&i);auto d=CefDictionaryValue::Create();d->SetString("overrideId",i);if(r)*r=json(d);return true;}'
assert s.count(old_set) == 1, 'anchor: setConfig/setTitle'
new_set = (' if(method=="browser.window.setTitle"){std::string t=p->GetString("title");'
  'if(t.empty())return fail(e,"browser.window.setTitle: parameter \'title\' is required (1-200 characters)");'
  'if(t.size()>200)return fail(e,"browser.window.setTitle: parameter \'title\' is "+std::to_string(t.size())+" characters, the limit is 200");'
  'auto*sh=RootedShell::Primary();if(!sh||!sh->NativeWindow())return fail(e,"browser.window.setTitle: no browser window is open");'
  'std::string i;add(m,"title",method,p,&i);SetWindowTextW(sh->NativeWindow(),CefString(t).ToWString().c_str());'
  'auto d=CefDictionaryValue::Create();d->SetString("overrideId",i);d->SetString("title",t);d->SetBool("applied",true);if(r)*r=json(d);return true;}\n'
  ' if(method=="browser.chrome.setConfig"){static const char* const kControls[]={"left","right"};static const char* const kTabs[]={"top","left","right"};'
  'static const char* const kWidths[]={"normal","wide","full"};bool any=false;auto patch=CefDictionaryValue::Create();'
  'if(p->HasKey("windowControls")){std::string v=p->GetString("windowControls");bool ok=false;for(const char* x:kControls)if(v==x)ok=true;'
  'if(!ok)return fail(e,"browser.chrome.setConfig: parameter \'windowControls\' got \'"+v+"\'. Allowed values: "+joinNames(kControls,2));patch->SetString("windowControls",v);any=true;}'
  'if(p->HasKey("tabsPosition")){std::string v=p->GetString("tabsPosition");bool ok=false;for(const char* x:kTabs)if(v==x)ok=true;'
  'if(!ok)return fail(e,"browser.chrome.setConfig: parameter \'tabsPosition\' got \'"+v+"\'. Allowed values: "+joinNames(kTabs,3));patch->SetString("tabsPosition",v);any=true;}'
  'if(p->HasKey("omniboxWidth")){std::string v=p->GetString("omniboxWidth");bool ok=false;for(const char* x:kWidths)if(v==x)ok=true;'
  'if(!ok)return fail(e,"browser.chrome.setConfig: parameter \'omniboxWidth\' got \'"+v+"\'. Allowed values: "+joinNames(kWidths,3));patch->SetString("omniboxWidth",v);any=true;}'
  'if(!any)return fail(e,"browser.chrome.setConfig: pass at least one of \'windowControls\', \'tabsPosition\' or \'omniboxWidth\'");'
  'std::string i;add(m,"chrome",method,p,&i);std::string applyError;'
  'bool applied=RootedModuleV2ApplyChromeConfig(patch,&applyError);'
  'auto d=CefDictionaryValue::Create();d->SetString("overrideId",i);d->SetBool("applied",applied);'
  'if(!applied&&!applyError.empty())d->SetString("warning",applyError);if(r)*r=json(d);return true;}')
s = s.replace(old_set, new_set)

# ----------------------------------------------------------- 11. getState
old_state = ' if(method=="browser.window.getState"){auto d=CefDictionaryValue::Create();d->SetString("state","normal");if(r)*r=json(d);return true;}'
assert s.count(old_state) == 1, 'anchor: getState'
new_state = (' if(method=="browser.window.getState"){auto*sh=RootedShell::Primary();std::string st="normal";bool focused=false;int w=0,h=0;'
  'if(sh){HWND hw=sh->NativeWindow();if(hw){if(IsIconic(hw))st="minimized";else if(sh->IsFullscreen())st="fullscreen";else if(IsZoomed(hw))st="maximized";'
  'focused=(GetForegroundWindow()==hw);RECT rc{};if(GetWindowRect(hw,&rc)){w=(int)(rc.right-rc.left);h=(int)(rc.bottom-rc.top);}}}'
  'auto d=CefDictionaryValue::Create();d->SetString("state",st);d->SetBool("focused",focused);d->SetInt("width",w);d->SetInt("height",h);'
  'if(r)*r=json(d);return true;}')
s = s.replace(old_state, new_state)

open(P, 'w', encoding='utf-8').write(s)
print('patched', P)
print('mount pages:', len(pages))
