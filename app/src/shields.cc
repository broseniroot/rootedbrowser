#include "shields.h"
#include "shell.h"
#include "automation.h"
#include "modules.h"
#include "module_api_v2.h"
#include "module_ext.h"

#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <sstream>
#include <string>

#include "filter/filter_engine.h"
#include "filter/filter_lists.h"
#include "filter/shields_state.h"
#include "storage.h"

#include "include/base/cef_logging.h"
#include "include/base/cef_bind.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_helpers.h"

namespace fs = std::filesystem;
using rooted::filter::Category;
using rooted::filter::Counters;
using rooted::filter::FilterEngine;
using rooted::filter::MatchResult;
using rooted::filter::ParseStats;
using rooted::filter::ShieldsState;
using rooted::filter::Toggles;

namespace {

// One lock for the engine + settings: shared while matching on the IO thread,
// exclusive while counting, editing settings or reloading lists.
std::shared_mutex g_lock;
bool g_ready = false;
std::string g_lists_json = "null";
// Hosts we upgraded to https during this session, and hosts where that failed
// (so the fallback is sticky until restart).
std::set<std::string> g_upgraded;
std::set<std::string> g_no_upgrade;

FilterEngine& Engine() {
  static FilterEngine engine;
  return engine;
}

ShieldsState& State() {
  static ShieldsState state;
  return state;
}

fs::path FiltersDir() {
  const std::wstring dir = RootedStorage::DataDir();
  if (dir.empty()) return fs::path();
  return fs::path(dir) / L"filters";
}

std::string ReadTextFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::string();
  std::ostringstream buffer;
  buffer << in.rdbuf();
  std::string text = buffer.str();
  if (text.rfind("\xEF\xBB\xBF", 0) == 0) text.erase(0, 3);
  return text;
}

// Percent-encoding so arbitrary CSS can ride inside a JS string literal.
std::string PercentEncode(const std::string& text) {
  static const char* const kHex = "0123456789ABCDEF";
  std::string out;
  out.reserve(text.size() * 2);
  for (const unsigned char c : text) {
    const bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                      c == '.' || c == '~';
    if (safe) {
      out += static_cast<char>(c);
    } else {
      out += '%';
      out += kHex[c >> 4];
      out += kHex[c & 0xF];
    }
  }
  return out;
}

rooted::filter::ResourceType MapType(const std::string& url,
                                     CefRequest::ResourceType type) {
  using rooted::filter::ResourceType;
  if (url.rfind("ws://", 0) == 0 || url.rfind("wss://", 0) == 0)
    return ResourceType::kWebsocket;
  switch (type) {
    case RT_MAIN_FRAME:
      return ResourceType::kDocument;
    case RT_SUB_FRAME:
      return ResourceType::kSubdocument;
    case RT_STYLESHEET:
      return ResourceType::kStylesheet;
    case RT_SCRIPT:
      return ResourceType::kScript;
    case RT_IMAGE:
    case RT_FAVICON:
      return ResourceType::kImage;
    case RT_FONT_RESOURCE:
      return ResourceType::kFont;
    case RT_OBJECT:
      return ResourceType::kObject;
    case RT_MEDIA:
      return ResourceType::kMedia;
    case RT_XHR:
      return ResourceType::kXhr;
    case RT_PING:
    case RT_CSP_REPORT:
      return ResourceType::kPing;
    default:
      return ResourceType::kOther;
  }
}

// Requires the exclusive lock.
void SaveSettingsLocked() {
  const fs::path dir = FiltersDir();
  if (dir.empty()) return;
  std::error_code ec;
  fs::create_directories(dir, ec);
  std::ofstream out(dir / L"shields.cfg", std::ios::binary | std::ios::trunc);
  if (!out) {
    LOG(WARNING) << "rooted shields: cannot write shields.cfg";
    return;
  }
  out << State().Serialize();
}

