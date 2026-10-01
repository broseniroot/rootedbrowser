#include "module_ext.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <iterator>
#include <memory>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <vector>

#include "desktop_services.h"
#include "module_api_v2.h"
#include "shell.h"
#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include "include/cef_cookie.h"
#include "include/cef_parser.h"
#include "include/cef_stream.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_stream_resource_handler.h"

namespace {

struct Rule {
  std::string id, module, kind;  // kind: observer, shields, popup, cookies
  CefRefPtr<CefDictionaryValue> data;
};

std::recursive_mutex mu;
std::vector<Rule> rules;
std::atomic<uint64_t> serial{0};
std::atomic<int> observers{0}, resource_observers{0}, shield_rules{0}, popup_rules{0}, cookie_watches{0};
std::map<std::string, std::map<std::string, std::string>> cookie_snapshots;  // watchId -> name|domain|path -> value
std::map<std::string, ULONGLONG> cookie_due;
bool cookie_timer = false;

const std::string& Nonce() {
  static const std::string value = [] {
    std::random_device rd;
    std::ostringstream o;
    o << std::hex << rd() << rd() << GetTickCount64();
    return o.str();
  }();
  return value;
}

std::string Json(CefRefPtr<CefDictionaryValue> d) {
  auto v = CefValue::Create(); v->SetDictionary(d); return CefWriteJSON(v, JSON_WRITER_DEFAULT).ToString();
}
std::string Json(CefRefPtr<CefListValue> l) {
  auto v = CefValue::Create(); v->SetList(l); return CefWriteJSON(v, JSON_WRITER_DEFAULT).ToString();
}
bool Fail(std::string* e, const std::string& m) { if (e) *e = m; return true; }
std::string NewId(const char* prefix) {
  std::ostringstream o; o << prefix << '-' << std::hex << GetTickCount64() << '-' << ++serial; return o.str();
}
bool Glob(const std::string& pattern, const std::string& text) {
  if (pattern.empty() || pattern == "*") return true;
  size_t p = 0, t = 0, star = std::string::npos, mark = 0;
  while (t < text.size()) {
    if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) { ++p; ++t; }
    else if (p < pattern.size() && pattern[p] == '*') { star = p++; mark = t; }
    else if (star != std::string::npos) { p = star + 1; t = ++mark; }
    else return false;
  }
  while (p < pattern.size() && pattern[p] == '*') ++p;
  return p == pattern.size();
}
std::string Lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
  return s;
}
std::string HostOf(const std::string& url) {
  CefURLParts parts;
  return CefParseURL(url, parts) ? Lower(CefString(&parts.host).ToString()) : std::string();
}
bool Http(const std::string& url) { return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0; }
int CountOwned(const std::string& module, const std::string& kind) {
  int n = 0; for (const auto& r : rules) if (r.module == module && r.kind == kind) ++n; return n;
}
void Recount() {
  int obs = 0, res = 0, sh = 0, pop = 0, ck = 0;
  for (const auto& r : rules) {
    if (r.kind == "observer") {
      ++obs;
      auto ev = r.data->GetList("events");
      for (size_t i = 0; ev && i < ev->GetSize(); ++i) if (ev->GetString(i) == "resource") { ++res; break; }
    } else if (r.kind == "shields") ++sh;
    else if (r.kind == "popup") ++pop;
    else if (r.kind == "cookies") ++ck;
  }
  observers = obs; resource_observers = res; shield_rules = sh; popup_rules = pop; cookie_watches = ck;
}
bool HasEvent(CefRefPtr<CefDictionaryValue> d, const std::string& name) {
  auto ev = d ? d->GetList("events") : nullptr;
  for (size_t i = 0; ev && i < ev->GetSize(); ++i) if (ev->GetString(i) == name) return true;
  return false;
}
CefRefPtr<CefListValue> Owned(const std::string& module, const std::string& kind, const char* key) {
  auto list = CefListValue::Create(); size_t n = 0;
  for (const auto& r : rules) if (r.module == module && r.kind == kind) {
    auto item = r.data->Copy(false); item->SetString(key, r.id); list->SetDictionary(n++, item);
  }
  return list;
}
bool RemoveOwned(const std::string& module, const std::string& kind, const std::string& id, std::string* e) {
  size_t before = rules.size();
  rules.erase(std::remove_if(rules.begin(), rules.end(), [&](const Rule& r) {
    return r.module == module && r.kind == kind && (id.empty() || r.id == id);
  }), rules.end());
  if (!id.empty() && before == rules.size()) { Fail(e, "Rule is not owned by module: " + id); return false; }
  if (kind == "cookies") {
    for (auto it = cookie_snapshots.begin(); it != cookie_snapshots.end();) {
      bool alive = false; for (const auto& r : rules) if (r.id == it->first) alive = true;
      if (!alive) { cookie_due.erase(it->first); it = cookie_snapshots.erase(it); } else ++it;
    }
  }
  Recount();
  return true;
}
std::string Add(const std::string& module, const std::string& kind, const char* prefix,
                CefRefPtr<CefDictionaryValue> data) {
  Rule r; r.id = NewId(prefix); r.module = module; r.kind = kind; r.data = data->Copy(false);
  rules.push_back(r); Recount(); return r.id;
}
void Emit(const std::string& event, CefRefPtr<CefDictionaryValue> payload, const std::string& module) {
  payload->SetString("targetModule", module);
  payload->SetString("moduleId", module);
  RootedModuleV2Emit(event, payload);
}
void Reinject() {
  CefPostTask(TID_UI, base::BindOnce([] { RootedShell::ReinjectModuleObservers(); }));
}

