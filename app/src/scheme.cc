#include "scheme.h"
#include "ui_profile.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>

#include "design.h"
#include "desktop_services.h"
#include "include/cef_parser.h"

#include "include/cef_stream.h"
#include "include/base/cef_logging.h"
#include "include/wrapper/cef_stream_resource_handler.h"

namespace {

std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) {
    return L"";
  }
  int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                nullptr, 0);
  std::wstring w(n, L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        w.data(), n);
  return w;
}

std::string ReadFileUtf8(const std::wstring& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::string();
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

// r8955: custom schemes get no Chromium paint holding (document_loader.cc
// allows it for http(s) only), so every switch between system sections used
// to show the gap while design-api.js waited for the async designGet reply
// with <html> hidden. The page now receives the very same JSON inline and
// applies it synchronously in <head>. Inert JSON (never executed): '<', '>'
// and '&' are escaped, so no markup can close the element early.
std::string DesignBootScript() {
  const std::string json = RootedDesignJson();
  if (json.empty() || json.front() != '{' || json.size() > 16u * 1024u * 1024u)
    return std::string();
  std::string out = "<script type=\"application/json\" id=\"rooted-design-boot\">";
  out.reserve(out.size() + json.size() + 64u);
  for (const char ch : json) {
    if (ch == '<') out += "\\u003c";
    else if (ch == '>') out += "\\u003e";
    else if (ch == '&') out += "\\u0026";
    else out += ch;
  }
  out += "</script>";
  return out;
}

bool BootScopeSafe(const std::string& scope) {
  if (scope.empty() || scope.size() > 40u) return false;
  for (const char ch : scope)
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'))) return false;
  return true;
}

// Internal pages ship with the dark default baked into <html data-theme=...>
// and into their own <style>, so a light theme or custom tokens used to arrive
// one frame late. The live theme is written into the document before it is
// parsed; the injected sheet removes itself once design-api.js applies the
// compiled theme.
bool InjectThemeBoot(std::string* body, const std::string& scope) {
  if (!body || body->size() > 4u * 1024u * 1024u) return false;
  const size_t html = body->find("<html");
  if (html == std::string::npos || html > 2048u) return false;
  const size_t tag_end = body->find('>', html);
  if (tag_end == std::string::npos) return false;
  std::string tag = body->substr(html, tag_end - html + 1);
  for (const char* attr : {"data-theme", "data-accent", "data-rooted-scope", "data-locale"}) {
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
  // The scope label lets the first (pre-<body>) apply pick the page layer
  // that BootScopeFor chose; detectScope() takes over once <body> exists.
  tag.insert(insert_at, std::string(" data-locale=\"") + RootedUi().locale() +
                            "\" " + RootedThemeBootAttributes() +
                            (BootScopeSafe(scope) ? " data-rooted-scope=\"" + scope + "\"" : std::string()));
  body->replace(html, tag_end - html + 1, tag);
  // Render-blocking until the document is parsed: Chromium keeps showing the
  // previous page instead of committing a half-built first frame.
  bool block_render = false;
  const size_t body_end = body->rfind("</body>");
  if (body_end != std::string::npos && body_end > html) {
    body->insert(body_end, "<i id=\"rooted-ready\" hidden></i>");
    block_render = true;
  }
  std::string boot = RootedThemeBootStyle(scope) + DesignBootScript();
  if (block_render) boot += "<link rel=\"expect\" href=\"#rooted-ready\" blocking=\"render\">";
  // BUGS-r8953 §2: boot-стиль — ПЕРВЫМ в <head>, до инлайн-стилей, <link> и
  // скриптов. Переменные boot всё равно побеждают каскад (!important), а
  // первый кадр красится раньше: парсеру не нужно ждать конца head.
  const size_t head = body->find("<head");
  if (head != std::string::npos) {
    const size_t head_tag_end = body->find('>', head);
    if (head_tag_end != std::string::npos) {
      body->insert(head_tag_end + 1, "\n" + boot);
      return true;
    }
  }
  const size_t head_end = body->find("</head>");
  if (head_end != std::string::npos)
    body->insert(head_end, boot + "\n");
  return true;
}

// Same mapping as RootedDesign.detectScope(): the boot sheet and the first
// script apply must pick the same scope, otherwise the frames differ.
std::string BootScopeFor(const std::string& path, const std::string& query) {
  // BUGS-r8953 §2: data.html serves both tabs; the query decides which one.
  // The history.html/bookmarks.html redirect stubs land here with ?tab=...,
  // and JS detectScope() picks "bookmarks" for ?tab=bookmarks. A boot sheet
  // for the wrong tab is a first-frame theme mismatch (visible flash).
  if (path == "/data.html") {
    return query.find("tab=bookmarks") != std::string::npos ? "bookmarks"
                                                            : "history";
  }
  struct Entry { const char* path; const char* scope; };
  static const Entry pages[] = {
      {"/index.html", "chrome"},
      {"/omnibox-popup.html", "chrome"},
      {"/ai.html", "ai"},
      {"/menu.html", "menu"},
      {"/confirm.html", "confirm"},
      {"/session.html", "session"},
      {"/downloads-popup.html", "downloadsPopup"},
      {"/shields-popup.html", "shieldsPopup"},
      {"/password-manager.html", "passwords"},
      {"/import.html", "import"},
      {"/hotkeys.html", "hotkeys"},
      {"/automation.html", "automation"},
      {"/modules.html", "modules"},
      {"/design.html", "design"},
      {"/settings.html", "settings"},
      {"/shields.html", "shields"},
      {"/downloads.html", "downloads"},
      {"/providers.html", "providers"},
      {"/newtab.html", "newtab"},
      // BUGS-r8953 §2: error.html used to fall through to "internal", so the
      // error boot layer (appearance.cc, scope=="error") never applied and
      // the overlay flashed the generic internal frame. The redirect stubs
      // keep their tab scope even though they paint almost nothing.
      {"/error.html", "error"},
      {"/history.html", "history"},
      {"/bookmarks.html", "bookmarks"},
  };
  for (const auto& entry : pages)
    if (path == entry.path) return entry.scope;
  const std::string suffix = ".html";
  return path.size() > suffix.size() &&
                 path.compare(path.size() - suffix.size(), suffix.size(), suffix) == 0
             ? std::string("internal")
             : std::string();
}
std::string BootScopeFor(const std::string& path) {
  return BootScopeFor(path, "");
}

std::string MimeFor(const std::string& path) {
  auto ends = [&path](const char* ext) {
    const size_t len = ::strlen(ext);
    return path.size() >= len &&
           path.compare(path.size() - len, len, ext) == 0;
  };
  if (ends(".html") || ends(".htm")) return "text/html";
  if (ends(".css")) return "text/css";
  if (ends(".js")) return "text/javascript";
  if (ends(".svg")) return "image/svg+xml";
  if (ends(".png")) return "image/png";
  if (ends(".jpg") || ends(".jpeg")) return "image/jpeg";
  if (ends(".webp")) return "image/webp";
  if (ends(".webm")) return "video/webm";
  if (ends(".mp4")) return "video/mp4";
  if (ends(".woff2")) return "font/woff2";
  if (ends(".ico")) return "image/x-icon";
  if (ends(".json")) return "application/json";
  if (ends(".md")) return "text/markdown";
  if (ends(".zip")) return "application/zip";
  return "application/octet-stream";
}

}  // namespace

std::string RootedUiScopeForUrl(const std::string& url) {
  CefURLParts parts;
  if (!CefParseURL(url, parts) || CefString(&parts.scheme) != "rooted") return "";
  const std::string host = CefString(&parts.host), query = CefString(&parts.query);
  std::string path = CefString(&parts.path);
  if (path.empty() || path == "/") {
    if (host == "history" || host == "bookmarks") return host;
    if (host == "passwords") return "passwords";
    path = host == "app" ? "/index.html" : "/" + host + ".html";
  }
  return BootScopeFor(path, query);
}

// Every system section is opened on the one rooted://app origin, so switching
// between sections is a same-origin navigation: no renderer swap (the old
// frame stays on screen) and Chromium runs the cross-document view transition
// declared in common.css. The chrome UI still shows the pretty form (app.js
// prettyUrl) and every command gate already accepts rooted://app/<page>.html.
std::string RootedCanonicalUiUrl(const std::string& url) {
  CefURLParts parts;
  if (!CefParseURL(url, parts) || CefString(&parts.scheme) != "rooted") return url;
  const std::string host = CefString(&parts.host), path = CefString(&parts.path);
  if (host == "app" || !(path.empty() || path == "/")) return url;
  // BUGS-r8955 §7: rooted://shields.html (an old display form) is the same
  // page as rooted://shields; accept it and always land on the clean route.
  std::string route = host;
  if (route.size() > 5 && route.compare(route.size() - 5, 5, ".html") == 0)
    route.resize(route.size() - 5);
  if (route == "password-manager") route = "passwords";
  static const std::map<std::string, std::string> pages = {
      {"settings", "settings.html"},   {"design", "design.html"},
      {"automation", "automation.html"}, {"modules", "modules.html"},
      {"import", "import.html"},       {"hotkeys", "hotkeys.html"},
      {"downloads", "downloads.html"}, {"shields", "shields.html"},
      {"passwords", "password-manager.html"}, {"providers", "providers.html"},
      {"history", "data.html?tab=history"},
      {"bookmarks", "data.html?tab=bookmarks"}};
  const auto page = pages.find(route);
  if (page == pages.end()) return url;
  std::string out = "rooted://app/" + page->second;
  const std::string query = CefString(&parts.query), fragment = CefString(&parts.fragment);
  if (!query.empty()) out += (page->second.find('?') == std::string::npos ? "?" : "&") + query;
  if (!fragment.empty()) out += "#" + fragment;
  return out;
}

std::wstring ExeDirW() {
  wchar_t path[MAX_PATH] = {};
  ::GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring dir(path);
  const size_t slash = dir.find_last_of(L"\\/");
  if (slash != std::wstring::npos) {
    dir.resize(slash);
  }
  return dir;
}

CefRefPtr<CefResourceHandler> UiSchemeFactory::Create(
    CefRefPtr<CefBrowser>,
    CefRefPtr<CefFrame>,
    const CefString&,
    CefRefPtr<CefRequest> request) {
  const std::string url = request->GetURL();
  const std::string prefix = "rooted://";
  if (url.rfind(prefix, 0) != 0) {
    return nullptr;
  }
  // Parse "rooted://<host>/<path>". Pretty hosts (rooted://history,
  // rooted://bookmarks, rooted://settings) map to their pages so the address
  // bar shows short URLs like brave://history.
  CefURLParts parts;
  if(!CefParseURL(url,parts)) return nullptr;
  const std::string host=CefString(&parts.host);
  std::string path=CefString(&parts.path);
  // BUGS-r8953 §2: data.html serves history/bookmarks tabs from one file;
  // the boot scope follows ?tab= so the first frame matches design-api.js.
  const std::string query=CefString(&parts.query);
  // Pretty hosts rewrite only their root document. Any other path is served
  // as requested so a page opened inside rooted://<host> stays same-origin:
  // the design CSS inspector reads computed styles through an iframe, and a
  // cross-origin frame throws SecurityError instead of returning styles.
  static const std::set<std::string> ui_hosts={"app","history","bookmarks","settings","downloads","shields","design","automation","modules","import","hotkeys","passwords"};
  if(!ui_hosts.count(host))return nullptr;
  if(path.empty()||path=="/"){
    if(host=="app")path="/index.html";
    else if(host=="history"||host=="bookmarks")path="/data.html";
    else if(host=="passwords")path="/password-manager.html";
    else path="/"+host+".html";
  }
  static const std::set<std::string> files={"/omnibox-core.js","/omnibox-worker.js","/omnibox.js","/omnibox-popup.html","/omnibox-popup.js","/omnibox.css","/downloads.js","/rooted-transfer-extension.zip","/password-manager.html","/password-manager.css","/password-manager.js","/password-fill.js","/index.html","/app.css","/app.js","/newtab.html","/welcome.html","/data.html","/history.html","/bookmarks.html","/settings.html","/downloads.html","/menu.html","/session.html","/confirm.html","/error.html","/logo-round.png","/logo-strip.png","/current-logo.ico","/common.js","/ai.html","/ai.css","/ai.js","/ai-compose.js","/ai-views.js","/api-contract.generated.js","/rooted-api.catalog.json","/ai-core.js","/ai-runtime.js","/agent-runtime.js","/downloads-popup.html","/providers.html","/providers.js","/providers.css","/ai-state.js","/greeting.js","/markdown-it.min.js","/model-catalog.js","/model-picker.js","/chat-view.js","/markdown-worker.js","/drilldown.js","/lightbox.js","/shields.html","/shields-popup.html","/design.html","/design-page.js","/automation.html","/modules.html","/import.html","/hotkeys.html","/automation-openapi.json","/rooted-automation-api.md","/rooted-module-api.md","/rooted-module-manifest.schema.json","/phase6-docs.zip","/rooted-design-api.md","/rooted-design-docs.zip","/rooted-design-theme.schema.json","/bg-topo.svg","/bg-dunes.svg","/bg-bloom.svg","/bg-nebula.webm","/bg-ember.webm","/bg-aurora.webm","/inter-rooted.woff2"};
  if(!files.count(path))return nullptr;

  // Only this fixed route may read the internally generated icon. No request
  // parameter is interpreted as a filesystem path.
  const std::wstring file = path == "/current-logo.ico"
      ? RootedCurrentIconPath() : root_ + Utf8ToWide(path);
  if (file.empty()) return nullptr;
  CefRefPtr<CefStreamReader> stream = CefStreamReader::CreateForFile(file);
  if (!stream) {
    LOG(ERROR) << "rooted ui: cannot open " << path;
    return nullptr;
  }
  const std::string mime = MimeFor(path);
  LOG(INFO) << "rooted ui: " << url << " -> mime " << mime;
  // Pre-paint theme. CefStreamReader::CreateForData copies the buffer, so the
  // local string may go out of scope right after this block.
  std::string themed_body;
  if (mime == "text/html") {
    themed_body = ReadFileUtf8(file);
    if (!themed_body.empty() && InjectThemeBoot(&themed_body, RootedUiScopeForUrl(url))) {
      CefRefPtr<CefStreamReader> themed = CefStreamReader::CreateForData(
          const_cast<char*>(themed_body.data()), themed_body.size());
      if (themed) stream = themed;
    }
  }
  // No-Cache for internal pages: otherwise Chromium serves stale chrome HTML
  // across rebuilds (UI "does not change" after a fresh build).
  CefResponse::HeaderMap headers;
  // UI v2 font: requested cross-origin from rooted://settings etc. (the scheme is
  // CORS-enabled, so fonts need ACAO) and cached so pages do not re-swap glyphs.
  const bool font = mime == "font/woff2";
  if (font) headers.insert({"Access-Control-Allow-Origin", "*"});
  headers.insert(std::make_pair("Cache-Control", font ? "max-age=86400" : "no-store, no-cache, must-revalidate"));
  if (!font) {
    headers.insert(std::make_pair("Pragma", "no-cache"));
    headers.insert(std::make_pair("Expires", "0"));
  }
  headers.insert({"X-Content-Type-Options","nosniff"});
  const std::string connect=path=="/automation.html"?"ws://127.0.0.1:*":"'none'";
  headers.insert({"Content-Security-Policy","default-src 'self' rooted:; script-src 'self' rooted://app 'unsafe-inline'; style-src 'self' 'unsafe-inline' https://fonts.googleapis.com; font-src 'self' rooted: data: https:; img-src 'self' rooted: data: blob: https: http:; media-src 'self' rooted: data: blob: https: http:; worker-src 'self' rooted://app; connect-src "+connect+"; object-src 'none'; base-uri 'none'; frame-src 'self' rooted://app; frame-ancestors rooted://app rooted://history rooted://bookmarks rooted://settings rooted://downloads rooted://shields rooted://design rooted://automation rooted://modules rooted://import rooted://hotkeys rooted://passwords"});
  // AI-CHAT-STYLES-PLAN §5.13: only the AI panel may record (voice input,
  // transcribed locally); every other rooted:// page keeps the microphone off.
  headers.insert({"Permissions-Policy",path=="/ai.html"?"camera=(), microphone=(self), geolocation=()":"camera=(), microphone=(), geolocation=()"});
  if(path=="/rooted-transfer-extension.zip"||path=="/rooted-design-api.md"||path=="/rooted-design-docs.zip"||path=="/rooted-design-theme.schema.json"||path=="/automation-openapi.json"||path=="/rooted-module-manifest.schema.json"||path=="/phase6-docs.zip")
    headers.insert({"Content-Disposition","attachment; filename=\""+path.substr(1)+"\""});
  return new CefStreamResourceHandler(200, "OK", mime, headers, stream);
}