// Requires the exclusive lock. Built-in curated lists first, then any
// user-supplied EasyList-syntax files from <profile>\filters\.
void LoadListsLocked() {
  Engine().Clear();
  ParseStats total;
  const auto merge = [&total](const ParseStats& part) {
    total.network += part.network;
    total.cosmetic += part.cosmetic;
    total.skipped += part.skipped;
    total.comments += part.comments;
    total.duplicates += part.duplicates;
  };
  merge(Engine().AddRules(rooted::filter::DefaultAdList(), Category::kAds));
  merge(Engine().AddRules(rooted::filter::DefaultTrackerList(),
                          Category::kTrackers));
  merge(Engine().AddRules(rooted::filter::DefaultTelemetryList(),
                          Category::kTelemetry));
  const size_t builtin_network = total.network;

  std::string files_json;
  const fs::path dir = FiltersDir();
  if (!dir.empty()) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    struct Extra {
      const wchar_t* name;
      Category category;
    };
    static const Extra kExtra[] = {{L"ads.txt", Category::kAds},
                                   {L"trackers.txt", Category::kTrackers},
                                   {L"telemetry.txt", Category::kTelemetry},
                                   {L"custom.txt", Category::kAds}};
    for (const Extra& extra : kExtra) {
      const fs::path path = dir / extra.name;
      if (!fs::exists(path, ec)) continue;
      const std::string text = ReadTextFile(path);
      if (text.empty()) continue;
      const ParseStats part = Engine().AddRules(text, extra.category);
      merge(part);
      if (!files_json.empty()) files_json += ",";
      files_json += "{\"name\":\"" +
                    ShieldsState::JsonEscape(
                        fs::path(extra.name).string()) +
                    "\",\"network\":" + std::to_string(part.network) +
                    ",\"cosmetic\":" + std::to_string(part.cosmetic) +
                    ",\"skipped\":" + std::to_string(part.skipped) + "}";
    }
  }

  g_lists_json = "{\"network\":" + std::to_string(Engine().network_rules()) +
                 ",\"cosmetic\":" + std::to_string(Engine().cosmetic_rules()) +
                 ",\"builtin\":" + std::to_string(builtin_network) +
                 ",\"skipped\":" + std::to_string(total.skipped) +
                 ",\"duplicates\":" + std::to_string(total.duplicates) +
                 ",\"files\":[" + files_json + "]}";
  LOG(INFO) << "rooted shields: " << Engine().network_rules()
            << " network rules, " << Engine().cosmetic_rules()
            << " cosmetic rules";
}

Toggles TogglesFor(const std::string& host) {
  std::shared_lock<std::shared_mutex> lock(g_lock);
  if (!g_ready) {
    Toggles off;
    off.shields = false;
    return off;
  }
  return State().ForHost(host);
}

std::string BadgeJson(const std::string& page_url) {
  const std::string host = FilterEngine::HostFromUrl(page_url);
  std::shared_lock<std::shared_mutex> lock(g_lock);
  const Counters counters = State().SessionFor(host);
  const Toggles toggles = State().ForHost(host);
  return "{\"host\":\"" + ShieldsState::JsonEscape(host) +
         "\",\"count\":" + std::to_string(counters.total()) +
         ",\"blocked\":" + std::to_string(counters.blocked()) +
         ",\"shields\":" + (toggles.shields ? "true" : "false") + "}";
}

// ---------------------------------------------------------------------------
// CefResourceRequestHandler: one instance per request, IO thread only.
class ShieldsRequestHandler : public CefResourceRequestHandler {
 public:
  ShieldsRequestHandler(RootedShell* shell,int64_t tab_id,bool main_navigation)
      : shell_(shell),tab_id_(tab_id),main_navigation_(main_navigation) {}