// ---- cookie watches -------------------------------------------------------
class CookieDiff : public CefCookieVisitor {
 public:
  CookieDiff(std::string watch, std::string module, std::string url)
      : watch_(std::move(watch)), module_(std::move(module)), url_(std::move(url)) {}
  ~CookieDiff() override {
    std::string watch = watch_, module = module_, url = url_;
    auto now = std::make_shared<std::map<std::string, std::string>>(std::move(seen_));
    CefPostTask(TID_UI, base::BindOnce([](std::string watch, std::string module, std::string url,
                                          std::shared_ptr<std::map<std::string, std::string>> now) {
      CefRefPtr<CefListValue> added = CefListValue::Create(), removed = CefListValue::Create(), changed = CefListValue::Create();
      bool first = false;
      {
        std::lock_guard<std::recursive_mutex> lock(mu);
        bool alive = false; for (const auto& r : rules) if (r.id == watch) alive = true;
        if (!alive) return;
        auto found = cookie_snapshots.find(watch);
        first = found == cookie_snapshots.end();
        auto& before = cookie_snapshots[watch];
        auto item = [](const std::string& key, const std::string& value) {
          auto d = CefDictionaryValue::Create();
          size_t a = key.find('|'), b = key.find('|', a + 1);
          d->SetString("name", key.substr(0, a));
          d->SetString("domain", key.substr(a + 1, b - a - 1));
          d->SetString("path", key.substr(b + 1));
          d->SetString("value", value);
          return d;
        };
        if (!first) {
          for (const auto& [k, v] : *now) {
            auto it = before.find(k);
            if (it == before.end()) added->SetDictionary(added->GetSize(), item(k, v));
            else if (it->second != v) { auto d = item(k, v); d->SetString("previous", it->second); changed->SetDictionary(changed->GetSize(), d); }
          }
          for (const auto& [k, v] : before) if (!now->count(k)) removed->SetDictionary(removed->GetSize(), item(k, v));
        }
        before = *now;
      }
      if (first || (added->GetSize() + removed->GetSize() + changed->GetSize()) == 0) return;
      auto p = CefDictionaryValue::Create();
      p->SetString("url", url); p->SetString("host", HostOf(url)); p->SetString("watchId", watch);
      p->SetList("added", added); p->SetList("removed", removed); p->SetList("changed", changed);
      Emit("cookies.changed", p, module);
    }, watch, module, url, now));
  }
  bool Visit(const CefCookie& cookie, int, int, bool&) override {
    if (seen_.size() < 512)
      seen_[CefString(&cookie.name).ToString() + "|" + CefString(&cookie.domain).ToString() + "|" +
            CefString(&cookie.path).ToString()] = CefString(&cookie.value).ToString();
    return true;
  }
 private:
  std::string watch_, module_, url_;
  std::map<std::string, std::string> seen_;
  IMPLEMENT_REFCOUNTING(CookieDiff);
};

void CookieTick() {
  std::vector<Rule> due;
  {
    std::lock_guard<std::recursive_mutex> lock(mu);
    if (!cookie_watches) { cookie_timer = false; return; }
    const ULONGLONG now = GetTickCount64();
    for (const auto& r : rules) if (r.kind == "cookies" && cookie_due[r.id] <= now) {
      due.push_back(r);
      cookie_due[r.id] = now + (ULONGLONG)std::max(1000, r.data->GetInt("intervalMs"));
    }
  }
  auto manager = CefCookieManager::GetGlobalManager(nullptr);
  for (const auto& r : due)
    if (manager) manager->VisitUrlCookies(r.data->GetString("url"), true,
                                          new CookieDiff(r.id, r.module, r.data->GetString("url")));
  CefPostDelayedTask(TID_UI, base::BindOnce(&CookieTick), 1000);
}
void StartCookieTimer() {
  if (cookie_timer) return;
  cookie_timer = true;
  CefPostTask(TID_UI, base::BindOnce(&CookieTick));
}

std::string ResourceType(cef_resource_type_t t) {
  switch (t) {
    case RT_MAIN_FRAME: return "document";
    case RT_SUB_FRAME: return "subdocument";
    case RT_STYLESHEET: return "stylesheet";
    case RT_SCRIPT: return "script";
    case RT_IMAGE: return "image";
    case RT_FONT_RESOURCE: return "font";
    case RT_OBJECT: return "object";
    case RT_MEDIA: return "media";
    case RT_WORKER: case RT_SHARED_WORKER: case RT_SERVICE_WORKER: return "worker";
    case RT_PREFETCH: return "prefetch";
    case RT_FAVICON: return "favicon";
    case RT_XHR: return "xhr";
    case RT_PING: return "ping";
    case RT_CSP_REPORT: return "csp";
    default: return "other";
  }
}
std::string Disposition(int d) {
  switch (d) {
    case CEF_WOD_NEW_FOREGROUND_TAB: return "foregroundTab";
    case CEF_WOD_NEW_BACKGROUND_TAB: return "backgroundTab";
    case CEF_WOD_NEW_POPUP: return "popup";
    case CEF_WOD_NEW_WINDOW: return "window";
    default: return "other";
  }
}