  ReturnValue OnBeforeResourceLoad(CefRefPtr<CefBrowser> browser,
                                   CefRefPtr<CefFrame> frame,
                                   CefRefPtr<CefRequest> request,
                                   CefRefPtr<CefCallback> callback) override {
    if (!request) return RV_CONTINUE;
    std::string hook_redirect;bool hook_block=false;RootedModuleV2BeforeRequest(request,&hook_redirect,&hook_block,&module_response_);if(hook_block)return RV_CANCEL;
    // A module answers this request itself (hooks action "respond").
    if (module_response_) return RV_CONTINUE;
    const std::string url = request->GetURL();
    if (url.rfind("http", 0) != 0 && url.rfind("ws", 0) != 0)
      return RV_CONTINUE;

    std::string document = request->GetFirstPartyForCookies();
    if (document.empty() && frame) document = frame->GetURL();
    const rooted::filter::ResourceType type =
        MapType(url, request->GetResourceType());
    const bool is_main_document =
        type == rooted::filter::ResourceType::kDocument;
    const std::string page_host =
        FilterEngine::HostFromUrl(is_main_document || document.empty() ? url
                                                                      : document);
    // Module blocker overrides with when:"always" run before the lists and
    // regardless of the Shields toggle.
    if (!is_main_document) {
      const int verdict = RootedModuleExtShieldsDecision(url, page_host, "", false, &module_response_);
      if (verdict == kShieldsBlock) return RV_CANCEL;
      if (verdict == kShieldsRespond) return RV_CONTINUE;
    }
    const Toggles toggles = TogglesFor(page_host);
    if (!toggles.shields) return RV_CONTINUE;

    // Top-level navigations are never cancelled by list rules: a false
    // positive there would look like a broken browser, not a blocked ad.
    if (!is_main_document) {
      rooted::filter::Request probe;
      probe.url = url;
      probe.document_url = document;
      probe.type = type;
      MatchResult match;
      {
        std::shared_lock<std::shared_mutex> lock(g_lock);
        match = Engine().Match(probe, toggles.ads, toggles.trackers);
      }
      if (match.blocked) {
        const char* category=match.category==Category::kAds?"ads":
          match.category==Category::kTrackers?"trackers":"telemetry";
        // A module may replace the blocker's verdict: let it through or
        // answer with its own stub instead of a cancelled request.
        const int verdict = RootedModuleExtShieldsDecision(url, page_host, category, true, &module_response_);
        if (verdict == kShieldsRespond) return RV_CONTINUE;
        if (verdict == kShieldsAllow) return RootedModulesIntercept(request)?RV_CANCEL:RV_CONTINUE;
        {
          std::unique_lock<std::shared_mutex> lock(g_lock);
          State().CountBlock(page_host, match.category);
        }
        RootedAutomationEmit("shields.blocked","{\"host\":\""+
          ShieldsState::JsonEscape(page_host)+"\",\"category\":\""+
          category+"\",\"count\":1}");
        return RV_CANCEL;
      }
    }

    // URL hygiene applies to navigations only, so API calls that legitimately
    // carry these parameters keep working.
    if (!is_main_document && type != rooted::filter::ResourceType::kSubdocument)
      return RootedModulesIntercept(request)?RV_CANCEL:RV_CONTINUE;

    std::string rewritten = url;
    if (toggles.strip_params) {
      size_t removed = 0;
      const std::string clean =
          FilterEngine::StripTrackingParams(rewritten, &removed);
      if (removed > 0) {
        rewritten = clean;
        std::unique_lock<std::shared_mutex> lock(g_lock);
        State().CountParams(page_host, removed);
      }
    }
    if (toggles.https_only && FilterEngine::CanUpgradeToHttps(rewritten)) {
      const std::string host = FilterEngine::HostFromUrl(rewritten);
      std::unique_lock<std::shared_mutex> lock(g_lock);
      if (!g_no_upgrade.count(host)) {
        rewritten = FilterEngine::UpgradeToHttps(rewritten);
        g_upgraded.insert(host);
        State().CountUpgrade(page_host);
      }
    }
    if (toggles.trim_referrer) {
      const std::string referrer = request->GetReferrerURL();
      const std::string trimmed =
          FilterEngine::TrimReferrer(referrer, rewritten);
      if (trimmed != referrer)
        request->SetReferrer(trimmed, REFERRER_POLICY_DEFAULT);
    }
    if (rewritten != url) request->SetURL(rewritten);
    return RootedModulesIntercept(request)?RV_CANCEL:RV_CONTINUE;
  }