// Injected once per document; later registrations only swap the config.
const char kObserverJs[] = R"OBS((cfg,nonce)=>{const W=window;if(W.__rootedObsSet){W.__rootedObsSet(cfg);return}
const S={cfg:cfg||[]};const Q=W.cefQuery;
const send=(id,ev,data)=>{try{const q=typeof W.cefQuery==='function'?W.cefQuery:Q;if(typeof q==='function')q({request:JSON.stringify({cmd:'modulePageEvent',nonce,observerId:id,event:ev,data}),onSuccess:()=>{},onFailure:()=>{}})}catch(_){}};
const esc=s=>W.CSS&&CSS.escape?CSS.escape(s):String(s).replace(/[^\w-]/g,'\\$&');
const path=el=>{if(!el||el.nodeType!==1)return'';const parts=[];let n=el;for(let i=0;n&&n.nodeType===1&&i<6;i++){if(n.id){parts.unshift('#'+esc(n.id));break}let s=n.tagName.toLowerCase();s+=[...n.classList].slice(0,2).map(x=>'.'+esc(x)).join('');const p=n.parentElement;if(p){const same=[...p.children].filter(x=>x.tagName===n.tagName);if(same.length>1)s+=':nth-of-type('+(same.indexOf(n)+1)+')'}parts.unshift(s);n=p}return parts.join(' > ')};
const within=(el,sel)=>{if(!el||el.nodeType!==1)el=el&&el.parentElement;if(!el)return null;if(!sel)return el;try{return el.closest(sel)}catch(_){return null}};
const pwd=el=>String(el.type||'').toLowerCase()==='password';
const val=(el,r)=>{if(r.includeValues===false)return undefined;if(pwd(el)&&!r.includePasswords)return '•'.repeat(Math.min(32,String(el.value||'').length));if(el.isContentEditable)return String(el.innerText||'').slice(0,4000);if(el.type==='checkbox'||el.type==='radio')return !!el.checked;if(el.tagName==='SELECT'&&el.multiple)return [...el.selectedOptions].map(o=>o.value);return String(el.value??'').slice(0,4000)};
const info=el=>{const a=el.closest&&el.closest('a[href]');return{selector:path(el),tag:el.tagName.toLowerCase(),id:el.id||'',name:el.getAttribute('name')||'',type:String(el.type||''),text:String(el.innerText||el.textContent||'').trim().slice(0,200),href:a?a.href:''}};
const each=(ev,fn)=>{for(const r of S.cfg)if((r.events||[]).includes(ev))try{fn(r)}catch(_){}};
document.addEventListener('click',e=>each('click',r=>{const el=within(e.target,r.selector);if(el)send(r.id,'click',{...info(el),x:e.clientX,y:e.clientY,button:e.button,trusted:e.isTrusted})}),true);
const timers=new Map();
document.addEventListener('input',e=>each('input',r=>{const el=within(e.target,r.selector);if(!el)return;const k=r.id+'|'+path(el);clearTimeout(timers.get(k));timers.set(k,setTimeout(()=>{timers.delete(k);send(r.id,'input',{...info(el),value:val(el,r),trusted:e.isTrusted})},Math.max(100,r.throttleMs||300)))}),true);
document.addEventListener('change',e=>each('change',r=>{const el=within(e.target,r.selector);if(el)send(r.id,'change',{...info(el),value:val(el,r),trusted:e.isTrusted})}),true);
document.addEventListener('submit',e=>each('submit',r=>{const f=e.target;if(!f||f.tagName!=='FORM')return;if(r.selector&&!within(f,r.selector))return;const fields=[];for(const el of [...f.elements].slice(0,100)){if(!el.name&&!el.id)continue;fields.push({name:el.name||el.id,type:String(el.type||''),value:val(el,r)})}send(r.id,'submit',{selector:path(f),action:f.action||'',method:String(f.method||'get').toLowerCase(),fields,trusted:e.isTrusted})}),true);
const prev=new Map();
const scan=()=>{for(const r of S.cfg){if(!(r.events||[]).includes('mutation')||!r.watch)continue;let list=[];try{list=[...document.querySelectorAll(r.watch)].slice(0,50)}catch(_){continue}const texts=list.map(x=>String(x.innerText||x.textContent||'').trim().slice(0,500));const now=JSON.stringify(texts),before=prev.get(r.id);if(before===now)continue;prev.set(r.id,now);send(r.id,'mutation',{selector:r.watch,texts,previous:before===undefined?null:JSON.parse(before),initial:before===undefined})}};
let pend=0;const kick=()=>{if(pend)return;pend=setTimeout(()=>{pend=0;scan()},Math.max(100,Math.min(...S.cfg.map(r=>r.throttleMs||300),300)))};
new MutationObserver(kick).observe(document.documentElement,{subtree:true,childList:true,characterData:true,attributes:true});
Object.defineProperty(W,'__rootedObsSet',{value:c=>{S.cfg=Array.isArray(c)?c:[];kick()},configurable:false,writable:false});
kick()})OBS";

}  // namespace

bool RootedModuleExtValidResponse(CefRefPtr<CefDictionaryValue> spec, std::string* error) {
  if (!spec) return !Fail(error, "response object is required ({status, contentType, body|bodyBase64, headers})");
  if (spec->HasKey("status")) {
    const int s = spec->GetInt("status");
    if (s < 100 || s > 599) return !Fail(error, "response.status must be 100..599");
  }
  if (spec->HasKey("body") && spec->HasKey("bodyBase64")) return !Fail(error, "response: pass body or bodyBase64, not both");
  const size_t size = spec->GetString("body").ToString().size() + spec->GetString("bodyBase64").ToString().size();
  if (size > 8 * 1024 * 1024) return !Fail(error, "response body exceeds 8 MiB");
  if (spec->HasKey("bodyBase64") && !CefBase64Decode(spec->GetString("bodyBase64")))
    return !Fail(error, "response.bodyBase64 is not valid base64");
  if (spec->GetString("contentType").ToString().find_first_of("\r\n") != std::string::npos)
    return !Fail(error, "Unsafe response contentType");
  if (auto headers = spec->GetDictionary("headers")) {
    CefDictionaryValue::KeyList keys; headers->GetKeys(keys);
    if (keys.size() > 64) return !Fail(error, "At most 64 response headers");
    for (const auto& k : keys) {
      const std::string name = k.ToString(), value = headers->GetString(k).ToString();
      if (name.empty() || name.find_first_of(":\r\n ") != std::string::npos || value.find_first_of("\r\n") != std::string::npos)
        return !Fail(error, "Unsafe response header: " + name);
    }
  }
  return true;
}

CefRefPtr<CefResourceHandler> RootedModuleExtResponseHandler(CefRefPtr<CefDictionaryValue> spec) {
  if (!spec) return nullptr;
  std::string body;
  if (spec->HasKey("bodyBase64")) {
    auto bin = CefBase64Decode(spec->GetString("bodyBase64"));
    if (bin && bin->GetSize()) { body.resize(bin->GetSize()); bin->GetData(&body[0], body.size(), 0); }
  } else {
    body = spec->GetString("body").ToString();
  }
  const int status = spec->HasKey("status") ? spec->GetInt("status") : 200;
  std::string type = spec->GetString("contentType").ToString();
  if (type.empty()) type = "text/plain; charset=utf-8";
  std::string mime = type, charset;
  const size_t semi = type.find(';');
  if (semi != std::string::npos) mime = type.substr(0, semi);
  CefResponse::HeaderMap headers;
  headers.insert({"Content-Type", type});
  headers.insert({"Access-Control-Allow-Origin", "*"});
  headers.insert({"Cache-Control", "no-store"});
  if (auto extra = spec->GetDictionary("headers")) {
    CefDictionaryValue::KeyList keys; extra->GetKeys(keys);
    for (const auto& k : keys) {
      for (auto it = headers.begin(); it != headers.end();)
        it = _stricmp(it->first.ToString().c_str(), k.ToString().c_str()) == 0 ? headers.erase(it) : std::next(it);
      headers.insert({k, extra->GetString(k)});
    }
  }
  std::string text = spec->GetString("statusText").ToString();
  if (text.empty()) text = status < 400 ? "OK" : "Error";
  static char kEmpty = 0;
  auto stream = CefStreamReader::CreateForData(body.empty() ? &kEmpty : &body[0], body.size());
  return new CefStreamResourceHandler(status, text, mime, headers, stream);
}