  CefRefPtr<CefResourceHandler> GetResourceHandler(CefRefPtr<CefBrowser>,
                                                  CefRefPtr<CefFrame>,
                                                  CefRefPtr<CefRequest>) override {
    return module_response_ ? RootedModuleExtResponseHandler(module_response_) : nullptr;
  }

  void OnResourceLoadComplete(CefRefPtr<CefBrowser>,CefRefPtr<CefFrame> frame,
                              CefRefPtr<CefRequest> request,CefRefPtr<CefResponse> response,
                              URLRequestStatus status,int64_t received) override {
    if (RootedModuleExtWantsResources()) {
      std::string document = request ? request->GetFirstPartyForCookies().ToString() : std::string();
      if (document.empty() && frame && frame->IsValid()) document = frame->GetURL().ToString();
      RootedModuleExtResource(tab_id_, document, request, response, static_cast<int>(status), received);
    }
    if(!main_navigation_||!frame||!frame->IsValid()||!frame->IsMain()||!response)return;
    const int http=response->GetStatus();if(http<400)return;
    CefPostTask(TID_UI,base::BindOnce([](RootedShell* shell,int64_t tab,int code){if(shell)shell->OnHttpStatus(tab,code);},shell_,tab_id_,http));
  }

 private:
  RootedShell* shell_=nullptr;
  int64_t tab_id_=0;
  bool main_navigation_=false;
  CefRefPtr<CefDictionaryValue> module_response_;
  IMPLEMENT_REFCOUNTING(ShieldsRequestHandler);
  DISALLOW_COPY_AND_ASSIGN(ShieldsRequestHandler);
};

}  // namespace

// ---------------------------------------------------------------------------
// Public API

void RootedShieldsInit() {
  CEF_REQUIRE_UI_THREAD();
  std::unique_lock<std::shared_mutex> lock(g_lock);
  const fs::path dir = FiltersDir();
  if (!dir.empty()) {
    const std::string saved = ReadTextFile(dir / L"shields.cfg");
    if (!saved.empty() && !State().Deserialize(saved))
      LOG(WARNING) << "rooted shields: shields.cfg is unreadable, using defaults";
  }
  LoadListsLocked();
  g_ready = true;
}

CefRefPtr<CefResourceRequestHandler> RootedShieldsHandler(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request,
    bool is_navigation,
    bool is_download,
    RootedShell* shell,
    int64_t tab_id) {
  if (!request) return nullptr;
  const std::string url = request->GetURL();
  if (url.rfind("http", 0) != 0 && url.rfind("ws", 0) != 0) return nullptr;
  return new ShieldsRequestHandler(shell,tab_id,is_navigation&&frame&&frame->IsMain());
}

void RootedShieldsInjectCosmetics(CefRefPtr<CefFrame> frame) {
  CEF_REQUIRE_UI_THREAD();
  if (!frame) return;
  const std::string url = frame->GetURL();
  if (url.rfind("http", 0) != 0) return;
  const std::string host = FilterEngine::HostFromUrl(url);
  if (host.empty()) return;
  std::string css;
  {
    std::shared_lock<std::shared_mutex> lock(g_lock);
    if (!g_ready) return;
    const Toggles toggles = State().ForHost(host);
    if (!toggles.shields || !toggles.cosmetic) return;
    css = Engine().CosmeticStylesheet(host);
  }
  if (css.empty()) return;
  const std::string js =
      "(function(){try{var d=document;var s=d.getElementById('rooted-shields');"
      "if(!s){s=d.createElement('style');s.id='rooted-shields';}"
      "s.textContent=decodeURIComponent('" +
      PercentEncode(css) +
      "');(d.head||d.documentElement).appendChild(s);}catch(e){}})();";
  frame->ExecuteJavaScript(js, "rooted://app/shields", 0);
}