bool RootedModuleExtRpc(const std::string& m, const std::string& method,
                        CefRefPtr<CefDictionaryValue> p, std::string* r, std::string* e) {
  if (!p) p = CefDictionaryValue::Create();
  if (r) *r = "{}";
  std::lock_guard<std::recursive_mutex> lock(mu);
  auto out = CefDictionaryValue::Create();
  if (method == "page.observe") {
    static const char* const kEvents[] = {"click", "input", "change", "submit", "resource", "mutation"};
    auto events = p->GetList("events");
    if (!events || !events->GetSize()) return Fail(e, "page.observe: 'events' must list at least one of click, input, change, submit, resource, mutation");
    auto clean = CefListValue::Create();
    for (size_t i = 0; i < events->GetSize(); ++i) {
      const std::string ev = events->GetString(i);
      bool ok = false; for (const char* k : kEvents) if (ev == k) ok = true;
      if (!ok) return Fail(e, "page.observe: unknown event '" + ev + "'. Allowed: click, input, change, submit, resource, mutation");
      clean->SetString(clean->GetSize(), ev);
    }
    for (const char* key : {"selector", "watch"}) {
      const std::string sel = p->GetString(key);
      if (sel.size() > 512 || sel.find_first_of("{}<>\r\n") != std::string::npos) return Fail(e, std::string("page.observe: unsafe ") + key);
    }
    bool mutation = false; for (size_t i = 0; i < clean->GetSize(); ++i) if (clean->GetString(i) == "mutation") mutation = true;
    if (mutation && p->GetString("watch").empty()) return Fail(e, "page.observe: event 'mutation' needs 'watch' — a CSS selector such as '.price'");
    if (CountOwned(m, "observer") >= 32) return Fail(e, "At most 32 observers per module");
    auto d = CefDictionaryValue::Create();
    d->SetString("match", p->HasKey("match") ? p->GetString("match") : CefString("*"));
    d->SetList("events", clean);
    for (const char* key : {"selector", "watch", "resourceMatch"}) if (p->HasKey(key)) d->SetString(key, p->GetString(key));
    if (auto types = p->GetList("resourceTypes")) d->SetList("resourceTypes", types->Copy());
    d->SetBool("includeValues", !p->HasKey("includeValues") || p->GetBool("includeValues"));
    d->SetBool("includePasswords", p->HasKey("includePasswords") && p->GetBool("includePasswords"));
    d->SetInt("throttleMs", p->HasKey("throttleMs") ? std::max(100, std::min(60000, p->GetInt("throttleMs"))) : 300);
    const std::string id = Add(m, "observer", "obs", d);
    Reinject();
    out->SetString("observerId", id); out->SetList("events", clean->Copy());
    if (r) *r = Json(out);
    return true;
  }
  if (method == "page.unobserve") { if (RemoveOwned(m, "observer", p->GetString("observerId"), e)) Reinject(); return true; }
  if (method == "page.observers") { out->SetList("observers", Owned(m, "observer", "observerId")); if (r) *r = Json(out); return true; }

  if (method == "shields.override") {
    const std::string decision = p->GetString("decision"), when = p->HasKey("when") ? p->GetString("when").ToString() : "blocked";
    if (decision != "allow" && decision != "block" && decision != "respond") return Fail(e, "shields.override: decision must be allow, block or respond");
    if (when != "blocked" && when != "always") return Fail(e, "shields.override: when must be blocked or always");
    if (decision == "allow" && when == "always") return Fail(e, "shields.override: allow only makes sense with when:'blocked'");
    if (decision == "block" && when == "blocked") return Fail(e, "shields.override: block with when:'blocked' changes nothing; use when:'always'");
    const std::string match = p->GetString("match");
    if (match.empty() || match.size() > 2048) return Fail(e, "shields.override: 'match' URL glob is required (≤2048 chars)");
    if (decision == "respond" && !RootedModuleExtValidResponse(p->GetDictionary("response"), e)) return true;
    if (CountOwned(m, "shields") >= 256) return Fail(e, "At most 256 blocker overrides per module");
    auto d = p->Copy(false); d->SetString("when", when);
    if (!d->HasKey("category")) d->SetString("category", "any");
    out->SetString("overrideId", Add(m, "shields", "shd", d));
    if (r) *r = Json(out);
    return true;
  }
  if (method == "shields.overrides") { out->SetList("overrides", Owned(m, "shields", "overrideId")); if (r) *r = Json(out); return true; }
  if (method == "shields.clearOverride") { RemoveOwned(m, "shields", p->GetString("overrideId"), e); return true; }

  if (method == "popups.intercept") {
    const std::string action = p->HasKey("action") ? p->GetString("action").ToString() : "allow";
    static const char* const kActions[] = {"allow", "block", "tab", "background", "current", "redirect"};
    bool ok = false; for (const char* a : kActions) if (action == a) ok = true;
    if (!ok) return Fail(e, "popups.intercept: action must be allow, block, tab, background, current or redirect");
    if (action == "redirect" && !Http(p->GetString("redirectUrl"))) return Fail(e, "popups.intercept: redirect needs an http(s) redirectUrl");
    if (CountOwned(m, "popup") >= 64) return Fail(e, "At most 64 popup interceptors per module");
    auto d = p->Copy(false); d->SetString("action", action);
    if (!d->HasKey("match")) d->SetString("match", "*");
    out->SetString("interceptId", Add(m, "popup", "pop", d));
    if (r) *r = Json(out);
    return true;
  }
  if (method == "popups.list") { out->SetList("interceptors", Owned(m, "popup", "interceptId")); if (r) *r = Json(out); return true; }
  if (method == "popups.unintercept") { RemoveOwned(m, "popup", p->GetString("interceptId"), e); return true; }

  if (method == "cookies.watch") {
    const std::string url = p->GetString("url");
    if (!Http(url)) return Fail(e, "cookies.watch: url must be http(s)");
    if (CountOwned(m, "cookies") >= 16) return Fail(e, "At most 16 cookie watches per module");
    auto d = CefDictionaryValue::Create(); d->SetString("url", url);
    d->SetInt("intervalMs", p->HasKey("intervalMs") ? std::max(1000, std::min(3600000, p->GetInt("intervalMs"))) : 5000);
    const std::string id = Add(m, "cookies", "ck", d);
    cookie_due[id] = 0;
    StartCookieTimer();
    out->SetString("watchId", id);
    if (r) *r = Json(out);
    return true;
  }
  if (method == "cookies.unwatch") { RemoveOwned(m, "cookies", p->GetString("watchId"), e); return true; }

  if (method == "notify.remote") {
    const std::string text = p->GetString("text"), title = p->GetString("title");
    if (text.empty() || text.size() > 4000 || title.size() > 200) return Fail(e, "notify.remote: text is required (≤4000), title ≤200");
    RootedNotifyBackground(title.empty() ? std::string("ROOTED · ") + m : title, text);
    out->SetBool("queued", true);
    if (r) *r = Json(out);
    return true;
  }
  return false;
}

void RootedModuleExtRemove(const std::string& m) {
  bool had_observers = false;
  {
    std::lock_guard<std::recursive_mutex> lock(mu);
    for (const auto& x : rules) if ((m.empty() || x.module == m) && x.kind == "observer") had_observers = true;
    rules.erase(std::remove_if(rules.begin(), rules.end(), [&](const Rule& x) { return m.empty() || x.module == m; }), rules.end());
    for (auto it = cookie_snapshots.begin(); it != cookie_snapshots.end();) {
      bool alive = false; for (const auto& x : rules) if (x.id == it->first) alive = true;
      if (!alive) { cookie_due.erase(it->first); it = cookie_snapshots.erase(it); } else ++it;
    }
    Recount();
  }
  if (had_observers) Reinject();
}

int RootedModuleExtShieldsDecision(const std::string& url, const std::string& page_host,
                                   const std::string& category, bool blocked_phase,
                                   CefRefPtr<CefDictionaryValue>* response) {
  if (!shield_rules) return kShieldsNone;
  std::string module, decision;
  CefRefPtr<CefDictionaryValue> spec;
  {
    std::lock_guard<std::recursive_mutex> lock(mu);
    for (const auto& x : rules) {
      if (x.kind != "shields") continue;
      const std::string when = x.data->GetString("when");
      if ((when == "blocked") != blocked_phase) continue;
      const std::string cat = x.data->GetString("category");
      if (blocked_phase && cat != "any" && !cat.empty() && cat != category) continue;
      if (!Glob(x.data->GetString("match"), url)) continue;
      const std::string host = Lower(x.data->GetString("host"));
      if (!host.empty() && !Glob(host, page_host)) continue;
      module = x.module; decision = x.data->GetString("decision");
      if (decision == "respond") spec = x.data->GetDictionary("response");
      break;
    }
  }
  if (decision.empty()) return kShieldsNone;
  auto p = CefDictionaryValue::Create();
  p->SetString("url", url); p->SetString("host", page_host); p->SetString("decision", decision);
  p->SetString("category", category.empty() ? "none" : category);
  Emit("shields.overridden", p, module);
  if (decision == "respond") { if (response) *response = spec ? spec->Copy(false) : CefDictionaryValue::Create(); return kShieldsRespond; }
  return decision == "allow" ? kShieldsAllow : kShieldsBlock;
}

std::string RootedModuleExtPopupDecision(int64_t opener_tab, const std::string& opener_url,
                                         std::string* url, int disposition, bool user_gesture) {
  if (!popup_rules || !url) return "";
  struct Hit { std::string module, id, action; };
  std::vector<Hit> hits;
  std::string decided, routed = *url;
  {
    std::lock_guard<std::recursive_mutex> lock(mu);
    for (const auto& x : rules) {
      if (x.kind != "popup") continue;
      if (!Glob(x.data->GetString("match"), *url)) continue;
      const std::string opener = x.data->GetString("opener");
      if (!opener.empty() && !Glob(opener, opener_url)) continue;
      if (x.data->GetBool("userGestureOnly") && !user_gesture) continue;
      std::string action = x.data->GetString("action");
      hits.push_back({x.module, x.id, action});
      if (decided.empty() && action != "allow") {
        decided = action;
        if (action == "redirect") { routed = x.data->GetString("redirectUrl"); decided = "tab"; }
      }
    }
  }
  for (const auto& h : hits) {
    auto p = CefDictionaryValue::Create();
    p->SetInt("openerTabId", (int)opener_tab); p->SetString("openerUrl", opener_url);
    p->SetString("url", *url); p->SetString("host", HostOf(*url));
    p->SetString("disposition", Disposition(disposition)); p->SetBool("userGesture", user_gesture);
    p->SetString("interceptId", h.id); p->SetString("action", decided.empty() ? "allow" : decided);
    if (routed != *url) p->SetString("routedUrl", routed);
    Emit("popup.opened", p, h.module);
  }
  *url = routed;
  return decided;
}