bool RootedShieldsHandleLoadError(CefRefPtr<CefFrame> frame,
                                  const std::string& failed_url) {
  CEF_REQUIRE_UI_THREAD();
  if (!frame || failed_url.rfind("https://", 0) != 0) return false;
  const std::string host = FilterEngine::HostFromUrl(failed_url);
  if (host.empty()) return false;
  {
    std::unique_lock<std::shared_mutex> lock(g_lock);
    if (g_upgraded.erase(host) == 0) return false;
    g_no_upgrade.insert(host);
  }
  LOG(WARNING) << "rooted shields: https-only fallback for " << host;
  frame->LoadURL("http://" + failed_url.substr(8));
  return true;
}

std::string RootedShieldsStateJson(const std::string& page_url) {
  std::shared_lock<std::shared_mutex> lock(g_lock);
  return State().StateJson(page_url, g_lists_json);
}

uint64_t RootedShieldsLifetimeBlocked() {
  std::shared_lock<std::shared_mutex> lock(g_lock);
  return State().Lifetime().blocked();
}

bool RootedShieldsQuery(RootedShell* shell,
                        CefRefPtr<CefDictionaryValue> dict,
                        CefRefPtr<AiCallback> callback,
                        bool read_only) {
  CEF_REQUIRE_UI_THREAD();
  const std::string cmd = dict->GetString("cmd");
  std::string page = dict->GetString("url");
  if (page.empty() && shell) page = shell->ActiveTabUrl();
  // rooted:// pages (including this panel) are not sites: never create a
  // per-site exception for them.
  if (page.rfind("http://", 0) != 0 && page.rfind("https://", 0) != 0) page.clear();
  const std::string host = FilterEngine::HostFromUrl(page);

  if (cmd == "shieldsState") {
    callback->Success(RootedShieldsStateJson(page));
    return true;
  }
  if (cmd == "shieldsBadge") {
    callback->Success(BadgeJson(page));
    return true;
  }
  if (read_only) {
    callback->Failure(-3, "Shields settings are user-only");
    return true;
  }
  if (cmd == "shieldsSet") {
    const std::string key = dict->GetString("key");
    const bool value = dict->GetBool("value");
    const bool per_site = std::string(dict->GetString("scope")) == "site";
    if (per_site && host.empty()) {
      callback->Failure(-2, "no site for this tab");
      return true;
    }
    bool ok = false;
    {
      std::unique_lock<std::shared_mutex> lock(g_lock);
      ok = State().SetKey(key, value, per_site ? host : std::string());
      if (ok) SaveSettingsLocked();
    }
    if (!ok) {
      callback->Failure(-2, "unknown shields key: " + key);
      return true;
    }
    callback->Success(RootedShieldsStateJson(page));
    return true;
  }
  if (cmd == "shieldsResetSite") {
    if (host.empty()) {
      callback->Failure(-2, "no site for this tab");
      return true;
    }
    {
      std::unique_lock<std::shared_mutex> lock(g_lock);
      State().ClearSite(host);
      SaveSettingsLocked();
    }
    callback->Success(RootedShieldsStateJson(page));
    return true;
  }
  if (cmd == "shieldsResetCounters") {
    {
      std::unique_lock<std::shared_mutex> lock(g_lock);
      State().ResetSession();
    }
    callback->Success(RootedShieldsStateJson(page));
    return true;
  }
  if (cmd == "shieldsReloadLists") {
    {
      std::unique_lock<std::shared_mutex> lock(g_lock);
      LoadListsLocked();
    }
    callback->Success(RootedShieldsStateJson(page));
    return true;
  }
  callback->Failure(-1, "unknown cmd: " + cmd);
  return true;
}

// Defined here so shell.cc stays untouched: RootedShell members are private,
// but this is a member function, so the access is legal.
std::string RootedShell::ActiveTabUrl() const {
  for (const auto& tab : tabs_) {
    if (tab.id == active_id_) return tab.url;
  }
  return std::string();
}