void RootedModuleExtInjectObservers(CefRefPtr<CefFrame> frame) {
  if (!frame || !frame->IsMain() || !observers) return;
  const std::string url = frame->GetURL().ToString();
  if (!Http(url)) return;
  auto cfg = CefListValue::Create();
  {
    std::lock_guard<std::recursive_mutex> lock(mu);
    for (const auto& x : rules) {
      if (x.kind != "observer" || !Glob(x.data->GetString("match"), url)) continue;
      auto events = CefListValue::Create();
      auto all = x.data->GetList("events");
      for (size_t i = 0; all && i < all->GetSize(); ++i)
        if (all->GetString(i) != "resource") events->SetString(events->GetSize(), all->GetString(i));
      if (!events->GetSize()) continue;
      auto d = CefDictionaryValue::Create();
      d->SetString("id", x.id); d->SetList("events", events);
      for (const char* key : {"selector", "watch"}) if (x.data->HasKey(key)) d->SetString(key, x.data->GetString(key));
      d->SetBool("includeValues", x.data->GetBool("includeValues"));
      d->SetBool("includePasswords", x.data->GetBool("includePasswords"));
      d->SetInt("throttleMs", x.data->GetInt("throttleMs"));
      cfg->SetDictionary(cfg->GetSize(), d);
    }
  }
  auto nonce = CefValue::Create(); nonce->SetString(Nonce());
  frame->ExecuteJavaScript(std::string("(") + kObserverJs + ")(" + Json(cfg) + "," +
                               CefWriteJSON(nonce, JSON_WRITER_DEFAULT).ToString() + ");",
                           url, 0);
}

bool RootedModuleExtPageEvent(RootedShell* shell, CefRefPtr<CefBrowser> browser,
                              CefRefPtr<CefDictionaryValue> request,
                              CefRefPtr<CefMessageRouterBrowserSide::Callback> callback) {
  if (request->GetString("nonce").ToString() != Nonce()) { callback->Failure(-3, "forbidden"); return true; }
  const std::string id = request->GetString("observerId"), event = request->GetString("event");
  auto data = request->GetDictionary("data");
  if (!data || Json(data).size() > 64 * 1024) { callback->Failure(-2, "invalid page event"); return true; }
  const std::string url = browser && browser->GetMainFrame() ? browser->GetMainFrame()->GetURL().ToString() : "";
  std::string module;
  {
    std::lock_guard<std::recursive_mutex> lock(mu);
    for (const auto& x : rules)
      if (x.kind == "observer" && x.id == id && event != "resource" && HasEvent(x.data, event) &&
          Glob(x.data->GetString("match"), url))
        module = x.module;
  }
  if (module.empty()) { callback->Failure(-2, "observer not active"); return true; }
  auto p = data->Copy(false);
  p->SetInt("tabId", shell ? shell->TabIdForBrowser(browser) : 0);
  p->SetString("url", url); p->SetString("host", HostOf(url)); p->SetString("observerId", id);
  Emit("page." + event, p, module);
  callback->Success("{}");
  return true;
}

bool RootedModuleExtWantsResources() { return resource_observers > 0; }

void RootedModuleExtResource(int64_t tab_id, const std::string& document_url,
                             CefRefPtr<CefRequest> request, CefRefPtr<CefResponse> response,
                             int status, int64_t bytes) {
  if (!request || !resource_observers) return;
  const std::string url = request->GetURL().ToString();
  const std::string type = ResourceType(request->GetResourceType());
  std::vector<std::pair<std::string, std::string>> targets;  // module, observer
  {
    std::lock_guard<std::recursive_mutex> lock(mu);
    for (const auto& x : rules) {
      if (x.kind != "observer" || !HasEvent(x.data, "resource")) continue;
      if (!Glob(x.data->GetString("match"), document_url.empty() ? url : document_url)) continue;
      if (x.data->HasKey("resourceMatch") && !Glob(x.data->GetString("resourceMatch"), url)) continue;
      if (auto types = x.data->GetList("resourceTypes")) {
        bool ok = !types->GetSize();
        for (size_t i = 0; i < types->GetSize(); ++i) if (types->GetString(i) == type) ok = true;
        if (!ok) continue;
      }
      targets.push_back({x.module, x.id});
    }
  }
  for (const auto& [module, observer] : targets) {
    auto p = CefDictionaryValue::Create();
    p->SetInt("tabId", (int)tab_id); p->SetString("url", url); p->SetString("host", HostOf(url));
    p->SetString("documentUrl", document_url); p->SetString("type", type);
    p->SetString("method", request->GetMethod());
    p->SetInt("status", response ? response->GetStatus() : 0);
    p->SetString("mimeType", response ? response->GetMimeType() : CefString());
    p->SetDouble("bytes", (double)bytes); p->SetInt("loadStatus", status);
    p->SetString("observerId", observer);
    Emit("page.resource", p, module);
  }
}
