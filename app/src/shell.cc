#include "process_lifecycle.h"
#include "jumplist.h"
#include "mcp.h"
#include "shell.h"
#include "installer_integration.h"
#include "ui_profile.h"
#include "browser_labels.h"
void RootedRefreshTaskbarIcon(HWND hwnd);
#include "automation.h"
#include "desktop_services.h"
#include "design.h"
#include "devtools.h"
#include "modules.h"
#include "module_api_v2.h"
#include "module_ext.h"
#include "shields.h"
#include "scheme.h"
#include "tab_drag.h"
#include "audio_visualizer.h"

#include <shellapi.h>
#include <shlobj.h>

#include <filesystem>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <vector>
#include <cstdio>
#include <regex>
#include <set>
#include "ai.h"

#include <fstream>
#include <sstream>

#include "storage.h"
#include "omnibox_policy.h"
#include "omnibox.h"
#include "hotkeys.h"
#include "import_wizard.h"
#include "external_protocol.h"
#include "password_manager.h"
#include "ai_panel_geometry.h"
#include "osr_crt.h"

#include "include/cef_app.h"
#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include "include/cef_parser.h"
#include "include/cef_task.h"
#include "include/cef_urlrequest.h"
#include "include/wrapper/cef_closure_task.h"
#if defined(ROOTED_HAS_CODEC_HOST)
#include "codec_bridge.h"
#endif

int64_t RootedShell::next_id_ = 1;
int RootedShell::g_pendingImports = 0;

void RootedPopupWindowInfo(CefWindowInfo& wi,HWND owner,const CefRect& client,bool visible);  // panels.cc
void RootedPopupRound(HWND hwnd);
void RootedPopupPlace(HWND owner,HWND hwnd,const CefRect& client);
void RootedRevealClip(HWND hwnd,double p,bool at_rest,int dpi,int cache[4],int radius_css,bool vertical);
constexpr int kRootedPopupRadiusCss=12;  // keep equal to panels.cc
double RootedRevealEase(double t,bool opening);

namespace {

// BUGS-r8955 §1: a window region can only cut hard pixels, so NO popup
// (downloads, shields, overlay/confirm, session) gets a SetWindowRgn clip any
// more. The HWNDs stay rectangular. Since 8.9.9.4 they are square child
// windows of the browser window with square cards (panels.cc,
// RootedPopupWindowInfo); only the omnibox suggestions are DWM-rounded.

// BUGS-r8954: вариант (а) из BUGS-r8953 §3 ОТМЕНЁН владельцем — жёсткий
// round-регион режет антиалиасинг CSS-углов («пиксельная дуга», подтверждено
// дважды: r8940 и r8954). Для session-браузера ЗАПРЕЩЁН любой SetWindowRgn /
// round-регион в любом состоянии (показ, покой, после анимации). Окно всегда
// прямоугольное; с r8955 это док-панель на всю ширину под тулбаром, у которой
// нет скруглений вовсе (см. SessionRect). Отдельной sync-функции для session
// нет — см. DO-NOT в docs/reports/BUGS-r8954-session-corners-2026-09-19.md.

// Closing a browser that was created moments ago crashes CEF internals
// (observers_ CHECK while still initializing). Fresh closes are deferred
// through the UI task queue via this helper.
void CloseBrowserDeferred(CefRefPtr<CefBrowser> browser) {
  if (browser && browser->IsValid()) {
    browser->GetHost()->CloseBrowser(true);
  }
}

// 8.9.8.0: closed tabs are no longer parked in browser_pool_ (the parked
// browser leaked its back-history into the next new tab: «Назад» → about:blank).
// The old pool is kept only behind ROOTED_TAB_POOL=1 for A/B diagnostics.
bool TabPoolEnabled() {
  static const bool enabled = [] {
    wchar_t value[4] = {};
    const DWORD n = ::GetEnvironmentVariableW(L"ROOTED_TAB_POOL", value, 4);
    return n == 1 && value[0] == L'1';
  }();
  return enabled;
}

// Tab teardown without the pool: never destroy a browser that is still
// initialising (CEF 144 observers_ CHECK) or still has DevTools attached.
// Re-checks every 100 ms; after ~2 s it closes anyway.
void CloseTabBrowserWhenSafe(CefRefPtr<CefBrowser> browser,
                             uint64_t not_before, int tries) {
  if (!browser || !browser->IsValid()) return;
  const bool young = ::GetTickCount64() < not_before;
  if (tries < 20 && (young || browser->GetHost()->HasDevTools())) {
    CefPostDelayedTask(TID_UI, base::BindOnce(&CloseTabBrowserWhenSafe, browser,
                                              not_before, tries + 1), 100);
    return;
  }
  browser->GetHost()->CloseBrowser(true);
}

std::string EscapeJson(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (const unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out;
}

std::string UrlEncode(const std::string& s) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  out.reserve(s.size());
  for (const unsigned char c : s) {
    const bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                      c == '.' || c == '~';
    if (safe) {
      out += static_cast<char>(c);
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 0xF];
    }
  }
  return out;
}

// Bare hosts use the existing HTTP policy; phrases with punctuation stay searches.
// We deliberately do NOT auto-upgrade plain hostnames to https:// — the
// server is the right place to decide that, and the omnibox exposes a
// "Not secure" badge the user can click to upgrade explicitly (Brave-style).
bool OmniboxHostPort(const std::string& text) {
  static const std::regex host_port(R"(^((localhost|[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)+)|\[[0-9A-Fa-f:]+\]):[0-9]{1,5}([/?#].*)?$)", std::regex::icase);
  return std::regex_match(text, host_port);
}
std::string NormalizeUrl(const std::string& in) {
  if (OmniboxHostPort(in)) return "http://" + in;
  static const char* kSchemes[] = {"http://", "https://", "file://",
                                   "about:", "rooted://", "data:", "chrome://"};
  for (const char* scheme : kSchemes) {
    if (in.rfind(scheme, 0) == 0) {
      return std::string(scheme) == "rooted://" ? RootedCanonicalUiUrl(in) : in;
    }
  }
  if (rooted::OmniboxLooksLikeHost(in)) {
    return "http://" + in;
  }
  // Search engine follows the rooted://settings choice.
  const std::string engine = RootedStorage::Setting("search");
  std::string tpl = "https://duckduckgo.com/?q=";
  if (engine == "google") {
    tpl = "https://www.google.com/search?q=";
  } else if (engine == "bing") {
    tpl = "https://www.bing.com/search?q=";
  } else if (engine == "brave") {
    tpl = "https://search.brave.com/search?q=";
  }
  return tpl + UrlEncode(in);
}

}  // namespace

// ---------------------------------------------------------------------------
// UIClient

bool RootedRouteUiPopup(RootedShell* shell, CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefFrame> frame, const std::string& url,
                        CefLifeSpanHandler::WindowOpenDisposition disposition,
                        bool user_gesture) {
  CEF_REQUIRE_UI_THREAD();
  if (!shell || url.empty()) return true;
  if (disposition == CEF_WOD_SAVE_TO_DISK || disposition == CEF_WOD_IGNORE_ACTION) return true;
  if (RootedIsExternalProtocol(url)) {
    RootedRequestExternalProtocol(shell->NativeWindow(), 0, browser, frame, url, user_gesture);
    return true;
  }
  CefURLParts parts;
  if (!CefParseURL(url, parts)) return true;
  const std::string scheme = CefString(&parts.scheme).ToString();
  // Только по действию пользователя: скрипт служебной страницы без клика
  // вкладки не открывает.
  if (!user_gesture || (scheme != "http" && scheme != "https" && scheme != "rooted")) return true;
  shell->NewTab(url, disposition != CEF_WOD_NEW_BACKGROUND_TAB);
  return true;
}

// E3 (8.9.9.9): «Масштаб интерфейса». Every trusted UI browser gets the same
// CEF zoom level; native geometry uses RootedUiDpi() so the CSS px the UI
// reports and the pixel rects ROOTED lays out stay in step. Websites are
// never touched (their own Ctrl +/- zoom is separate).
void RootedApplyUiZoom(CefRefPtr<CefBrowser> browser) {
  if (!browser || !browser->GetHost()) return;
  const double level = RootedUiZoomLevel();
  if (std::fabs(browser->GetHost()->GetZoomLevel() - level) > 0.001)
    browser->GetHost()->SetZoomLevel(level);
}

void UIClient::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  // Попап этого клиента никогда не должен стать интерфейсом окна.
  if (browser && browser->IsPopup()) { browser->GetHost()->CloseBrowser(true); return; }
  shell_->AttachUi(browser);
  RootedApplyUiZoom(browser);
}

void UIClient::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  if (browser && browser->IsPopup()) return;
  shell_->OnUiClosed(browser);
}

void UIClient::OnLoadEnd(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, int) {
  CEF_REQUIRE_UI_THREAD();
  if (frame && frame->IsMain()) RootedApplyUiZoom(browser);
}

bool UIClient::OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                        CefRefPtr<CefFrame> frame,
                                        CefProcessId source_process,
                                        CefRefPtr<CefProcessMessage> message) {
  return shell_->HandleUiMessage(browser, frame, source_process, message);
}

// ---------------------------------------------------------------------------
// ContentClient

CefRefPtr<CefDownloadHandler> ContentClient::GetDownloadHandler() {
  return shell_->DownloadsHandler();
}

namespace {
std::function<CefRefPtr<CefBrowser>()> PasswordActiveResolver(HWND owner) {
  return [owner]() -> CefRefPtr<CefBrowser> {
    auto shell = RootedShell::ForWindow(owner);
    return shell ? shell->ActiveBrowser() : nullptr;
  };
}
}

void ContentClient::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  shell_->AttachBrowser(tab_id_, browser);
}

bool ContentClient::DoClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  // Complete the native CHILD teardown on the next UI tick, not the ROOTED window.
  CefPostTask(TID_UI, base::BindOnce([](CefRefPtr<CefBrowser> b) {
    if(b && b->IsValid()) { HWND child=b->GetHost()->GetWindowHandle();
      if(child && ::IsWindow(child) && (::GetWindowLongPtrW(child,GWL_STYLE)&WS_CHILD)) ::DestroyWindow(child); }
  }, browser));
  return true;
}

void ContentClient::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  RootedExternalProtocolInvalidate(shell_->NativeWindow());
  shell_->CancelBrowserImports(browser->GetIdentifier());
  RootedPasswordManagerCancelForBrowser(browser->GetIdentifier());
  AiTabClosing(browser->GetIdentifier());
  RootedShell::DownloadSourceClosed(browser);
#if defined(ROOTED_HAS_CODEC_HOST)
  RootedCodecBrowserGone(browser->GetIdentifier());
#endif
  shell_->OnTabClosed(browser);
}

void ContentClient::OnTitleChange(CefRefPtr<CefBrowser>,
                                  const CefString& title) {
  CEF_REQUIRE_UI_THREAD();
  shell_->OnTitle(tab_id_, title.ToString());
}

void ContentClient::OnAddressChange(CefRefPtr<CefBrowser> browser,
                                    CefRefPtr<CefFrame> frame,
                                    const CefString& url) {
  CEF_REQUIRE_UI_THREAD();
  RootedExternalProtocolInvalidate(shell_->NativeWindow());
  if (!frame) return;
  RootedPasswordManagerAddressChanged(browser, frame, url.ToString());
  RootedPasswordManagerRefreshRegistration(browser, frame);
  if (frame->IsMain()) {
    shell_->OnUrl(tab_id_, url.ToString());
  }
}

void ContentClient::OnFaviconURLChange(CefRefPtr<CefBrowser> browser,
                                       const std::vector<CefString>& icon_urls) {
  CEF_REQUIRE_UI_THREAD();
  if (icon_urls.empty()) {
    return;
  }
  FetchRootedFavicon(shell_, tab_id_, browser, icon_urls.front().ToString());
}

void ContentClient::OnLoadingStateChange(CefRefPtr<CefBrowser> browser,
                                         bool is_loading,
                                         bool can_go_back,
                                         bool can_go_forward) {
  CEF_REQUIRE_UI_THREAD();
  if (is_loading && tab_id_==shell_->ActiveId()) {
    shell_->HideMenu();  // navigating away closes the floating menu
  }
  shell_->OnLoading(tab_id_, is_loading, can_go_back, can_go_forward);
  if (!is_loading) RootedPasswordManagerLoadingStopped(browser, PasswordActiveResolver(shell_->NativeWindow()));
}

bool ContentClient::OnSetFocus(CefRefPtr<CefBrowser>,FocusSource) {
  CEF_REQUIRE_UI_THREAD();
  // A background navigation/script must not move keyboard focus to a hidden HWND.
  return tab_id_!=shell_->ActiveId();
}
void ContentClient::OnGotFocus(CefRefPtr<CefBrowser>) {
  CEF_REQUIRE_UI_THREAD();
  if(tab_id_!=shell_->ActiveId())return;
  // Клик или фокус в странице закрывает подсказку той же анимацией, что и blur.
  RootedOmniboxHide(shell_,false);
  RootedRequestDevToolsLayout(shell_);
  shell_->HideDownloads();
  shell_->HideShields();
  if (shell_->MenuVisible()) {
    shell_->HideMenu();  // clicking the page outside the card dismisses it
  }
  if (shell_->ConfirmVisible()) {
    shell_->HideCloseConfirm();  // same as pressing «Отмена»
  }
}

bool ContentClient::OnPreKeyEvent(CefRefPtr<CefBrowser>,
                                  const CefKeyEvent& event,
                                  CefEventHandle,
                                  bool*) {
  CEF_REQUIRE_UI_THREAD();
  return shell_->HandleGlobalKey(event);
}

bool ContentClient::OnBeforePopup(CefRefPtr<CefBrowser> browser,
                                  CefRefPtr<CefFrame> frame,
                                  int,
                                  const CefString& target_url,
                                  const CefString&,
                                  CefLifeSpanHandler::WindowOpenDisposition target_disposition,
                                  bool user_gesture,
                                  const CefPopupFeatures&,
                                  CefWindowInfo& window_info,
                                  CefRefPtr<CefClient>& client,
                                  CefBrowserSettings& settings,
                                  CefRefPtr<CefDictionaryValue>&,
                                  bool*) {
  CEF_REQUIRE_UI_THREAD();
  if (RootedIsExternalProtocol(target_url.ToString())) {
    RootedRequestExternalProtocol(shell_->NativeWindow(), tab_id_, browser, frame, target_url.ToString(), user_gesture);
    return true;
  }
  std::string url = target_url.ToString();
  // Module popup interceptors (popups.intercept) see every real popup first.
  if (target_disposition == CEF_WOD_NEW_FOREGROUND_TAB ||
      target_disposition == CEF_WOD_NEW_BACKGROUND_TAB ||
      target_disposition == CEF_WOD_NEW_POPUP ||
      target_disposition == CEF_WOD_NEW_WINDOW) {
    const std::string opener = frame ? frame->GetURL().ToString() : std::string();
    const std::string action = RootedModuleExtPopupDecision(
        tab_id_, opener, &url, static_cast<int>(target_disposition), user_gesture);
    if (action == "block") return true;
    if (action == "current") {
      if (browser && browser->GetMainFrame()) browser->GetMainFrame()->LoadURL(url);
      return true;
    }
    if (action == "tab" || action == "background") {
      shell_->NewTab(url, action == "tab");
      return true;
    }
  }
  // Same-tab dispositions are navigations, not popups: keep them in the current
  // tab so an ordinary link never jumps into a new one.
  if (target_disposition == CEF_WOD_CURRENT_TAB ||
      target_disposition == CEF_WOD_SINGLETON_TAB ||
      target_disposition == CEF_WOD_SWITCH_TO_TAB) {
    if (browser && browser->GetMainFrame() && !url.empty())
      browser->GetMainFrame()->LoadURL(url);
    return true;
  }
  if (target_disposition == CEF_WOD_SAVE_TO_DISK ||
      target_disposition == CEF_WOD_IGNORE_ACTION)
    return true;
  // Real popups and new tabs: let CEF create the browser (so window.open()
  // returns a usable window instead of null) and adopt it as a ROOTED tab.
  // Background dispositions stay in the background; everything a click or
  // script opens on purpose comes forward, like in Chrome.
  const bool foreground = target_disposition != CEF_WOD_NEW_BACKGROUND_TAB && user_gesture;
  if (shell_->AdoptPopupTab(foreground, tab_id_, url, window_info, client, settings))
    return false;
  // Adoption refused (shutting down): fall back to a plain background tab.
  shell_->NewTab(url, false);
  return true;
}

bool ContentClient::OnOpenURLFromTab(CefRefPtr<CefBrowser> browser,
                                     CefRefPtr<CefFrame> frame,
                                     const CefString& target_url,
                                     CefRequestHandler::WindowOpenDisposition target_disposition,
                                     bool user_gesture) {
  CEF_REQUIRE_UI_THREAD();
  const std::string url = target_url.ToString();
  if (RootedIsExternalProtocol(url)) {
    RootedRequestExternalProtocol(shell_->NativeWindow(), tab_id_, browser, frame, url, user_gesture);
    return true;
  }
  if (url.empty()) return false;
  if (target_disposition == CEF_WOD_NEW_FOREGROUND_TAB ||
      target_disposition == CEF_WOD_NEW_BACKGROUND_TAB ||
      target_disposition == CEF_WOD_NEW_POPUP ||
      target_disposition == CEF_WOD_NEW_WINDOW) {
    std::string routed = url;
    const std::string opener = frame ? frame->GetURL().ToString() : std::string();
    const std::string action = RootedModuleExtPopupDecision(
        tab_id_, opener, &routed, static_cast<int>(target_disposition), user_gesture);
    if (action == "block") return true;
    if (action == "current") {
      if (browser && browser->GetMainFrame()) browser->GetMainFrame()->LoadURL(routed);
      return true;
    }
    if (action == "tab" || action == "background") {
      shell_->NewTab(routed, action == "tab");
      return true;
    }
    if (routed != url) { shell_->NewTab(routed, true); return true; }
  }
  // Nothing that arrives here can be scripted by the opener, so the disposition
  // alone decides the surface.
  switch (target_disposition) {
    case CEF_WOD_NEW_BACKGROUND_TAB:
      // Ctrl+click and middle click: the user asked for a background tab.
      shell_->NewTab(url, false);
      return true;
    case CEF_WOD_NEW_WINDOW:
    case CEF_WOD_NEW_POPUP:
      // Shift+click and popup-shaped opens: ROOTED has one window, so a
      // foreground tab is the closest match to Chromium's new window.
      shell_->NewTab(url, true);
      return true;
    case CEF_WOD_NEW_FOREGROUND_TAB:
      // An ordinary link click (target=_blank with rel=noopener and friends).
      // Chromium spawns a tab, but no script can reach it, so the click behaves
      // like any other link and navigates the tab the user is looking at.
      if (browser && browser->GetMainFrame()) browser->GetMainFrame()->LoadURL(url);
      return true;
    default:
      // CURRENT_TAB, SINGLETON_TAB, SWITCH_TO_TAB, downloads: let CEF proceed.
      return false;
  }
}

bool ContentClient::OnBeforeBrowse(CefRefPtr<CefBrowser> browser,
                                   CefRefPtr<CefFrame> frame,
                                   CefRefPtr<CefRequest> request,
                                   bool user_gesture,
                                   bool is_redirect) {
  CEF_REQUIRE_UI_THREAD();
  RootedExternalProtocolInvalidate(shell_->NativeWindow());
  if (request && RootedIsExternalProtocol(request->GetURL().ToString())) {
    if (frame && frame->IsMain()) RootedPasswordManagerCancelForBrowser(browser->GetIdentifier());
    RootedRequestExternalProtocol(shell_->NativeWindow(), tab_id_, browser, frame, request->GetURL().ToString(), user_gesture);
    return true;
  }
  shell_->BeforeContentBrowse(browser, frame);
  RootedPasswordManagerBeforeBrowse(browser, frame, request, is_redirect,
      shell_->NativeWindow(), shell_->ActiveBrowser());
  // Chromium-style: snapshot every main-frame navigation hop. The LAST hop
  // before load end carries the chain verdict (CHAIN_END / redirect flags),
  // and the visit is recorded once from that snapshot (see OnLoading).
  if (frame && frame->IsMain()) {
    // Custom schemes do not get Chromium's HTTP paint holding. Theme the
    // renderer's empty canvas as well as the HTML, before it commits.
    const std::string scope = RootedUiScopeForUrl(request->GetURL().ToString());
    if (!scope.empty() || frame->GetURL().ToString().rfind("rooted://", 0) == 0) {
      auto params = CefDictionaryValue::Create();
      if (!scope.empty()) {
        const auto argb = RootedThemeSurfaceArgb(scope);
        auto color = CefDictionaryValue::Create();
        color->SetInt("r", (argb >> 16) & 255);
        color->SetInt("g", (argb >> 8) & 255);
        color->SetInt("b", argb & 255);
        color->SetDouble("a", 1.0);
        params->SetDictionary("color", color);
      }
      browser->GetHost()->ExecuteDevToolsMethod(0, "Emulation.setDefaultBackgroundColorOverride", params);
    }
    RootedModuleV2InjectFrame(frame);
    shell_->OnNavStarted(tab_id_, request->GetURL().ToString(),
                         static_cast<uint32_t>(request->GetTransitionType()));
  }
  return false;
}

void ContentClient::OnRenderProcessTerminated(CefRefPtr<CefBrowser> browser,
    TerminationStatus, int, const CefString&) {
  CEF_REQUIRE_UI_THREAD();
  RootedExternalProtocolInvalidate(shell_->NativeWindow());
  RootedPasswordManagerCancelForBrowser(browser->GetIdentifier());
#if defined(ROOTED_HAS_CODEC_HOST)
  RootedCodecBrowserGone(browser->GetIdentifier());
#endif
  shell_->ContentRendererTerminated(browser);
}

void RootedShell::BeforeContentBrowse(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame) {
  CEF_REQUIRE_UI_THREAD();
  if (frame && frame->IsMain()) CancelBrowserImports(browser->GetIdentifier());
  if (ui_router_) ui_router_->OnBeforeBrowse(browser, frame);
}

void RootedShell::ContentRendererTerminated(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  CancelBrowserImports(browser->GetIdentifier());
  if (ui_router_) ui_router_->OnRenderProcessTerminated(browser);
}

CefRefPtr<CefResourceRequestHandler> ContentClient::GetResourceRequestHandler(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request,
    bool is_navigation,
    bool is_download,
    const CefString&,
    bool&) {
  // Runs on the IO thread. Shields returns nullptr when it has nothing to do,
  // which keeps CEF's default network handling untouched.
  if (auto handler = RootedExternalProtocolHandler(request, is_navigation)) return handler;
  return RootedShieldsHandler(browser, frame, request, is_navigation,
                              is_download, shell_, tab_id_);
}

void ContentClient::OnLoadError(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                ErrorCode errorCode,
                                const CefString& errorText,
                                const CefString& failedUrl) {
  CEF_REQUIRE_UI_THREAD();
  if (frame) RootedPasswordManagerLoadFailed(browser, frame, failedUrl.ToString(), errorCode == ERR_ABORTED);
  if (frame && frame->IsMain() && errorCode != ERR_ABORTED) {
    // Ф4: an https-only upgrade that fails falls back to the original http
    // URL once, so a plain-http site is never left on an error page.
    if (RootedShieldsHandleLoadError(frame, failedUrl)) return;
    shell_->OnNavFailed(tab_id_);
    shell_->OnPageError(tab_id_,static_cast<int>(errorCode),errorText.ToString(),failedUrl.ToString());
  }
}

bool ContentClient::OnProcessMessageReceived(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    CefProcessId source_process,
    CefRefPtr<CefProcessMessage> message) {
#if defined(ROOTED_HAS_CODEC_HOST)
  if (RootedCodecBrowserMessage(browser, frame, source_process, message)) return true;
#endif
  if (RootedPasswordManagerBrowserMessage(browser, frame, source_process, message,
      shell_->NativeWindow(), PasswordActiveResolver(shell_->NativeWindow()))) return true;
  return shell_->HandleUiMessage(browser, frame, source_process, message);
}

// ---------------------------------------------------------------------------
// Reusable custom network-error surface.
bool ErrorOverlayClient::OnPreKeyEvent(CefRefPtr<CefBrowser>,const CefKeyEvent& event,CefEventHandle,bool*){CEF_REQUIRE_UI_THREAD();return shell_->HandleGlobalKey(event);}
void ErrorOverlayClient::OnAfterCreated(CefRefPtr<CefBrowser> browser){CEF_REQUIRE_UI_THREAD();shell_->AttachErrorOverlay(browser);RootedApplyUiZoom(browser);}
void ErrorOverlayClient::OnBeforeClose(CefRefPtr<CefBrowser> browser){CEF_REQUIRE_UI_THREAD();shell_->OnErrorOverlayClosed(browser);}
void ErrorOverlayClient::OnLoadEnd(CefRefPtr<CefBrowser> browser,CefRefPtr<CefFrame> frame,int){CEF_REQUIRE_UI_THREAD();if(frame&&frame->IsMain()){RootedApplyUiZoom(browser);shell_->ErrorOverlayReady();}}
bool ErrorOverlayClient::OnProcessMessageReceived(CefRefPtr<CefBrowser> b,CefRefPtr<CefFrame> f,CefProcessId p,CefRefPtr<CefProcessMessage> m){return shell_->HandleUiMessage(b,f,p,m);}

// ---------------------------------------------------------------------------
// ConfirmClient

void ConfirmClient::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  shell_->AttachOverlay(browser);
  RootedApplyUiZoom(browser);
}

void ConfirmClient::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  shell_->OnOverlayClosed(browser);
}

bool ConfirmClient::OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                             CefRefPtr<CefFrame> frame,
                                             CefProcessId source_process,
                                             CefRefPtr<CefProcessMessage> message) {
  return shell_->HandleUiMessage(browser, frame, source_process, message);
}

// ---------------------------------------------------------------------------
// Downloads: everything lands in %USERPROFILE%\Downloads\RootedBrowser.
// Progress is pushed to the chrome UI as a transient "download" event.

std::wstring DownloadsDir() {
  PWSTR downloads = nullptr;
  std::wstring dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr,
                                     &downloads))) {
    dir = std::wstring(downloads) + L"\\RootedBrowser";
    CoTaskMemFree(downloads);
  }
  if (dir.empty()) {
    dir = L"C:\\Downloads\\RootedBrowser";  // last resort
  }
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);  // <filesystem> included
  return dir;
}

void RootedShell::PushDownloadEvent(const std::string& json) {
  // Storage is shared across windows; progress and controls must be shared too.
  auto value=CefParseJSON(json,JSON_PARSER_RFC);
  auto data=value&&value->GetType()==VTYPE_DICTIONARY?value->GetDictionary():nullptr;
  const int active=ActiveDownloads();  // process-wide registry, interrupted rows excluded
  if(data)data->SetInt("active",active);
  const std::string eventJson=data?CefWriteJSON(value,JSON_WRITER_DEFAULT).ToString():json;
  for(const auto& [hwnd,shell]:g_shells){
    if(!shell||shell->closing_)continue;
    shell->PushEvent(eventJson);shell->PushEventTo(shell->downloads_browser_,eventJson);
    for(const auto& tab:shell->tabs_)if(tab.browser&&(tab.url=="rooted://downloads"||tab.url=="rooted://downloads/"||tab.url=="rooted://app/downloads.html"))shell->PushEventTo(tab.browser,eventJson);
    if(active)SetPropW(hwnd,L"RootedDownloadBusy",reinterpret_cast<HANDLE>(1));else RemovePropW(hwnd,L"RootedDownloadBusy");
    if(RootedStorage::Setting("logoMode")=="state")RootedRefreshTaskbarIcon(hwnd);
  }
  if(data&&!data->GetString("state").empty()){
    const std::string state=data->GetString("state");
    RootedAutomationEmit(state=="start"?"download.started":(state=="progress"||state=="paused")?"download.progress":"download.finished",eventJson);
  }
}

void RootedShell::OpenDownload(int id) {
  const std::wstring path = RootedStorage::DownloadPathW(id);
  if (path.empty()) {
    return;
  }
  ::ShellExecuteW(main_window_, L"open", path.c_str(), nullptr, nullptr,
                  SW_SHOWNORMAL);
}

// ---------------------------------------------------------------------------
// MenuClient

void MenuClient::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  shell_->AttachMenu(browser);
  RootedApplyUiZoom(browser);
}

void MenuClient::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  shell_->OnMenuClosed(browser);
}

bool MenuClient::OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                          CefRefPtr<CefFrame> frame,
                                          CefProcessId source_process,
                                          CefRefPtr<CefProcessMessage> message) {
  return shell_->HandleUiMessage(browser, frame, source_process, message);
}

// ---------------------------------------------------------------------------
// SessionClient

void SessionClient::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  shell_->AttachSession(browser);
  RootedApplyUiZoom(browser);
}

void SessionClient::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  shell_->OnSessionClosed(browser);
}

bool SessionClient::OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                            CefRefPtr<CefFrame> frame,
                                            CefProcessId source_process,
                                            CefRefPtr<CefProcessMessage> message) {
  return shell_->HandleUiMessage(browser, frame, source_process, message);
}

// ---------------------------------------------------------------------------
// UiCommandHandler

void UiCommandHandler::OnQueryCanceled(CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame>, int64_t query_id) {
  CEF_REQUIRE_UI_THREAD();
  if (!browser) return;
  auto it = imports_->queries.find({browser->GetIdentifier(), query_id});
  if (it == imports_->queries.end()) return;
  it->second->callback = nullptr;
  RootedImportCancel(it->second->operation);
}

void UiCommandHandler::CancelBrowserImports(int browser_id) {
  CEF_REQUIRE_UI_THREAD();
  for (const auto& [key, entry] : imports_->queries) if (key.first == browser_id) {
    entry->callback = nullptr;
    RootedImportCancel(entry->operation);
  }
  imports_->latest.erase(browser_id);
}

void UiCommandHandler::CancelAllImports() {
  CEF_REQUIRE_UI_THREAD();
  imports_->closing = true;
  for (const auto& [key, entry] : imports_->queries) {
    entry->callback = nullptr;
    RootedImportCancel(entry->operation);
  }
  imports_->latest.clear();
}

bool UiCommandHandler::HandleImport(CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame, int64_t query_id,
    CefRefPtr<CefDictionaryValue> request, CefRefPtr<Callback> callback) {
  const std::string url = frame->GetURL(), cmd = request->GetString("cmd");
  auto active = shell_->ActiveBrowser();
  if (imports_->closing || !browser || !browser->IsValid() || !active || !active->IsSame(browser) ||
      (url != "rooted://import" && url != "rooted://import/" && url != "rooted://app/import.html")) {
    callback->Failure(-3, "Импорт доступен только на активной странице импорта."); return true;
  }
  const int browser_id = browser->GetIdentifier();
  if (cmd == "importCancel" || cmd == "importStatus") {
    auto it = imports_->latest.find(browser_id);
    if (it == imports_->latest.end()) { callback->Failure(-2, "No owned import operation."); return true; }
    if (cmd == "importCancel") {
      if (!it->second->completed) RootedImportCancel(it->second->operation);
      callback->Success("{\"cancelRequested\":true}");
    } else callback->Success(RootedImportReport(it->second->operation));
    return true;
  }
  if (cmd != "importScan" && cmd != "importRun" && cmd != "importBookmarksHtml" && cmd != "importCookieTransfer" && cmd != "importPasswordsCsv") {
    callback->Failure(-2, "Unknown import command."); return true;
  }
  for (const auto& [key, entry] : imports_->queries) if (key.first == browser_id && !entry->completed) {
    callback->Failure(-2, "Wait for the current import or scan to finish."); return true;
  }
  const auto key = std::make_pair(browser_id, query_id);
  const auto state = imports_;
  auto entry = std::make_shared<ImportQuery>(); entry->callback = callback;
  state->queries.emplace(key, entry);
  RootedShell::NoteImportStarted();
  const bool importing = cmd != "importScan";
  // Own only query state, never the handler/shell. The operation completes on UI.
  auto done = [state, entry, key, importing](const std::string& report) {
    if (entry->completed) return;
    entry->completed = true;
    auto reply = entry->callback; entry->callback = nullptr;
    state->queries.erase(key);
    if (importing) RootedShell::NotifyBookmarksChanged();
    if (!state->closing && reply) reply->Success(report);
    RootedShell::NoteImportFinished();
  };
  if (cmd == "importBookmarksHtml" || cmd == "importCookieTransfer" || cmd == "importPasswordsCsv") {
    const HWND owner = shell_->NativeWindow();
    auto* const expected_shell = shell_; // Identity only, never dereference after Show.
    const auto frame_id = frame->GetIdentifier();
    auto current = [state, entry, owner, expected_shell, browser, frame, frame_id, url]() {
      if (state->closing || !entry->callback || !browser->IsValid() || !frame->IsValid()) return false;
      auto* live = RootedShell::ForWindow(owner);
      if (!live || live != expected_shell || !IsWindowVisible(owner)) return false;
      auto active_browser = live->ActiveBrowser();
      auto top = browser->GetMainFrame();
      return active_browser && active_browser->IsSame(browser) && top && top->IsValid() &&
          top->GetIdentifier() == frame_id && frame->GetURL() == url && top->GetURL() == url;
    };
    entry->operation = cmd == "importBookmarksHtml" ? RootedImportBookmarksHtml(owner, done, std::move(current)) :
        RootedImportExternalFile(owner, request, done, std::move(current));
  } else {
    entry->operation = importing ? RootedImportRun(request, done) : RootedImportScanJson(done);
  }
  if (!entry->operation) {
    entry->callback = nullptr; entry->completed = true; state->queries.erase(key);
    RootedShell::NoteImportFinished(); callback->Failure(-2, "Could not start import."); return true;
  }
  if (importing && !state->closing && entry->callback) state->latest[browser_id] = entry;
  return true;
}

// F2 (8.9.9.9): AI tool attachMedia — the browser downloads the media the
// model wants to show, so the chat never hot-links third-party URLs. HTTPS
// only, no cookies or stored credentials (UR_FLAG_ALLOW_STORED_CREDENTIALS
// is deliberately absent), no referrer, no cache, redirects are returned to
// the caller (which re-checks the target), 16 MB and image/video/audio only.
namespace {
constexpr size_t kAiMediaMaxBytes = 16u * 1024u * 1024u;
std::string AiMediaMime(std::string mime) {
  const size_t semi = mime.find(';');
  if (semi != std::string::npos) mime.resize(semi);
  while (!mime.empty() && mime.back() == ' ') mime.pop_back();
  std::transform(mime.begin(), mime.end(), mime.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  static const std::set<std::string> allowed = {
      "image/png", "image/jpeg", "image/gif", "image/webp", "image/avif", "image/bmp",
      "video/mp4", "video/webm", "video/ogg", "video/quicktime",
      "audio/mpeg", "audio/mp4", "audio/aac", "audio/ogg", "audio/wav", "audio/x-wav",
      "audio/webm", "audio/flac"};
  return allowed.count(mime) ? mime : std::string();
}
bool AiMediaHostAllowed(const std::string& url) {
  CefURLParts parts;
  if (!CefParseURL(url, parts)) return false;
  if (CefString(&parts.scheme).ToString() != "https") return false;
  std::string host = CefString(&parts.host).ToString();
  std::transform(host.begin(), host.end(), host.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (host.empty() || host == "localhost" || host.find('[') != std::string::npos ||
      host.find(':') != std::string::npos)
    return false;
  if (host.size() > 6 && host.compare(host.size() - 6, 6, ".local") == 0) return false;
  if (host.size() > 9 && host.compare(host.size() - 9, 9, ".internal") == 0) return false;
  // Private/loopback IPv4 literals: the model must not probe the LAN.
  int a = -1, b = -1, c = -1, d = -1;
  char tail = 0;
  if (std::sscanf(host.c_str(), "%d.%d.%d.%d%c", &a, &b, &c, &d, &tail) == 4) {
    if (a == 10 || a == 127 || a == 0 || (a == 169 && b == 254) ||
        (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) ||
        (a == 100 && b >= 64 && b <= 127) || a >= 224)
      return false;
  }
  return true;
}
class AiMediaFetchClient : public CefURLRequestClient {
 public:
  explicit AiMediaFetchClient(CefRefPtr<CefMessageRouterBrowserSide::Callback> cb)
      : cb_(cb) {}
  void OnRequestComplete(CefRefPtr<CefURLRequest> request) override {
    if (!cb_) return;
    auto cb = cb_;
    cb_ = nullptr;
    if (too_large_) { cb->Failure(413, BrowserLabels()("The media file exceeds 16 MB.", "Медиа больше 16 МБ")); return; }
    CefRefPtr<CefResponse> response = request->GetResponse();
    if (request->GetRequestStatus() != UR_SUCCESS || !response) {
      cb->Failure(502, request->GetRequestStatus() == UR_CANCELED
                           ? BrowserLabels()("The media did not load within 20 seconds.", "Медиа не загрузилось за 20 секунд")
                           : BrowserLabels()("Could not load the media.", "Не удалось загрузить медиа"));
      return;
    }
    const int status = response->GetStatus();
    if (status >= 300 && status < 400) {
      auto d = CefDictionaryValue::Create();
      d->SetString("redirect", response->GetHeaderByName("Location"));
      cb->Success(Json(d));
      return;
    }
    if (status != 200) { cb->Failure(502, BrowserLabels()("Server response: ", "Сервер ответил ") + std::to_string(status)); return; }
    const std::string mime = AiMediaMime(response->GetMimeType().ToString());
    if (mime.empty()) {
      cb->Failure(415, BrowserLabels()("Unsupported type: ", "Тип не поддерживается: ") + response->GetMimeType().ToString());
      return;
    }
    if (body_.empty()) { cb->Failure(502, BrowserLabels()("Empty response.", "Пустой ответ")); return; }
    auto d = CefDictionaryValue::Create();
    d->SetString("mime", mime);
    d->SetInt("bytes", static_cast<int>(body_.size()));
    d->SetString("dataUrl", "data:" + mime + ";base64," +
                                CefBase64Encode(body_.data(), body_.size()).ToString());
    cb->Success(Json(d));
  }
  void OnUploadProgress(CefRefPtr<CefURLRequest>, int64_t, int64_t) override {}
  void OnDownloadProgress(CefRefPtr<CefURLRequest> r, int64_t current, int64_t total) override {
    if (total > static_cast<int64_t>(kAiMediaMaxBytes)) { too_large_ = true; r->Cancel(); }
  }
  void OnDownloadData(CefRefPtr<CefURLRequest> r, const void* data, size_t size) override {
    if (too_large_) return;
    if (size > kAiMediaMaxBytes - body_.size()) { too_large_ = true; r->Cancel(); return; }
    body_.append(static_cast<const char*>(data), size);
  }
  bool GetAuthCredentials(bool, const CefString&, int, const CefString&, const CefString&,
                          CefRefPtr<CefAuthCallback>) override { return false; }

 private:
  static std::string Json(CefRefPtr<CefDictionaryValue> d) {
    auto v = CefValue::Create();
    v->SetDictionary(d);
    return CefWriteJSON(v, JSON_WRITER_DEFAULT).ToString();
  }
  CefRefPtr<CefMessageRouterBrowserSide::Callback> cb_;
  std::string body_;
  bool too_large_ = false;
  IMPLEMENT_REFCOUNTING(AiMediaFetchClient);
};
void AiMediaFetch(const std::string& url,
                  CefRefPtr<CefMessageRouterBrowserSide::Callback> callback) {
  if (url.size() > 4096 || !AiMediaHostAllowed(url)) {
    callback->Failure(-2, BrowserLabels()("Enter a public HTTPS link to the media.", "Нужна публичная https-ссылка на медиа"));
    return;
  }
  auto request = CefRequest::Create();
  request->SetURL(url);
  request->SetMethod("GET");
  request->SetReferrer("", REFERRER_POLICY_NO_REFERRER);
  request->SetFlags(UR_FLAG_DISABLE_CACHE | UR_FLAG_STOP_ON_REDIRECT |
                    UR_FLAG_NO_RETRY_ON_5XX);
  CefRefPtr<CefURLRequest> live =
      CefURLRequest::Create(request, new AiMediaFetchClient(callback), nullptr);
  if (!live) { callback->Failure(502, BrowserLabels()("Could not start the download.", "Не удалось начать загрузку")); return; }
  CefPostDelayedTask(TID_UI, base::BindOnce([](CefRefPtr<CefURLRequest> r) {
    if (r && r->GetRequestStatus() == UR_IO_PENDING) r->Cancel();
  }, live), 20000);
}
}  // namespace

bool UiCommandHandler::OnQuery(CefRefPtr<CefBrowser> browser,
                               CefRefPtr<CefFrame> frame,
                               int64_t query_id,
                               const CefString& request,
                               bool,
                               CefRefPtr<Callback> callback) {
  CEF_REQUIRE_UI_THREAD();
  if(frame&&frame->IsMain()&&!RootedTrustedPage(frame->GetURL().ToString())){auto value=CefParseJSON(request,JSON_PARSER_RFC);auto d=value&&value->GetType()==VTYPE_DICTIONARY?value->GetDictionary():nullptr;if(d&&d->GetString("cmd")=="moduleMediaReport")return RootedModuleV2MediaReport(shell_,browser,d,callback);if(d&&d->GetString("cmd")=="audioVizBands")return shell_->OnPageAudioViz(browser,d,callback);if(d&&d->GetString("cmd")=="modulePageEvent")return RootedModuleExtPageEvent(shell_,browser,d,callback);callback->Failure(-3,"forbidden");return true;}
  // Embedded http(s) frames: only their «audible» flag (module_api_v2.cc
  // InjectFrameAudio), nothing else.
  if(frame&&!frame->IsMain()&&!RootedTrustedPage(frame->GetURL().ToString())){auto value=CefParseJSON(request,JSON_PARSER_RFC);auto d=value&&value->GetType()==VTYPE_DICTIONARY?value->GetDictionary():nullptr;if(d&&d->GetString("cmd")=="frameAudio"&&d->GetType("audible")==VTYPE_BOOL){const int64_t tab=shell_->TabIdForBrowser(browser);if(tab)shell_->OnFrameAudio(tab,frame->GetIdentifier().ToString(),d->GetBool("audible"));callback->Success("{}");return true;}callback->Failure(-3,"forbidden");return true;}
  // Security gate: window.cefQuery() is injected into EVERY renderer context
  // (RootedApp::OnContextCreated has no scheme filter), so without this check
  // any web page could drive the shell — close tabs/windows, navigate, spawn
  // DevTools. Only our rooted:// pages (app/, history, bookmarks, settings)
  // may issue commands; http(s)/file frames are rejected.
  if (!frame || !frame->IsMain() ||
      !RootedTrustedPage(frame->GetURL().ToString())) {
    LOG(WARNING) << "rooted: cefQuery rejected from "
                 << (frame ? frame->GetURL().ToString() : std::string("null frame"));
    callback->Failure(-3, "forbidden");
    return true;
  }
  CefRefPtr<CefValue> parsed = CefParseJSON(request, JSON_PARSER_RFC);
  if (!parsed || parsed->GetType() != VTYPE_DICTIONARY) {
    callback->Failure(-2, "bad request");
    return true;
  }
  CefRefPtr<CefDictionaryValue> dict = parsed->GetDictionary()->Copy(false);
  const std::string cmd = dict->GetString("cmd");

  if (cmd.rfind("omnibox", 0) == 0) return RootedOmniboxQuery(shell_, browser, frame, dict, callback);
  if (cmd.rfind("import", 0) == 0) return HandleImport(browser, frame, query_id, dict, callback);

  if (cmd.rfind("password", 0) == 0) {
    const HWND owner = shell_->NativeWindow();
    return RootedPasswordManagerQuery(browser, frame, dict, callback, owner,
        shell_->IsChrome(browser), [owner]() -> CefRefPtr<CefBrowser> {
          auto* current = RootedShell::ForWindow(owner);
          return current ? current->ActiveBrowser() : nullptr;
        });
  }
  // Settings sections are addressed by fragment (rooted://settings#mcp from
  // the sidebar or the AI setup card): compare the page itself, not the
  // fragment/query, otherwise every MCP call failed with «user-only».
  const auto page_url=[&]{std::string u=frame->GetURL();const auto cut=u.find_first_of("#?");if(cut!=std::string::npos)u.resize(cut);return u;};
  if(cmd.rfind("automation",0)==0){
    const std::string url=page_url();
    if(url!="rooted://automation"&&url!="rooted://automation/"&&
       url!="rooted://app/automation.html"&&url!="rooted://settings"&&
       url!="rooted://settings/"&&url!="rooted://app/settings.html"){
      callback->Failure(-3,"Automation settings are user-only");return true;
    }
    if(RootedAutomationUiQuery(shell_,dict,callback))return true;
  }
  if(cmd.rfind("modules",0)==0||cmd.rfind("module",0)==0||cmd=="skillsList"){
    const std::string url=page_url();
    const bool skill_from_ai=cmd=="skillsList"&&shell_->IsAI(browser)&&
      url=="rooted://app/ai.html";
    if(!skill_from_ai&&url!="rooted://modules"&&url!="rooted://modules/"&&
       url!="rooted://app/modules.html"&&url!="rooted://settings"&&
       url!="rooted://settings/"&&url!="rooted://app/settings.html"){
      callback->Failure(-3,"Module management is user-only");return true;
    }
    if(RootedModulesUiQuery(dict,callback))return true;
  }

  // The assistant's MCP commands (mcpList/mcpTools/mcpCall/mcpSetup…) go to
  // the panel dispatcher, which checks the real AI child + ai.html and calls
  // RootedMcpQuery(from_ai=true). This gate is only for the settings page;
  // it used to reject the AI panel too («MCP settings are user-only» in chat).
  if(cmd.rfind("mcp",0)==0&&shell_->IsAI(browser))return shell_->HandlePanelCommand(browser, frame, dict, callback);
  if(cmd.rfind("mcp",0)==0){
    const std::string url=page_url();
    if((url!="rooted://settings"&&url!="rooted://settings/"&&url.rfind("rooted://app/settings.html",0)!=0)){callback->Failure(-3,"MCP settings are user-only");return true;}
    return RootedMcpQuery(cmd,dict,callback,false,true);
  }
  const bool set_locale = cmd == "setSetting" && dict->GetString("k") == "locale";
  if (set_locale || cmd == "welcomeStatus" || cmd == "welcomeTheme" || cmd == "welcomeDone") {
    const std::string url = page_url();
    const bool welcome = url == RootedUiProfile::kWelcome;
    const bool settings_page = url == "rooted://app/settings.html" ||
        url == "rooted://settings" || url == "rooted://settings/";
    if (shell_->IsAI(browser) || (!welcome && !(set_locale && settings_page))) {
      callback->Failure(-3, "Only from browser settings or setup");
      return true;
    }
    auto& profile = RootedUi();
    if (cmd == "welcomeStatus") {
      callback->Success(std::string("{\"locale\":\"") + profile.locale() +
                        "\",\"pending\":" + (!shell_->incognito() && profile.pending() ? "true}" : "false}"));
      return true;
    }
    const auto active = shell_->ActiveBrowser();
    const HWND window = shell_->NativeWindow();
    if (shell_->incognito() || !active || !active->IsSame(browser) ||
        !window || ::IsIconic(window) || ::GetForegroundWindow() != window ||
        (welcome && !profile.pending())) {
      callback->Failure(-3, "An active non-private window is required");
      return true;
    }
    if (set_locale) {
      if (!profile.SetLocale(dict->GetString("v").ToString())) {
        callback->Failure(-2, "Could not save language");
        return true;
      }
      shell_->SettingsChanged();
      callback->Success(std::string("{\"locale\":\"") + profile.locale() + "\"}");
      return true;
    }
    if (cmd == "welcomeTheme") {
      const std::string theme = dict->GetString("theme");
      if ((theme != "dark" && theme != "light" && theme != "system") ||
          dict->GetType("expectedRevision") != VTYPE_INT || dict->GetInt("expectedRevision") < 0) {
        callback->Failure(-2, "Invalid setup theme");
        return true;
      }
      auto patch = CefDictionaryValue::Create(), appearance = CefDictionaryValue::Create();
      appearance->SetString("theme", theme);
      patch->SetDictionary("appearance", appearance);
      std::string saved, error;
      if (!RootedDesignPatch(patch, dict->GetInt("expectedRevision"), &saved, &error)) {
        callback->Failure(-2, error);
        return true;
      }
      shell_->SettingsChanged();
      callback->Success(saved);
      return true;
    }
    const std::string action = dict->GetString("action");
    if ((action != "import" && action != "skip") || !profile.Complete()) {
      callback->Failure(-2, "Could not finish setup");
      return true;
    }
    // Preserve the installer's optional selection for the existing import
    // page. Opening it never invokes importRun; skipping clears the hint.
    RootedConsumeSetupHandoff();
    if (action == "skip") RootedSetupHandoffClear();
    callback->Success("{\"done\":true}");
    return true;
  }
  // Installer integration: default-browser row in settings and the one-shot
  // first-run handoff on the import page. User pages only, never the AI.
  if(cmd=="defaultBrowserState"||cmd=="defaultBrowserOpen"||cmd=="setupHandoff"||cmd=="setupHandoffDone"){
    const std::string url=page_url();
    const bool settings_page=url=="rooted://settings"||url=="rooted://settings/"||url.rfind("rooted://app/settings.html",0)==0;
    const bool import_page=url=="rooted://import"||url=="rooted://import/"||url.rfind("rooted://app/import.html",0)==0;
    const bool setup=cmd.rfind("setup",0)==0;
    if(shell_->IsAI(browser)||(setup?!import_page:!settings_page)){callback->Failure(-3,"Only from browser pages");return true;}
    if(cmd=="defaultBrowserState"){callback->Success(RootedDefaultBrowserStateJson());return true;}
    if(cmd=="defaultBrowserOpen"){const bool ok=RootedOpenDefaultBrowserSettings();callback->Success(std::string("{\"opened\":")+(ok?"true":"false")+"}");return true;}
    if(cmd=="setupHandoff"){callback->Success(RootedSetupHandoffJson());return true;}
    RootedSetupHandoffClear();callback->Success("{}");return true;
  }
  if(cmd.rfind("notifications",0)==0){
    const std::string url=page_url();
    if(shell_->IsAI(browser)||(url!="rooted://settings"&&url!="rooted://settings/"&&url!="rooted://app/settings.html")){callback->Failure(-3,"Notification settings are user-only");return true;}
    return RootedNotificationSettings(dict,callback);
  }
  // V6.7: команды панели щитов совпадают по префиксу с настройками щитов,
  // поэтому их надо разобрать ДО диспетчера, который их не знает.
  if (cmd=="shieldsToggle" || cmd=="shieldsClose" || cmd=="shieldsChanged") {
    return shell_->HandlePanelCommand(browser, frame, dict, callback);
  }
  if (cmd.rfind("shields",0)==0) {
    // The AI panel may read the shield state, but only the user can change it.
    return RootedShieldsQuery(shell_, dict, callback, shell_->IsAI(browser));
  }
  if (cmd=="sidebarState" || cmd=="sessionInfo" || cmd.rfind("ai",0)==0 || cmd=="toolbarMotionDone" || cmd=="downloadsToggle" || cmd=="downloadsClose" || cmd=="downloadControl") {
    return shell_->HandlePanelCommand(browser, frame, dict, callback);
  }
  if (cmd == "ready") {
    shell_->SendTabsState();
    shell_->SendWinState();shell_->SendAIUnread();
  } else if (cmd == "historyList") {
    callback->Success(
        RootedStorage::HistoryJson(dict->GetString("q"), 1000));
    return true;
  } else if (cmd == "historyClear") {
    RootedStorage::ClearHistory();
    callback->Success("{}");
    return true;
  } else if (cmd == "bookmarksList") {
    callback->Success(RootedStorage::BookmarksJson(dict->GetString("q")));
    return true;
  } else if (cmd == "bookmarkRemove") {
    const bool removed=RootedStorage::RemoveBookmark(dict->GetString("url"));
    RootedShell::NotifyBookmarksChanged();
    callback->Success(std::string("{\"removed\":")+(removed?"true":"false")+",\"starred\":false}");return true;
  } else if (cmd == "bookmarkToggle") {
    const bool starred = RootedStorage::ToggleBookmark(
        dict->GetString("url"), dict->GetString("title"),
        dict->GetString("fav"));
    RootedShell::NotifyBookmarksChanged();  // bars and stars in every window
    callback->Success(std::string("{\"starred\":") +
                      (starred ? "true" : "false") + "}");
    return true;
  } else if (cmd == "debugPush") {
    LOG(WARNING) << "rooted push FAILED in JS: " << dict->GetString("err");
  } else if (cmd == "debugCt") {
    LOG(WARNING) << "rooted debug: url=" << dict->GetString("url")
                 << " contentType=" << dict->GetString("ct")
                 << " html[" << dict->GetString("html") << "]";
  } else if (cmd == "navigate") {
    shell_->Navigate(dict->GetString("url"));
  } else if (cmd == "newTab") {
    shell_->NewTab(dict->GetString("url"), !(dict->HasKey("background") && dict->GetBool("background")));
  } else if (cmd == "closeTab") {
    shell_->CloseTab(dict->GetInt("id"), true);
  } else if (cmd == "activateTab") {
    shell_->ActivateTab(dict->GetInt("id"), !dict->HasKey("focus") || dict->GetBool("focus"));
  } else if (cmd == "tabContextTarget") {
    if(!shell_->IsChrome(browser)){callback->Failure(-3,"Chrome only");return true;}
    shell_->SetTabContextTarget(dict->GetInt("id"));
  } else if (cmd == "tabAudioToggle") {
    if(!shell_->IsChrome(browser)){callback->Failure(-3,"Chrome only");return true;}
    shell_->ToggleTabAudio(dict->GetInt("id"));
  } else if (cmd == "back") {
    shell_->Back();
    shell_->FocusContent();
  } else if (cmd == "forward") {
    shell_->Forward();
    shell_->FocusContent();
  } else if (cmd == "reload") {
    shell_->Reload();
    shell_->FocusContent();
  } else if (cmd == "errorRetry") {
    shell_->RetryPageError();
  } else if (cmd == "stop") {
    shell_->Stop();
    shell_->FocusContent();
  } else if (cmd == "dragWindow") {
    shell_->DragWindow();
  } else if (cmd == "minimize") {
    shell_->Minimize();
  } else if (cmd == "maxOrRestore") {
    shell_->MaxOrRestore();
    shell_->FocusContent();
  } else if (cmd == "closeWindow") {
    shell_->NotePopupAnchor(RootedShell::kAnchorClose, dict);
    shell_->CloseWindow();
  } else if (cmd == "closeYes") {
    shell_->CloseAll();
  } else if (cmd == "closeNo") {
    LOG(INFO) << "rooted: closeNo received";
    shell_->HideCloseConfirm();
  } else if (cmd == "restoreSession") {
    shell_->RestoreSessionFromPrompt();
  } else if (cmd == "discardSession") {
    shell_->DiscardSessionPrompt();
  } else if (cmd == "osrLog") {
    // 8.9.10.16 (OWNER-REQUESTS 0б): page-side OSR diagnostics — presses,
    // clicks and whether requestAnimationFrame still runs (common.js,
    // omnibox-popup.js). rooted://app pages only, bounded per run.
    static int budget = 600;
    const std::string url = frame ? frame->GetURL().ToString() : std::string();
    if (url.rfind("rooted://app/", 0) == 0 && budget-- > 0) RootedOsrLog(dict->GetString("line").ToString().substr(0, 300));
  } else if (cmd == "popupReady") {
    shell_->PopupReady(browser,dict->GetString("page"));
  } else if (cmd == "sessionMotionDone") {
    // 8.9.10.12: end of the OSR strip's hide motion (stale serials ignored).
    shell_->FinishSessionHide(dict->GetInt("serial"));
  } else if (cmd == "openMenu") {
    shell_->ShowMenu();
  } else if (cmd == "menuToggle") {
    shell_->NotePopupAnchor(RootedShell::kAnchorMenu, dict);
    shell_->MenuToggle();
  } else if (cmd == "menuClose") {
    shell_->HideMenu();
  } else if (cmd == "newWindow") {
    shell_->HideMenu();
    shell_->NewWindow();
  } else if (cmd == "newPrivateWindow") {
    shell_->HideMenu();
    shell_->NewPrivateWindow();
  } else if (cmd == "newtabData") {
    callback->Success(RootedStorage::NewtabJson(8));
    return true;
  } else if (cmd == "hotkeysList") {
    callback->Success(RootedHotkeysJson()); return true;
  } else if (cmd == "hotkeysAdd") {
    std::string error;if(!RootedHotkeysAdd(dict->GetString("action"),dict->GetString("keys"),&error)){callback->Failure(-2,error);return true;}callback->Success(RootedHotkeysJson());return true;
  } else if (cmd == "hotkeysRebind") {
    std::string error;if(!RootedHotkeysRebind(dict->GetString("action"),dict->GetString("keys"),&error)){callback->Failure(-2,error);return true;}callback->Success(RootedHotkeysJson());return true;
  } else if (cmd == "hotkeysReset") {
    std::string error;if(dict->GetString("action").empty())RootedHotkeysResetAll();else if(!RootedHotkeysReset(dict->GetString("action"),&error)){callback->Failure(-2,error);return true;}callback->Success(RootedHotkeysJson());return true;
  } else if (cmd == "hotkeysRemove") {
    std::string error;if(!RootedHotkeysRemove(dict->GetString("action"),&error)){callback->Failure(-2,error);return true;}callback->Success(RootedHotkeysJson());return true;
  } else if (cmd == "hotkeysTrigger") {
    std::string error;if(!RootedHotkeysTrigger(shell_,dict->GetString("action"),&error)){callback->Failure(-2,error);return true;}callback->Success("{}");return true;
  } else if (cmd == "downloadsList") {
    callback->Success(shell_->AllDownloadsJson());
    return true;
  } else if (cmd == "openDownload") {
    shell_->OpenDownload(dict->GetInt("id")); callback->Success("{}"); return true;
  } else if (cmd == "downloadRemove") {
    const int result=RootedShell::RemoveDownloadRow(dict->GetInt("id"),dict->GetBool("deleteFile"));callback->Success(result>0?"{\"removed\":true}":result<0?"{\"removed\":false,\"active\":true}":"{\"removed\":false}");return true;
  } else if (cmd == "downloadsClear") {
    RootedShell::ClearDownloadRows(dict->GetBool("deleteFiles"));callback->Success("{}");return true;
  } else if (cmd == "downloadsOpenFolder") {
    ShellExecuteW(shell_->NativeWindow(),L"open",DownloadsDir().c_str(),nullptr,nullptr,SW_SHOWNORMAL);callback->Success("{}");return true;
  } else if (cmd == "downloadShowInFolder") {
    // Round 8: Explorer with the file selected (the popup's folder button).
    auto path=RootedStorage::DownloadPathW(dict->GetInt("id"));
    if(path.empty()||GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES){callback->Failure(-2,"Файл не найден на диске");return true;}
    const std::wstring args=L"/select,\""+path+L"\"";
    ShellExecuteW(shell_->NativeWindow(),L"open",L"explorer.exe",args.c_str(),nullptr,SW_SHOWNORMAL);callback->Success("{}");return true;
  } else if (cmd == "downloadIcon") {
    // Round 8: real Windows file-type icon for the downloads popup rows.
    auto path=RootedStorage::DownloadPathW(dict->GetInt("id"));
    if(path.empty())path=CefString(dict->GetString("name")).ToWString();
    const std::string uri=path.empty()?std::string():RootedFileIconDataUri(path);
    callback->Success("{\"icon\":\""+uri+"\"}");return true;
  } else if (cmd == "downloadCopyPath") {
    auto path=RootedStorage::DownloadPathW(dict->GetInt("id"));if(!path.empty()&&OpenClipboard(shell_->NativeWindow())){EmptyClipboard();auto h=GlobalAlloc(GMEM_MOVEABLE,(path.size()+1)*sizeof(wchar_t));if(h){memcpy(GlobalLock(h),path.c_str(),(path.size()+1)*sizeof(wchar_t));GlobalUnlock(h);SetClipboardData(CF_UNICODETEXT,h);}CloseClipboard();}callback->Success("{}");return true;
  } else if (cmd == "moduleOverridesGet") { callback->Success(RootedModuleV2OverridesJson()); return true;
  } else if (cmd == "moduleOverridesRevertAll") { RootedModuleV2RevertAll(); callback->Success(RootedModuleV2OverridesJson()); return true;
  } else if (cmd == "designGet") {
    callback->Success(RootedDesignJson());
    return true;
  } else if (cmd == "designProfilesGet") {
    callback->Success(RootedDesignProfilesJson());
    return true;
  } else if (cmd == "designSet" || cmd == "designPatch" || cmd == "designReset") {
    // The main RootedTrustedPage gate above is the security boundary. Design
    // writes are intentionally available to every internal page, including the
    // AI panel; public web pages still cannot reach cefQuery commands.
    const int expected=dict->HasKey("expectedRevision")?dict->GetInt("expectedRevision"):-1;
    std::string saved,error; bool ok=false;
    if(cmd=="designReset")ok=RootedDesignReset(expected,&saved,&error);
    else if(cmd=="designPatch")ok=RootedDesignPatch(dict->GetDictionary("patch"),expected,&saved,&error);
    else ok=RootedDesignSave(dict->GetDictionary("design"),expected,&saved,&error);
    if(!ok){callback->Failure(error=="revision-conflict"?-9:-2,error);return true;}
    shell_->SettingsChanged();callback->Success(saved);return true;
  } else if (cmd == "designProfileSave" || cmd == "designProfileRename" ||
             cmd == "designProfileDelete" || cmd == "designProfileActivate") {
    std::string profiles,saved,error; bool ok=false;
    const std::string id=dict->GetString("id"),name=dict->GetString("name");
    if(cmd=="designProfileSave")ok=RootedDesignProfileSave(id,name,dict->GetDictionary("design"),dict->HasKey("expectedRevision")?dict->GetInt("expectedRevision"):-1,&saved,&profiles,&error);
    else if(cmd=="designProfileRename")ok=RootedDesignProfileRename(id,name,&profiles,&error);
    else if(cmd=="designProfileDelete")ok=RootedDesignProfileDelete(id,&profiles,&error);
    else ok=RootedDesignProfileActivate(id,dict->HasKey("expectedRevision")?dict->GetInt("expectedRevision"):-1,&saved,&profiles,&error);
    if(!ok){callback->Failure(error=="revision-conflict"?-9:-2,error);return true;}
    if(cmd=="designProfileActivate"||cmd=="designProfileSave"){
      auto result=CefDictionaryValue::Create();
      auto design_value=CefParseJSON(saved,JSON_PARSER_RFC),profiles_value=CefParseJSON(profiles,JSON_PARSER_RFC);
      result->SetDictionary("design",design_value->GetDictionary());result->SetDictionary("profiles",profiles_value->GetDictionary());
      auto value=CefValue::Create();value->SetDictionary(result);shell_->SettingsChanged();callback->Success(CefWriteJSON(value,JSON_WRITER_DEFAULT));return true;
    }
    callback->Success(profiles);return true;
  } else if (cmd == "appearanceSet") {
    if(!RootedStorage::SetAppearance(dict->GetString("theme"),dict->GetString("accent"))){callback->Failure(-2,BrowserLabels()("Invalid appearance settings.", "Некорректное оформление"));return true;}
    shell_->SettingsChanged();callback->Success("{}");return true;
  } else if (cmd == "settingsData") {
    callback->Success(RootedStorage::SettingsJson());
    return true;
  } else if (cmd == "setSetting") {
    RootedStorage::SetSetting(dict->GetString("k"), dict->GetString("v"));
    shell_->SendTabsState();  // bookmarks bar visibility follows live
    shell_->SettingsChanged();
    callback->Success("{}");
    return true;
  } else if (cmd == "aiMediaFetch") {
    AiMediaFetch(dict->GetString("url").ToString(), callback);
    return true;
  } else if (cmd == "historyRemove") {
    RootedStorage::RemoveVisit(dict->GetString("url"));
    callback->Success("{}");
    return true;
  } else if (cmd == "devtools") {
    shell_->ShowDevTools();
  } else if (cmd == "beginTabDrag") {
    if(!shell_->IsChrome(browser)){callback->Failure(-3,"Chrome only");return true;}
    const bool ok=RootedBeginTabDrag(shell_,dict->GetInt("id"),dict->GetInt("width"),
      dict->GetInt("height"),dict->GetInt("grabX"),dict->GetInt("grabY"));
    callback->Success(ok ? "{\"native\":true}" : "{\"native\":false}");return true;
  } else if (cmd == "cancelTabDrag") {
    if(!shell_->IsChrome(browser)){callback->Failure(-3,"Chrome only");return true;}
    RootedCancelTabDrag(shell_);
  } else if (cmd == "moveTabOut") {
    shell_->MoveTabOut(dict->GetInt("id"), dict->GetInt("x"),
                       dict->GetInt("y"));
  } else if (cmd == "reorderTabs") {
    std::vector<int64_t> order;
    CefRefPtr<CefListValue> list = dict->GetList("order");
    if (!list) { callback->Failure(-2,"order must be an array"); return true; }
    for (size_t i = 0; i < list->GetSize(); ++i) {
      order.push_back(list->GetInt(i));
    }
    shell_->ReorderTabs(order);
  } else {
    callback->Failure(-1, "unknown cmd: " + cmd);
    return true;
  }
  // All UI command acknowledgements are JSON objects, including navigation.
  callback->Success("{}");
  return true;
}

// ---------------------------------------------------------------------------
// RootedShell

int RootedShell::g_aliveWindows = 0;
int RootedShell::g_aliveBrowsers = 0;
std::wstring RootedShell::g_sessionPath;
std::map<HWND, RootedShell*> RootedShell::g_shells;

void RootedShell::RegisterShell(HWND hwnd, RootedShell* shell) {
  g_shells[hwnd] = shell;
}

RootedShell* RootedShell::FindShellForPoint(int screen_x, int screen_y,
                                            RootedShell* exclude) {
  // Only the visible window under the pointer, and only its tab/address zone.
  const POINT p{screen_x,screen_y};
  const HWND hwnd=GetAncestor(WindowFromPoint(p),GA_ROOT);
  auto* target=ForWindow(hwnd);
  if(!target||target==exclude||target->closing_||IsIconic(hwnd))return nullptr;
  POINT q=p;ScreenToClient(hwnd,&q);RECT r{};GetClientRect(hwnd,&r);
  return q.x>=0&&q.x<r.right&&q.y>=0&&q.y<MulDiv(64,RootedUiDpi(hwnd),96)?target:nullptr;
}

RootedShell* RootedShell::OwnerForTab(int64_t id) {
  if(id<=0)return nullptr;
  for(auto [hwnd,s]:g_shells)if(!s->closing_&&s->Find(id)!=s->tabs_.end())return s;
  return nullptr;
}
RootedShell* RootedShell::Primary() {
  for (const auto& [hwnd,shell] : g_shells)
    if (shell && !shell->closing_) return shell;
  return nullptr;
}
int RootedShell::TabIdForBrowser(CefRefPtr<CefBrowser> browser) const{if(!browser)return 0;for(const auto& tab:tabs_)if(tab.browser&&tab.browser->IsSame(browser))return static_cast<int>(tab.id);return 0;}

void RootedShell::NoteImportFinished() {
  CEF_REQUIRE_UI_THREAD();
  if (g_pendingImports > 0) --g_pendingImports;
  // The watchdog covers stalled browser teardown, not accepted durable writes.
  if (g_pendingImports == 0 && !Primary()) RootedArmExitDeadline();
  QuitIfIdle();
}

void RootedShell::CloseAllWindows() {
  std::vector<RootedShell*> live;
  for (const auto& [hwnd,shell] : g_shells)
    if (shell && !shell->closing_) live.push_back(shell);
  for (auto* shell : live) shell->CloseAll();
}
bool RootedShell::ForwardTab(int64_t id) {
  auto* owner=OwnerForTab(id);if(!owner)return false;
  auto browser=owner->BrowserForAI(static_cast<int>(id));
  if(!browser||!browser->GetMainFrame())return false;
  RootedExternalProtocolInvalidate(owner->NativeWindow());
  browser->GoForward();return true;
}
void RootedShell::BroadcastAI(const std::string& json) {
  for(auto [hwnd,s]:g_shells)if(!s->closing_)s->AiEvent(json);
}
void RootedShell::BroadcastAudioViz(const std::string& json) {
  // Loopback frames: the whole browser mix.
  const bool silence = json.find("[]") != std::string::npos;
  const bool tab_mode = AudioVizTabMode();
  int audible_total = 0;
  for (auto [hwnd, s] : g_shells) {
    if (s->closing_) continue;
    for (const auto& t : s->tabs_) if (t.audible && !t.muted) ++audible_total;
  }
  for (auto [hwnd, s] : g_shells) {
    if (s->closing_ || ::IsIconic(hwnd)) continue;
    if (!tab_mode) {
      bool playing = false;
      for (const auto& t : s->tabs_) if (t.audible && !t.muted) { playing = true; break; }
      if (playing || silence) s->PushEvent(json);
      continue;
    }
    // Tab mode: the mix belongs to the active tab only if it is the one
    // sound source of the whole browser, and only while its own page
    // analyser is not delivering (unsupported page / not started yet).
    if (s->PageVizLive()) continue;
    auto active = s->Find(s->active_id_);
    const bool own = active != s->tabs_.end() && active->audible && !active->muted && audible_total == 1;
    if (own || silence) s->PushEvent(json);
  }
}
bool RootedShell::AnyAudibleTab() {
  for (auto [hwnd, s] : g_shells) {
    if (s->closing_) continue;
    for (const auto& t : s->tabs_) if (t.audible && !t.muted) return true;
  }
  return false;
}
bool RootedShell::AudioVizTabMode() { return RootedStorage::Setting("audioVizScope") == "tab"; }
bool RootedShell::AudioLoopbackWanted() {
  if (RootedStorage::Setting("audioVisualizer") == "0") return false;
  if (!AudioVizTabMode()) return AnyAudibleTab();
  int audible_total = 0;
  bool active_single = false;
  for (auto [hwnd, s] : g_shells) {
    if (s->closing_) continue;
    for (const auto& t : s->tabs_) {
      if (!t.audible || t.muted) continue;
      ++audible_total;
      if (t.id == s->active_id_ && !s->PageVizLive()) active_single = true;
    }
  }
  return audible_total == 1 && active_single;
}
bool RootedShell::OnPageAudioViz(CefRefPtr<CefBrowser> browser, CefRefPtr<CefDictionaryValue> request,
                                 CefRefPtr<CefMessageRouterBrowserSide::Callback> callback) {
  CEF_REQUIRE_UI_THREAD();
  const int64_t id = TabIdForBrowser(browser);
  auto bands = request->GetList("bands");
  if (!id || !bands || bands->GetSize() > 64) { callback->Failure(-2, "invalid audio frame"); return true; }
  // Stale frames from a tab that is no longer the tapped active tab are dropped.
  if (id != viz_tap_tab_ || id != active_id_ || !AudioVizTabMode() || RootedStorage::Setting("audioVisualizer") == "0") {
    callback->Success("{}");
    return true;
  }
  const bool was_live = PageVizLive();
  if (request->GetBool("unsupported")) {
    page_viz_tab_ = 0;
    page_viz_time_ = 0;
    RootedAudioVisualizerSetActive(AudioLoopbackWanted());
    callback->Success("{}");
    return true;
  }
  std::string json = "{\"type\":\"audioViz\",\"source\":\"tab\",\"bands\":[";
  for (size_t i = 0; i < bands->GetSize(); ++i) {
    double v = bands->GetType(i) == VTYPE_INT ? bands->GetInt(i) : bands->GetType(i) == VTYPE_DOUBLE ? bands->GetDouble(i) : 0.0;
    if (!(v >= 0.0)) v = 0.0;
    if (v > 1.0) v = 1.0;
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%s%.2f", i ? "," : "", v);
    json += buffer;
  }
  // §4: overall loudness of the page (element volume included) and the
  // Windows volume (mixer slider of ROOTED × device master, mute → 0).
  double level = request->GetType("level") == VTYPE_INT ? request->GetInt("level")
               : request->GetType("level") == VTYPE_DOUBLE ? request->GetDouble("level") : 1.0;
  if (!(level >= 0.0)) level = 0.0;
  if (level > 1.0) level = 1.0;
  char tail[64];
  std::snprintf(tail, sizeof(tail), "],\"level\":%.2f,\"win\":%.2f}", level,
                static_cast<double>(RootedAudioWindowsVolume()));
  json += tail;
  page_viz_tab_ = id;
  page_viz_time_ = ::GetTickCount64();
  if (main_window_ && !::IsIconic(main_window_)) PushEvent(json);
  if (!was_live) RootedAudioVisualizerSetActive(AudioLoopbackWanted());
  callback->Success("{}");
  return true;
}
bool UIClient::OnPreKeyEvent(CefRefPtr<CefBrowser>,const CefKeyEvent& e,CefEventHandle,bool*) {
  return shell_->HandleGlobalKey(e);
}
bool RootedShell::HandleGlobalKey(const CefKeyEvent& e) {
  if(e.type!=KEYEVENT_RAWKEYDOWN)return false;
  if(e.windows_key_code==VK_ESCAPE && browser_fullscreen_ && !content_fullscreen_tab_) {
    browser_fullscreen_=false;ApplyFullscreen();return true;
  }
  return RootedHotkeysHandle(this,e);
}
void ContentClient::OnFullscreenModeChange(CefRefPtr<CefBrowser>,bool enter) {
  CEF_REQUIRE_UI_THREAD();shell_->ContentFullscreen(tab_id_,enter);
}
void RootedShell::ExitContentFullscreen() {
  if(!content_fullscreen_tab_)return;
  auto it=Find(content_fullscreen_tab_);content_fullscreen_tab_=0;
  if(it!=tabs_.end()&&it->browser&&it->browser->GetMainFrame())
    it->browser->GetMainFrame()->ExecuteJavaScript(
      "if(document.fullscreenElement)document.exitFullscreen().catch(()=>{});", "", 0);
  ApplyFullscreen();
}
void RootedShell::ToggleFullscreen() {
  if(content_fullscreen_tab_){browser_fullscreen_=false;ExitContentFullscreen();}
  else{browser_fullscreen_=!browser_fullscreen_;ApplyFullscreen();}
}
void RootedShell::ContentFullscreen(int64_t id,bool enter) {
  if(enter){if(id!=active_id_)return;content_fullscreen_tab_=id;}
  else if(content_fullscreen_tab_==id)content_fullscreen_tab_=0;
  ApplyFullscreen();
}
void RootedShell::ApplyFullscreen() {
  if(!main_window_||closing_)return;
  const bool enter=IsFullscreen();
  if(enter&&!native_fullscreen_) {
    GetWindowPlacement(main_window_,&restored_placement_);
    restored_style_=GetWindowLongPtrW(main_window_,GWL_STYLE);
    native_fullscreen_=true;
    SetWindowLongPtrW(main_window_,GWL_STYLE,restored_style_ & ~WS_OVERLAPPEDWINDOW);
  } else if(!enter&&native_fullscreen_) {
    native_fullscreen_=false;
    SetWindowLongPtrW(main_window_,GWL_STYLE,restored_style_);
    SetWindowPlacement(main_window_,&restored_placement_);
    SetWindowPos(main_window_,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
  }
  if(enter) {
    MONITORINFO mi{sizeof(mi)};
    if(GetMonitorInfoW(MonitorFromWindow(main_window_,MONITOR_DEFAULTTONEAREST),&mi))
      SetWindowPos(main_window_,HWND_TOP,mi.rcMonitor.left,mi.rcMonitor.top,
        mi.rcMonitor.right-mi.rcMonitor.left,mi.rcMonitor.bottom-mi.rcMonitor.top,
        SWP_NOACTIVATE|SWP_FRAMECHANGED);
  }
  RootedRequestDevToolsLayout(this);Layout();
}

void RootedShell::MoveTabOut(int64_t id, int x, int y, bool physical) {
  auto it=Find(id);
  if(!CanDragTab(id)||it==tabs_.end())return;
  const UINT dpi=RootedUiDpi(main_window_);
  POINT p{physical?x:MulDiv(x,dpi,96),physical?y:MulDiv(y,dpi,96)};
  auto* target=FindShellForPoint(p.x,p.y,this);
  if(!target&&tabs_.size()==1){
    // One tab already is one window. Tear it off by moving that window.
    if(IsZoomed(main_window_))ShowWindow(main_window_,SW_RESTORE);
    SetWindowPos(main_window_,HWND_TOP,p.x-MulDiv(80,dpi,96),p.y-MulDiv(16,dpi,96),
      0,0,SWP_NOSIZE|SWP_NOACTIVATE);Layout();return;
  }
  ExitContentFullscreen();
  const bool created=!target;
  if(!target)target=RootedCreateTransferWindow(p);
  if(!target||target->closing_||!target->main_window_)return;
  const auto browser=it->browser;
  const HWND child=browser->GetHost()->GetWindowHandle();
  if(!child||!IsWindow(child)){if(created)target->CloseAll();return;}
  RootedExternalProtocolInvalidate(main_window_);
  RootedExternalProtocolInvalidate(target->main_window_);
  CancelBrowserImports(browser->GetIdentifier());
  RootedPasswordManagerCancelForBrowser(browser->GetIdentifier());
  if (auto current = target->ActiveBrowser()) RootedPasswordManagerCancelForBrowser(current->GetIdentifier());
  // Cancel source-router queries before rebinding the content client.
  if (ui_router_) ui_router_->OnBeforeClose(browser);
  // The page remains the SAME CEF browser: DOM, navigation history, forms,
  // playback and scroll stay alive. No CloseBrowser/LoadURL during a move.
  SetLastError(ERROR_SUCCESS);
  const HWND previousParent=SetParent(child,target->main_window_);
  if(!previousParent&&GetLastError()!=ERROR_SUCCESS){if(created)target->CloseAll();return;}
  if(auto current=target->ActiveBrowser())ShowWindow(current->GetHost()->GetWindowHandle(),SW_HIDE);
  const bool wasActive=id==active_id_;
  const int64_t nextId=id; // Transfer ownership, not identity.
  it->id=nextId;it->client->Rebind(target,nextId);
  target->tabs_.splice(target->tabs_.end(),tabs_,it);
  target->active_id_=nextId;
  RootedTransferDevTools(this,target,browser->GetIdentifier());
  // The browser and tab id are unchanged: tasks in other windows remain valid.
  if(wasActive)active_id_=tabs_.empty()?0:tabs_.front().id;
  const bool closeEmptySource=tabs_.empty();
  if(auto current=ActiveBrowser())ShowWindow(current->GetHost()->GetWindowHandle(),SW_SHOWNOACTIVATE);
  Layout();SendTabsState();
  ShowWindow(child,SW_SHOWNOACTIVATE);target->Layout();target->SendTabsState();
  SetForegroundWindow(target->main_window_);browser->GetHost()->SetFocus(true);
  if(closeEmptySource)CloseAll(); // Only after successful adoption; no replacement NTP.
}

void RootedShell::NewWindowWithUrl(const std::string& url) {
  if (!main_window_) {
    return;
  }
  static const ULONG_PTR kMagic = 0x524F4F54;  // matches rooted_main.cc
  const std::wstring payload = L"url|" + CefString(url).ToWString();
  COPYDATASTRUCT cds;
  cds.dwData = kMagic;
  cds.cbData = static_cast<DWORD>((payload.size() + 1) * sizeof(wchar_t));
  cds.lpData = (PVOID)payload.c_str();
  ::SendMessageTimeoutW(main_window_, WM_COPYDATA, 0, (LPARAM)&cds,
                        SMTO_NORMAL, 2000, nullptr);
}

void RootedShell::SetSessionPath(std::wstring path) {
  g_sessionPath = std::move(path);
}

void RootedShell::SaveSession() {
  if (g_sessionPath.empty()) {
    return;
  }
  std::string json = "{\"tabs\":[";
  bool first = true;
  for (const Tab& tab : tabs_) {
    if (tab.url.empty() || RootedUiProfile::IsWelcomeUrl(tab.url) ||
        tab.url.rfind("rooted://app/newtab.html", 0) == 0) {
      continue;  // blank pages are not worth restoring
    }
    if (!first) {
      json += ",";
    }
    first = false;
    json += "\"" + EscapeJson(tab.url) + "\"";
  }
  json += "]}";
  std::ofstream f(g_sessionPath, std::ios::binary | std::ios::trunc);
  if (f) {
    f << json;
  }
}

std::vector<std::string> RootedShell::LoadSavedSession() {
  std::vector<std::string> urls;
  if (g_sessionPath.empty()) {
    return urls;
  }
  std::ifstream f(g_sessionPath, std::ios::binary);
  if (!f) {
    return urls;
  }
  std::string data((std::istreambuf_iterator<char>(f)),
                   std::istreambuf_iterator<char>());
  CefRefPtr<CefValue> parsed = CefParseJSON(data, JSON_PARSER_RFC);
  if (!parsed || parsed->GetType() != VTYPE_DICTIONARY) {
    return urls;
  }
  CefRefPtr<CefListValue> tabs = parsed->GetDictionary()->GetList("tabs");
  if (!tabs) {
    return urls;
  }
  for (size_t i = 0; i < tabs->GetSize(); ++i) {
    std::string url = tabs->GetString(i);
    if (!url.empty() && !RootedUiProfile::IsWelcomeUrl(url)) {
      urls.push_back(url);
    }
  }
  return urls;
}

// ---------------------------------------------------------------------------
// Startup session prompt — ask the user before reopening the previous run.

namespace {
// Up to four distinct hosts for the restore bar ("github.com, habr.com и ещё 3").
// Percent-encoded so the query stays a single, inert parameter.
std::string SessionHostsParam(const std::vector<std::string>& urls) {
  std::vector<std::string> hosts;
  for (const auto& url : urls) {
    CefURLParts parts;
    if (!CefParseURL(url, parts)) continue;
    std::string host = CefString(&parts.host).ToString();
    // rooted://app/newtab.html is the placeholder tab, not a site.
    if (CefString(&parts.scheme).ToString() == "rooted" && host == "app") continue;
    if (host.rfind("www.", 0) == 0) host = host.substr(4);
    if (host.empty() || host.size() > 80 ||
        std::find(hosts.begin(), hosts.end(), host) != hosts.end()) continue;
    hosts.push_back(host);
    if (hosts.size() >= 4) break;
  }
  std::string out;
  for (const auto& host : hosts) {
    if (!out.empty()) out += ',';
    for (const unsigned char ch : host) {
      if (std::isalnum(ch) || ch == '.' || ch == '-') { out += static_cast<char>(ch); continue; }
      char buf[4];
      snprintf(buf, sizeof(buf), "%%%02X", ch);
      out += buf;
    }
  }
  return out;
}
}  // namespace

void RootedShell::PromptRestoreSession(std::vector<std::string> urls) {
  if (closing_ || urls.empty()) {
    return;
  }
  pending_session_ = std::move(urls);
  session_placeholder_tab_id_=(tabs_.size()==1)?active_id_:0;
  ShowSessionPrompt();
}

CefRect RootedShell::SessionRect() const {
  // A small DPI-scaled gap separates the banner from chrome and page edges.
  // Keep the native child rectangular: CSS owns the soft card outline.
  const UINT dpi=main_window_?RootedUiDpi(main_window_):96;RECT rc{};if(main_window_)::GetClientRect(main_window_,&rc);
  const RootedDesignGeometry design=RootedDesignCurrentGeometry();
  const CefRect chrome=ChromeRect();
  const bool vertical=design.tabs_position=="left"||design.tabs_position=="right";
  const int left=vertical&&design.tabs_position=="left"?chrome.width:0;
  const int right=vertical&&design.tabs_position=="right"?chrome.x:static_cast<int>(rc.right);
  const int h=::MulDiv(68,static_cast<int>(dpi),96);
  const int gap=::MulDiv(8,static_cast<int>(dpi),96);
  const int inset=(std::min)(gap,(std::max)(0,(right-left-1)/2));
  // 8.9.10.13 (OSR-PLAN stage 0): tabs at the bottom — the strip rises above the chrome.
  if(design.tabs_position=="bottom")return CefRect(left+inset,(std::max)(0,chrome.y-gap-h),(std::max)(1,right-left-2*inset),h);
  return CefRect(left+inset,ToolbarH()+gap,(std::max)(1,right-left-2*inset),h);
}
int RootedShell::SessionMotionY(const CefRect& r) const{
  // 0 = tucked behind the toolbar, 1 = docked under it. No overshoot: moving
  // past the rest position would open a gap under the toolbar.
  const double p=(std::max)(0.0,(std::min)(1.0,session_motion_progress_));
  const int closed=r.y-r.height;
  return closed+static_cast<int>(std::llround((r.y-closed)*p));
}
// BUGS-r8955 §15: a tab browser raised with HWND_TOP sat ABOVE the AI panel
// until the next Layout() re-raised the panel. Its stale full-width surface
// (a fresh page paints the default theme colour first) covered the chat for a
// composition frame — the "random default-theme flash" whenever the agent
// opened, activated or closed a tab mid-task. Content now goes directly under
// the panel, so the panel is never covered, not even for one frame.
void RootedShell::RaiseContent(HWND hwnd){
  if(!hwnd)return;
  HWND after=HWND_TOP;
  if(ai_browser_&&(ai_visible_||ai_motion_active_))if(HWND ai=ai_browser_->GetHost()->GetWindowHandle();ai&&ai!=hwnd&&::IsWindowVisible(ai))after=ai;
  ::SetWindowPos(hwnd,after,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
}
void RootedShell::StackSessionWindow(){
  // Page < bar < toolbar: the bar slides out from under the toolbar instead
  // of across it. Layout() raises popups (menu, omnibox, downloads) after
  // this, so they stay above both.
  if(!session_browser_)return;
  ::SetWindowPos(SessionHwnd(),HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
}
HWND RootedShell::SessionHwnd() const{
  if(session_osr_)return session_osr_->hwnd();
  return session_browser_?session_browser_->GetHost()->GetWindowHandle():nullptr;
}
CefRect RootedShell::SessionOsrRect() const{
  // 8.9.10.12: the OSR window spans the bar plus transparent margins: the
  // 8px gap above it (up to the toolbar edge, where the "seam" lights up)
  // and 56px below for the glow. session.html (?osr=1) places the bar at
  // top 8 / height 68 of 132 units, so it lands exactly on SessionRect().
  const UINT dpi=main_window_?RootedUiDpi(main_window_):96;
  const CefRect r=SessionRect();
  const int gap=::MulDiv(8,static_cast<int>(dpi),96);
  const int below=::MulDiv(56,static_cast<int>(dpi),96);
  // 8.9.10.13: dir=up mirrors it — glow above, the seam on the chrome edge below.
  if(RootedDesignCurrentGeometry().tabs_position=="bottom")return CefRect(r.x-gap,r.y-below,r.width+2*gap,below+r.height+gap);
  return CefRect(r.x-gap,r.y-gap,r.width+2*gap,gap+r.height+below);
}
void RootedShell::FinishSessionHide(int serial){
  // The page reports the end of its hide motion (sessionMotionDone) or the
  // safety timeout fires; a newer show/hide makes an old serial stale.
  if(!session_osr_||serial!=session_hide_serial_||session_visible_)return;
  session_motion_active_=false;session_motion_progress_=0;
  session_osr_->Show(false);
  Layout();
}
void RootedShell::PositionSessionWindow(){
  if(!session_browser_||!main_window_)return;
  if(session_osr_){const CefRect o=SessionOsrRect();session_osr_->SetBounds(o,SessionRect(),RootedDesignCurrentGeometry().tabs_position=="bottom");return;}
  const auto r=SessionRect();const auto hwnd=session_browser_->GetHost()->GetWindowHandle();
  // The native child owns the slide: Chromium cannot move its own window, and
  // an opaque child parked at the final rect kept painting a dark card after
  // the web layer had faded, which is what looked like "no animation".
  // 8.9.9.4: a square child of the browser window again (r8 hotfix 7 made it
  // an owned DWM-rounded popup, which showed up before the browser on start /
  // restore). It stays at its rect and the page animates in/out (body.banner-in).
  // Уход (Восстановить / Не нужно / Esc): окно сворачивается к своему верхнему
  // краю, а полоса в странице прижата к низу окна (common.css banner-out) —
  // она уезжает вверх под край и гаснет. Открытие не меняется.
  // 8.9.10.6 (owner): like the other chrome popups the window keeps its full
  // size and the reveal is a window region growing from its top edge
  // (RootedRevealClip, vertical). No per-frame resize, no content reflow.
  ::SetWindowPos(hwnd,nullptr,r.x,r.y,r.width,r.height,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOSENDCHANGING);
}
void RootedShell::BeginSessionMotion(bool show){
  if(!session_browser_||!session_ready_)return;
  // r8955: a docked bar does not dim the page, so no sessionShade events.
  // 8.9.10.6: same reveal, curves and default duration as menu / downloads.
  session_motion_duration_=220;
  auto design=RootedDesignDocument();
  auto scopes=design?design->GetDictionary("scopes"):nullptr;
  auto scope=scopes?scopes->GetDictionary("session"):nullptr;
  auto motion=scope?scope->GetDictionary("panelMotion"):nullptr;
  if(motion){
    if(motion->HasKey("duration"))session_motion_duration_=(std::max)(0,(std::min)(3000,motion->GetInt("duration")));
    if(motion->GetString("mode")=="none")session_motion_duration_=0;
  }
  if(MotionDelay()==0)session_motion_duration_=0;
  if(session_osr_){
    // 8.9.10.12 OSR: the page (session.html ?osr=1) runs its own motion —
    // orb -> strip -> content and back — on Chromium's compositor, paced by
    // vsync. 8.9.10.13: the same effect API as the popups (PopupEffect
    // "session": setting «Анимация панелей и меню» + scopes.session.panelMotion):
    // genie (default) = that orb motion, its duration scaled by
    // panelMotion.duration; fade / slide / custom keyframes = the native
    // engine on the frozen strip (RootedSessionOsr::Animate); none = instant.
    rooted::osr::Timing timing;const auto effect=PopupEffect("session",&timing);
    const bool instant=effect==rooted::osr::Effect::kNone||MotionDelay()==0;
    const bool native=!instant&&effect!=rooted::osr::Effect::kGenie;
    int orb_ms=0;  // 0 = the demo's timeline (open 900 / close 940 ms)
    if(motion&&(motion->GetType("duration")==VTYPE_INT||motion->GetType("duration")==VTYPE_DOUBLE))
      orb_ms=(std::max)(0,(std::min)(3000,static_cast<int>(std::lround(motion->GetType("duration")==VTYPE_INT?motion->GetInt("duration"):motion->GetDouble("duration")))));
    const std::string orb=orb_ms>0?",\"duration\":"+std::to_string(orb_ms):std::string();
    session_visible_=show;KillTimer(main_window_,0x524F);
    if(show){
      ++session_hide_serial_;  // cancels a pending FinishSessionHide
      session_motion_active_=false;session_motion_progress_=1;
      PositionSessionWindow();Layout();
      // Native effects play on the strip at rest: the page jumps there at once.
      PushEventTo(session_browser_,std::string("{\"type\":\"panelMotion\",\"show\":true,\"owner\":\"native\",\"osr\":true,\"instant\":")+(instant||native?"true":"false")+orb+"}");
      session_osr_->Animate(true,native?effect:rooted::osr::Effect::kNone,timing);
      ::SetFocus(session_osr_->hwnd());
      return;
    }
    const int serial=++session_hide_serial_;
    const HWND main=main_window_;
    if(native){
      session_motion_active_=true;session_motion_progress_=1;
      session_osr_->Animate(false,effect,timing,[main,serial](){if(auto* sh=RootedShell::ForWindow(main))sh->FinishSessionHide(serial);});
      CefPostDelayedTask(TID_UI,base::BindOnce([](HWND w,int s){if(auto* sh=RootedShell::ForWindow(w))sh->FinishSessionHide(s);},main,serial),(std::max)(1400,timing.close_ms+800));
      return;
    }
    PushEventTo(session_browser_,"{\"type\":\"panelMotion\",\"show\":false,\"owner\":\"native\",\"osr\":true,\"instant\":"+std::string(instant?"true":"false")+",\"serial\":"+std::to_string(serial)+orb+"}");
    if(instant){FinishSessionHide(serial);return;}
    session_motion_active_=true;session_motion_duration_=960;session_motion_progress_=1;
    // Safety net: a page that never answers must not leave the strip on screen.
    CefPostDelayedTask(TID_UI,base::BindOnce([](HWND w,int s){if(auto* sh=RootedShell::ForWindow(w))sh->FinishSessionHide(s);},main,serial),orb_ms>0?(std::max)(1400,::MulDiv(940,orb_ms,900)+500):1400);
    return;
  }
  session_motion_from_=session_motion_progress_;session_motion_to_=show?1.0:0.0;session_motion_started_=GetTickCount64();
  session_motion_active_=session_motion_duration_>0;session_visible_=show;
  PushEventTo(session_browser_,show?"{\"type\":\"panelMotion\",\"show\":true,\"owner\":\"native\"}":"{\"type\":\"panelMotion\",\"show\":false,\"owner\":\"native\"}");
  HWND hwnd=session_browser_->GetHost()->GetWindowHandle();
  if(!session_motion_active_){
    session_motion_progress_=session_motion_to_;KillTimer(main_window_,0x524F);PositionSessionWindow();
    RootedRevealClip(hwnd,session_motion_progress_,true,RootedUiDpi(main_window_),session_clip_,0,true);
    if(show)Layout();
    ::ShowWindow(hwnd,show?SW_SHOWNOACTIVATE:SW_HIDE);return;
  }
  PositionSessionWindow();
  RootedRevealClip(hwnd,session_motion_progress_,false,RootedUiDpi(main_window_),session_clip_,0,true);  // clip before showing
  if(show){Layout();::ShowWindow(hwnd,SW_SHOWNOACTIVATE);}
  SetTimer(main_window_,0x524F,16,nullptr);
}
void RootedShell::TickSessionMotion(){
  if(!session_motion_active_||!session_browser_||session_osr_)return;
  const double span=(std::max)(.001,std::abs(session_motion_to_-session_motion_from_));
  const ULONGLONG now=GetTickCount64();double t=now<session_motion_started_?0.0:(now-session_motion_started_)/((double)(std::max)(1,session_motion_duration_)*span);
  t=(std::max)(0.0,(std::min)(1.0,t));
  session_motion_progress_=session_motion_from_+(session_motion_to_-session_motion_from_)*RootedRevealEase(t,session_motion_to_>session_motion_from_);
  HWND hwnd=session_browser_->GetHost()->GetWindowHandle();
  if(t>=1){session_motion_progress_=session_motion_to_;session_motion_active_=false;KillTimer(main_window_,0x524F);}
  RootedRevealClip(hwnd,session_motion_progress_,!session_motion_active_,RootedUiDpi(main_window_),session_clip_,0,true);
  if(!session_motion_active_&&session_motion_to_<=0)::ShowWindow(hwnd,SW_HIDE);
}
void RootedShell::ShowSessionPrompt() {
  if(closing_||pending_session_.empty())return;session_visible_=true;
  if(session_browser_){BeginSessionMotion(true);return;}
  if(session_creating_)return;session_creating_=true;const CefRect rect=SessionRect();CefWindowInfo wi;CefBrowserSettings bs;std::string url="rooted://app/session.html?count="+std::to_string(pending_session_.size())+"&hosts="+SessionHostsParam(pending_session_);
  // 8.9.10.12: windowless (OSR) strip in a per-pixel-alpha layered child;
  // the windowed child stays as the fallback (session-osr-off kill switch).
  CefRefPtr<RootedSessionOsr> osr=RootedSessionOsr::Create(main_window_);  // null: osr-off / session-osr-off / no window
  if(osr){
    wi.SetAsWindowless(osr->hwnd());wi.external_begin_frame_enabled=true;wi.runtime_style=CEF_RUNTIME_STYLE_ALLOY;
    bs.windowless_frame_rate=osr->FrameRate();bs.background_color=CefColorSetARGB(0,0,0,0);url+="&osr=1";if(RootedDesignCurrentGeometry().tabs_position=="bottom")url+="&dir=up";
    const CefRect o=SessionOsrRect();osr->SetBounds(o,SessionRect(),RootedDesignCurrentGeometry().tabs_position=="bottom");
  }else{RootedPopupWindowInfo(wi,main_window_,rect,false);bs.background_color=RootedThemeSurfaceArgb("session");}
  session_osr_=osr;
  if(CefBrowserHost::CreateBrowser(wi,new SessionClient(this,osr),url,bs,nullptr,nullptr))NoteBrowserCreated();
  else{session_creating_=false;if(session_osr_){session_osr_->Detach();session_osr_=nullptr;}}
}
void RootedShell::HideSessionPrompt(){if(!session_browser_)return;session_visible_=false;RootedRequestDevToolsLayout(this);BeginSessionMotion(false);FocusContent();}
void RootedShell::AttachSession(CefRefPtr<CefBrowser> browser){CEF_REQUIRE_UI_THREAD();if(closing_){CefPostDelayedTask(TID_UI,base::BindOnce(&CloseBrowserDeferred,browser),300);return;}session_browser_=browser;session_creating_=false;session_ready_=false;session_clip_[0]=session_clip_[1]=session_clip_[2]=session_clip_[3]=-1;if(session_osr_){session_osr_->Attach(browser);session_osr_->Show(false);}else{RootedPopupRound(browser->GetHost()->GetWindowHandle());::ShowWindow(browser->GetHost()->GetWindowHandle(),SW_HIDE);}Layout();}

void RootedShell::OnSessionClosed(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  if (ui_router_) {
    ui_router_->OnBeforeClose(browser);
  }
  session_browser_ = nullptr;
  if(session_osr_){session_osr_->Detach();session_osr_=nullptr;}++session_hide_serial_;
  session_visible_=false;session_ready_=false;session_motion_active_=false;session_clip_[0]=session_clip_[1]=session_clip_[2]=session_clip_[3]=-1;RootedRequestDevToolsLayout(this);
  NoteBrowserClosed();
}

namespace {
// Browser creation blocks the UI thread. Restoring tabs while the session
// sheet is still leaving starves the motion timer and the animation dies
// mid-flight, so the heavy work waits until the sheet is off screen.
void RestoreSessionTabsDeferred(RootedShell* shell,
                               std::vector<std::string> urls,
                               int64_t placeholder) {
  if (shell) shell->RestoreSessionTabs(std::move(urls), placeholder);
}
}  // namespace

void RootedShell::RestoreSessionFromPrompt() {
  auto urls = std::move(pending_session_);
  pending_session_.clear();
  const int64_t placeholder=session_placeholder_tab_id_;session_placeholder_tab_id_=0;
  HideSessionPrompt();
  const int delay=session_motion_active_?session_motion_duration_+24:0;
  if(delay<=0){RestoreSessionTabs(std::move(urls),placeholder);return;}
  CefPostDelayedTask(TID_UI,base::BindOnce(&RestoreSessionTabsDeferred,this,std::move(urls),placeholder),delay);
}

void RootedShell::RestoreSessionTabs(std::vector<std::string> urls,int64_t placeholder) {
  CEF_REQUIRE_UI_THREAD();
  if(closing_)return;
  const size_t before=tabs_.size();
  for(auto&u:urls)if(!u.empty())NewTab(u);
  auto seed_it=tabs_.begin();std::advance(seed_it,(std::min)(before,tabs_.size()));
  for(auto it=seed_it;it!=tabs_.end();++it)it->seed=true;
  auto placeholder_it=Find(placeholder);
  if(placeholder&&placeholder_it!=tabs_.end()&&tabs_.size()>1&&
     (placeholder_it->url.empty()||placeholder_it->url=="about:blank"||placeholder_it->url.find("newtab.html")!=std::string::npos))CloseTab(placeholder);
  if(tabs_.empty())NewTab("");
}

void RootedShell::DiscardSessionPrompt() {
  pending_session_.clear();session_placeholder_tab_id_=0;
  HideSessionPrompt();
}

// DevTools opens in its own popup window. The minimal handler keeps DevTools
// behaving itself without pulling the rest of the shell into that browser.
int RootedShell::ToolbarH() const {
  // CSS metrics come from the validated Rooted Design document. In vertical
  // mode the top inset is zero; ChromeRect() supplies the side inset instead.
  const RootedDesignGeometry design=RootedDesignCurrentGeometry();
  if(design.tabs_position!="top")return 0;
  return ChromeBandH();
}
int RootedShell::ChromeBandH() const {
  const RootedDesignGeometry design=RootedDesignCurrentGeometry();
  const int css=design.tab_height+design.toolbar_height+
    (RootedStorage::Setting("showBar")=="0"?0:design.bookmarks_height);
  const UINT dpi=main_window_?RootedUiDpi(main_window_):96;
  return ::MulDiv(css,static_cast<int>(dpi),96);
}
CefRect RootedShell::ContentRect() const {
  RECT rc{};if(main_window_)::GetClientRect(main_window_,&rc);
  const RootedDesignGeometry design=RootedDesignCurrentGeometry();
  const CefRect chrome=ChromeRect();
  int x=0,y=0,right=rc.right,bottom=rc.bottom;
  if(design.tabs_position=="left")x=chrome.width;
  else if(design.tabs_position=="right")right=chrome.x;
  else if(design.tabs_position=="bottom")bottom=chrome.y;
  else y=chrome.height;
  return CefRect(x,y,(std::max)(0,right-x),(std::max)(0,bottom-y));
}

CefRect RootedShell::ChromeRect() const {
  RECT rc{};if(main_window_)::GetClientRect(main_window_,&rc);
  const RootedDesignGeometry design=RootedDesignCurrentGeometry();
  if(design.tabs_position=="top")return CefRect(0,0,rc.right,ToolbarH());
  if(design.tabs_position=="bottom"){const int band=(std::min)(static_cast<int>(rc.bottom),ChromeBandH());return CefRect(0,rc.bottom-band,rc.right,band);}
  const UINT dpi=main_window_?RootedUiDpi(main_window_):96;
  const int width=(std::min)(static_cast<int>(rc.right),
    ::MulDiv(design.chrome_width,static_cast<int>(dpi),96));
  return CefRect(design.tabs_position=="right"?rc.right-width:0,0,width,rc.bottom);
}

void RootedShell::SetIncognito(bool incognito) {
  incognito_ = incognito;
  if (!incognito_ || private_context_) return;
  // Empty cache_path = Chromium's off-the-record context: cookies, cache,
  // localStorage and IndexedDB live in memory and vanish with the window.
  CefRequestContextSettings settings;
  private_context_ = CefRequestContext::CreateContext(settings, nullptr);
  // rooted:// pages (new tab, settings) must work in the private context too.
  if (private_context_)
    private_context_->RegisterSchemeHandlerFactory("rooted", "", new UiSchemeFactory(ExeDirW() + L"\\ui"));
}

void RootedShell::Init(HWND main_window) {
  NoteWindowOpened();
  RootedCancelExitDeadline();
  AiWindowOpened();
  main_window_ = main_window;
  RegisterShell(main_window_, this);
  RootedTelegramControlSync(main_window_); // Enabled control also works before the AI panel is opened.
  RootedExternalProtocolRegisterWindow(main_window_);

  CefMessageRouterConfig config;
  ui_router_ = CefMessageRouterBrowserSide::Create(config);
  ui_handler_ = new UiCommandHandler(this);
  ui_router_->AddHandler(ui_handler_, false);

  RECT rc;
  ::GetClientRect(main_window_, &rc);
  CefWindowInfo window_info;
  window_info.SetAsChild(main_window_, ChromeRect());
  // Alloy style: pure content layer, no Chrome tab strip/toolbar — the chrome
  // UI is our own rooted://app HTML page.
  window_info.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
  CefBrowserSettings settings;
  settings.background_color = RootedThemeSurfaceArgb();
  if(CefBrowserHost::CreateBrowser(window_info, new UIClient(this),
                                incognito_ ? "rooted://app/index.html?private=1" : "rooted://app/index.html", settings, nullptr,
                                nullptr)) NoteBrowserCreated();
}

// 8.9.10.2: rounded region of a floating AI card, visible rows only. Each row
// is one rectangle inset by rooted::AICornerInset, so the four corners step
// the same way and follow the CSS border-radius of the card (r = 0: a plain cut).
HRGN RootedRoundRegion(int w,int h,int r,int visible_h) {
  if(w<=0||h<=0)return nullptr;
  r=(std::max)(0,(std::min)(r,(std::min)(w,h)/2));
  const int vh=(std::max)(0,(std::min)(visible_h,h));
  std::vector<RECT> rows;
  const auto add=[&](int y0,int y1,int inset){
    if(y1<=y0)return;
    if(!rows.empty()&&rows.back().left==inset&&rows.back().bottom==y0){rows.back().bottom=y1;return;}
    rows.push_back(RECT{inset,y0,w-inset,y1});
  };
  int y=0;
  for(;y<(std::min)(r,vh);++y)add(y,y+1,rooted::AICornerInset(r,y));
  const int mid=(std::min)(vh,h-r);
  if(mid>y){add(y,mid,0);y=mid;}
  for(;y<vh;++y)add(y,y+1,rooted::AICornerInset(r,h-1-y));
  if(rows.empty())return CreateRectRgn(0,0,0,0);
  std::vector<char> data(sizeof(RGNDATAHEADER)+rows.size()*sizeof(RECT));
  auto* rd=reinterpret_cast<RGNDATA*>(data.data());
  rd->rdh.dwSize=sizeof(RGNDATAHEADER);rd->rdh.iType=RDH_RECTANGLES;
  rd->rdh.nCount=static_cast<DWORD>(rows.size());rd->rdh.nRgnSize=static_cast<DWORD>(rows.size()*sizeof(RECT));
  rd->rdh.rcBound=RECT{0,0,w,vh};
  memcpy(rd->Buffer,rows.data(),rows.size()*sizeof(RECT));
  return ExtCreateRegion(nullptr,static_cast<DWORD>(data.size()),rd);
}

void RootedShell::Layout() {
  if (!main_window_ || !::IsWindow(main_window_)) return;
  RECT rc; ::GetClientRect(main_window_, &rc);
  const bool fullscreen=IsFullscreen();
  const int w=rc.right,h=rc.bottom;
  const RootedDesignGeometry design=RootedDesignCurrentGeometry();
  const bool bottom_band=!fullscreen&&design.tabs_position=="bottom";
  const bool vertical=!fullscreen&&design.tabs_position!="top"&&!bottom_band;
  const CefRect chrome=ChromeRect();
  const int top=fullscreen?0:(vertical||bottom_band?0:chrome.height);
  const int content_bottom=bottom_band?chrome.y:h;
  const int content_left=vertical&&design.tabs_position=="left"?chrome.width:0;
  const int content_right=vertical&&design.tabs_position=="right"?chrome.x:w;
  const int zoomed = ::IsZoomed(main_window_) ? 1 : 0;
  if (zoomed != last_zoom_) { last_zoom_ = zoomed; SendWinState(); }
  const int available=(std::max)(0,content_right-content_left);
  const int min_content=::MulDiv(320,RootedUiDpi(main_window_),96);
  const int max_panel=(std::max)(0,available-min_content);
  const bool show_ai = (ai_visible_ || ai_motion_active_) && !fullscreen;
  const int panel_target=(std::min)(::MulDiv(ai_width_,RootedUiDpi(main_window_),96),max_panel);
  // AI-CHAT-STYLES-PLAN §10: «Вид ИИ-чата» decides the window shape. Only the
  // dock («Базовый») takes width from the page; a floating card and an overlay
  // lie over the full-width page.
  const rooted::AIPanelLayout ai_layout=rooted::AIPanelLayoutFor(RootedStorage::Setting("aiChatStyle"));
  const bool ai_dock=ai_layout.mode==rooted::kAIPanelDock;
  const double ai_progress=(std::max)(0.0,(std::min)(1.0,ai_motion_progress_));
  const int panel_w=show_ai&&ai_dock&&!ai_priming_?static_cast<int>(std::lround(panel_target*ai_progress)):0;
  // 8.9.10.13: while the first-open snapshot is taken the chat sits at its rest
  // rect (empty window region) and the page keeps its full width.
  const double ai_geo_progress=ai_priming_&&show_ai?1.0:ai_progress;
  const int ai_panel_w=show_ai&&ai_dock?static_cast<int>(std::lround(panel_target*ai_geo_progress)):0;
  // Keep an exiting popup alive until the renderer acknowledges its final frame.
  // Never reveal a newly-created popup before its themed document is ready.
  const auto toolbar_shown=[](CefRefPtr<CefBrowser> b,bool ready,bool visible){
    return b&&ready&&(visible||::GetPropW(b->GetHost()->GetWindowHandle(),L"RootedToolbarClosing")!=nullptr);
  };
  for(auto [b,visible]:std::vector<std::pair<CefRefPtr<CefBrowser>,bool>>{
      {ui_browser_,true},{downloads_osr_?nullptr:downloads_browser_,toolbar_shown(downloads_browser_,downloads_ready_,downloads_visible_)},{shields_osr_?nullptr:shields_browser_,toolbar_shown(shields_browser_,shields_ready_,shields_visible_)}})  // 8.9.10.13: OSR cards own their window
    if(b)::ShowWindow(b->GetHost()->GetWindowHandle(),visible&&!fullscreen?SW_SHOWNOACTIVATE:SW_HIDE);
  if (ui_browser_) ::SetWindowPos(ui_browser_->GetHost()->GetWindowHandle(), nullptr,
      chrome.x,chrome.y,fullscreen?0:chrome.width,fullscreen?0:chrome.height,SWP_NOZORDER|SWP_NOACTIVATE);
  // §2 «Фон в области вкладок»: every chrome-area surface learns the active page kind.
  const std::string page_kind = ActivePageKind();
  auto set_surface_geometry = [&](CefRefPtr<CefBrowser> browser, int x, int y) {
    if (!browser || !browser->GetMainFrame() || !browser->GetMainFrame()->IsValid()) return;
    const UINT dpi = RootedUiDpi(main_window_);
    const int css_w = ::MulDiv(w, 96, dpi), css_h = ::MulDiv(h, 96, dpi);
    const int css_x = ::MulDiv(x, 96, dpi), css_y = ::MulDiv(y, 96, dpi);
    const std::string js = "try{const s=document.documentElement.style;s.setProperty('--rooted-window-width','" + std::to_string(css_w) + "px');s.setProperty('--rooted-window-height','" + std::to_string(css_h) + "px');s.setProperty('--rooted-surface-x','" + std::to_string(css_x) + "px');s.setProperty('--rooted-surface-y','" + std::to_string(css_y) + "px');document.documentElement.dataset.rootedPageKind='" + page_kind + "'}catch(e){}";
    browser->GetMainFrame()->ExecuteJavaScript(js, "rooted://app/layout", 0);
  };
  set_surface_geometry(ui_browser_, chrome.x, chrome.y);
  RECT content{content_left,top,(std::max)(content_left,content_right-panel_w),content_bottom};auto active=ActiveBrowser();
  RECT page_content=content;
  page_content.right=rooted::AIPageRight(content_left,content_right,panel_w,ai_motion_active_ && show_ai);
  RootedLayoutDevTools(this,active?active->GetIdentifier():0,page_content);
  // Keep BOTH Chromium viewports stable during motion. Repeated page resizes
  // exposed newly allocated, not-yet-painted gray backing pixels beside AI.
  // Expand once at close start while still covered; commit final width at rest.
  const int content_w=(std::max)(0L,page_content.right-page_content.left),content_h=(std::max)(0L,content.bottom-content.top);
  const auto active_hwnd=active?active->GetHost()->GetWindowHandle():nullptr;
  const auto ai_hwnd=ai_browser_?ai_browser_->GetHost()->GetWindowHandle():nullptr;
  RECT ai_rect{content_right-ai_panel_w,top,content_right-ai_panel_w+panel_target,content_bottom};
  bool ai_shown=show_ai&&ai_panel_w>0;int ai_visible_h=0;
  if(ai_layout.mode==rooted::kAIPanelFloat) {
    const auto f=rooted::AIFloatRect(ai_layout,content_left,top,content_right,content_bottom,RootedUiDpi(main_window_),ai_geo_progress);
    ai_rect={f.x,f.y,f.x+f.w,f.y+f.h};ai_visible_h=f.visible_h;ai_shown=show_ai&&ai_geo_progress>0.0&&f.w>0&&f.visible_h>0;
  } else if(ai_layout.mode==rooted::kAIPanelOverlay) {
    // 8.9.10.2: an opaque overlay shown at once hid the page in one frame and
    // its CSS fade showed a flat surface — it now rises like the «Неон» card.
    const auto f=rooted::AIOverlayRect(content_left,top,content_right,content_bottom,ai_geo_progress);
    ai_rect={f.x,f.y,f.x+f.w,f.y+f.h};ai_visible_h=f.visible_h;ai_shown=show_ai&&ai_geo_progress>0.0&&f.w>0&&f.visible_h>0;
  }
  const int ai_w=(std::max)(0L,ai_rect.right-ai_rect.left),ai_h=(std::max)(0L,ai_rect.bottom-ai_rect.top);
  HDWP motion_batch=::BeginDeferWindowPos(2);
  if(active_hwnd&&motion_batch)motion_batch=::DeferWindowPos(motion_batch,active_hwnd,nullptr,
      content.left,content.top,content_w,content_h,SWP_NOZORDER|SWP_NOACTIVATE);
  if(ai_hwnd&&show_ai&&motion_batch)motion_batch=::DeferWindowPos(motion_batch,ai_hwnd,HWND_TOP,
      ai_rect.left,ai_rect.top,ai_w,ai_h,SWP_NOACTIVATE);
  const bool positioned=motion_batch&&::EndDeferWindowPos(motion_batch);
  if(!positioned) {
    if(active_hwnd)::SetWindowPos(active_hwnd,nullptr,content.left,content.top,content_w,content_h,SWP_NOZORDER|SWP_NOACTIVATE);
    if(ai_hwnd&&show_ai)::SetWindowPos(ai_hwnd,HWND_TOP,ai_rect.left,ai_rect.top,ai_w,ai_h,SWP_NOACTIVATE);
  }
  if(ai_hwnd) {
    // BUGS-r8955 §21: a region rebuilt with bRedraw=TRUE on every 16 ms tick
    // erased the whole panel each frame (visible flashing while it slides).
    // The parent already clips a child at its client edge, so a region is only
    // needed when a right-side vertical tab strip sits beyond content_right.
    // §10: a floating card is a rounded region, cut at the content edge while
    // it rises; rebuilt only when its size changes, never with bRedraw=TRUE.
    if(ai_priming_&&show_ai) {
      // Nothing on screen: an empty region (Chromium still lays out and paints).
      ai_prime_rect_=RECT{ai_rect.left,ai_rect.top,ai_rect.left+ai_w,ai_rect.top+ai_h};
      ai_prime_radius_=ai_layout.mode==rooted::kAIPanelFloat?(std::max)(1,rooted::AIPanelPx(ai_layout.radius,RootedUiDpi(main_window_))):0;
      if(ai_clip_width_!=-3||ai_clip_height_!=-3) {
        if(HRGN region=CreateRectRgn(0,0,0,0)) {
          if(SetWindowRgn(ai_hwnd,region,FALSE)) {ai_clip_width_=-3;ai_clip_height_=-3;ai_clip_radius_=0;ai_clip_full_h_=-1;}
          else DeleteObject(region);
        }
      }
    } else if(ai_layout.mode!=rooted::kAIPanelDock&&show_ai) {
      // 8.9.10.2: the card's own row-by-row region (RootedRoundRegion) instead of
      // CreateRoundRectRgn — even stairs on all corners, matching the CSS radius.
      const int radius=ai_layout.mode==rooted::kAIPanelFloat?(std::max)(1,rooted::AIPanelPx(ai_layout.radius,RootedUiDpi(main_window_))):0;
      if(ai_clip_width_!=ai_w||ai_clip_height_!=ai_visible_h||ai_clip_radius_!=radius||ai_clip_full_h_!=ai_h) {
        HRGN region=RootedRoundRegion(ai_w,ai_h,radius,ai_visible_h);
        if(region) {
          if(SetWindowRgn(ai_hwnd,region,FALSE)) {ai_clip_width_=ai_w;ai_clip_height_=ai_visible_h;ai_clip_radius_=radius;ai_clip_full_h_=ai_h;}
          else DeleteObject(region);
        }
      }
    } else {
      const bool need_clip=show_ai&&ai_dock&&content_right<w;
      const int clip_w=need_clip?ai_panel_w:-1,clip_h=need_clip?(std::max)(0,content_bottom-top):-1;
      if(ai_clip_width_!=clip_w||ai_clip_height_!=clip_h||ai_clip_radius_!=0||ai_clip_full_h_!=-1) {
        if(!need_clip) {
          if(SetWindowRgn(ai_hwnd,nullptr,FALSE)) {ai_clip_width_=-1;ai_clip_height_=-1;ai_clip_radius_=0;ai_clip_full_h_=-1;}
        } else if(HRGN region=CreateRectRgn(0,0,clip_w,clip_h)) {
          if(SetWindowRgn(ai_hwnd,region,FALSE)) {ai_clip_width_=clip_w;ai_clip_height_=clip_h;ai_clip_radius_=0;ai_clip_full_h_=-1;}
          else DeleteObject(region);
        }
      }
    }
    // 8.9.10.13: remember the chat at rest (snapshot geometry); hold = hidden under the opening snapshot.
    if(show_ai&&ai_shown&&ai_progress>=1.0&&!ai_motion_active_&&!ai_priming_){ai_rest_rect_=RECT{ai_rect.left,ai_rect.top,ai_rect.left+ai_w,ai_rect.top+ai_h};ai_rest_radius_=ai_layout.mode==rooted::kAIPanelFloat?(std::max)(1,rooted::AIPanelPx(ai_layout.radius,RootedUiDpi(main_window_))):0;ai_rest_valid_=true;}
    ::ShowWindow(ai_hwnd,ai_shown&&!ai_snap_hold_?SW_SHOWNOACTIVATE:SW_HIDE);
  }
  if(active)::ShowWindow(active->GetHost()->GetWindowHandle(),error_overlay_visible_?SW_HIDE:SW_SHOWNOACTIVATE);
  if(error_browser_){
    auto hwnd=error_browser_->GetHost()->GetWindowHandle();::SetWindowPos(hwnd,HWND_TOP,content.left,content.top,(std::max)(0L,content.right-content.left),(std::max)(0L,content.bottom-content.top),SWP_NOACTIVATE);
    ::ShowWindow(hwnd,error_overlay_visible_&&error_overlay_ready_?SW_SHOWNOACTIVATE:SW_HIDE);
  }
  if (active && active->GetMainFrame() && RootedTrustedPage(active->GetMainFrame()->GetURL().ToString())) set_surface_geometry(active, content.left, content.top);
  // r8955: stacked before the popups below, which are raised above it.
  if(session_browser_&&(session_visible_||session_motion_active_)){
    auto hwnd=SessionHwnd();PositionSessionWindow();
    StackSessionWindow();
    if(session_osr_){
      // 8.9.10.12 OSR: no region (BUGS-r8954), the page draws the shape.
      const CefRect o=SessionOsrRect();set_surface_geometry(session_browser_,o.x,o.y);
      session_osr_->Show(session_ready_);
    }else{
    // 8.9.10.6: wallpaper offset (as for the menu) and the reveal region.
    { const CefRect sr=SessionRect(); set_surface_geometry(session_browser_,sr.x,sr.y); }
    RootedRevealClip(hwnd,session_motion_progress_,!session_motion_active_,RootedUiDpi(main_window_),session_clip_,0,true);
    // BUGS-r8954 (пересмотрено 8.9.10.6 по просьбе владельца): регион есть
    // только во время выезда/ухода (прямоугольный, от верхнего края); в покое
    // он снят — окно прямоугольное, углы прямые (док-панель r8955).
    ::ShowWindow(hwnd,session_ready_?SW_SHOWNOACTIVATE:SW_HIDE);
    }
  }else if(session_osr_)session_osr_->Show(false);
  else if(session_browser_)::ShowWindow(session_browser_->GetHost()->GetWindowHandle(),SW_HIDE);
  // 8.9.10.13: off-screen downloads / shields cards are placed at rest only.
  if (downloads_osr_) {
    if (downloads_browser_ && downloads_osr_->Shown()) { const CefRect pr=DownloadsRect(); if (!downloads_osr_->Moving()) PlaceOsrPopup(downloads_osr_,pr,kAnchorDownloads); set_surface_geometry(downloads_browser_,pr.x,pr.y); downloads_osr_->Raise(); }
  } else if (downloads_browser_ && downloads_visible_) {
    RootedPopupPlace(main_window_,downloads_browser_->GetHost()->GetWindowHandle(),DownloadsRect());
    { const CefRect pr=DownloadsRect(); set_surface_geometry(downloads_browser_,pr.x,pr.y); }
    ApplyToolbarClip(PanelKind::Downloads);
  }
  if (shields_osr_) {
    if (shields_browser_ && shields_osr_->Shown()) { const CefRect pr=ShieldsRect(); if (!shields_osr_->Moving()) PlaceOsrPopup(shields_osr_,pr,kAnchorShields); set_surface_geometry(shields_browser_,pr.x,pr.y); shields_osr_->Raise(); }
  } else if (shields_browser_ && shields_visible_) {
    RootedPopupPlace(main_window_,shields_browser_->GetHost()->GetWindowHandle(),ShieldsRect());
    { const CefRect pr=ShieldsRect(); set_surface_geometry(shields_browser_,pr.x,pr.y); }
    ApplyToolbarClip(PanelKind::Shields);
  }
  RootedOmniboxLayout(this);
  RootedOmniboxPageKind(this, page_kind);
  if(menu_osr_){
    // 8.9.10.13: off-screen menu — no region / ShowWindow; placed at rest only.
    if(menu_browser_&&menu_osr_->Shown()){const CefRect r=MenuRect();if(!menu_osr_->Moving())PlaceOsrPopup(menu_osr_,r,kAnchorMenu);set_surface_geometry(menu_browser_,r.x,r.y);menu_osr_->Raise();}
  }else if(menu_browser_&&(menu_visible_||menu_motion_active_)){
    auto r=MenuRect();auto hwnd=menu_browser_->GetHost()->GetWindowHandle();::SetWindowPos(hwnd,HWND_TOP,r.x,r.y,r.width,r.height,SWP_NOACTIVATE);
    // 8.9.9.9 E2: the menu is a small child window; without its offset the
    // continuous photo/video background could not line up with the window.
    set_surface_geometry(menu_browser_,r.x,r.y);
    // 8.9.10.5 (owner): the same native reveal as downloads/shields (panels.cc RootedRevealClip).
    RootedRevealClip(hwnd,menu_motion_progress_,!menu_motion_active_,RootedUiDpi(main_window_),menu_clip_,kRootedPopupRadiusCss,false);::ShowWindow(hwnd,menu_ready_?SW_SHOWNOACTIVATE:SW_HIDE);
  }else if(menu_browser_)::ShowWindow(menu_browser_->GetHost()->GetWindowHandle(),SW_HIDE);
  if (overlay_osr_) {
    if (overlay_browser_ && overlay_visible_ && !overlay_osr_->Moving()) { PlaceOsrPopup(overlay_osr_, CenteredRect(460, overlay_height_css_), kAnchorClose); overlay_osr_->Raise(); }
  } else if (overlay_browser_ && overlay_visible_) {
    RootedPopupPlace(main_window_,overlay_browser_->GetHost()->GetWindowHandle(),CenteredRect(460,overlay_height_css_));
  }
}

CefRect RootedShell::CenteredRect(int w_css, int h_css) const {
  const UINT dpi = main_window_ ? RootedUiDpi(main_window_) : 96;
  const int scale = static_cast<int>(dpi);
  RECT rc;
  ::GetClientRect(main_window_, &rc);
  const int w = (std::min)(static_cast<int>(rc.right), ::MulDiv(w_css, scale, 96));
  const int h = (std::min)(static_cast<int>(rc.bottom), ::MulDiv(h_css, scale, 96));
  return CefRect((rc.right - w) / 2, (rc.bottom - h) / 2, w, h);
}

void RootedShell::ShowCloseConfirm() {
  if (closing_) {
    return;
  }
  // Closing the last window cancels running downloads: say how many.
  const int downloads = ExitCancelsDownloads() ? ActiveDownloads() : 0;
  const int height = downloads > 0 ? 268 : 240;
  overlay_height_css_ = height;
  const std::string payload =
      "{\"type\":\"confirmClose\",\"count\":" + std::to_string(tabs_.size()) +
      ",\"downloads\":" + std::to_string(downloads) + "}";
  if (overlay_browser_ && overlay_osr_) {
    // 8.9.10.13: off-screen confirm — scrim + card, native lift back in.
    overlay_visible_ = true;RootedRequestDevToolsLayout(this);Layout();
    PushEventTo(overlay_browser_, payload);
    rooted::osr::Timing timing;const auto effect=PopupEffect("confirm",&timing);
    PlaceOsrPopup(overlay_osr_, CenteredRect(460, height), kAnchorClose);
    overlay_osr_->Animate(true, effect, timing);overlay_osr_->Raise();
    overlay_browser_->GetHost()->SetFocus(true);
    return;
  }
  if (overlay_browser_) {
    // Reuse the hidden overlay: refresh the counter and bring it back.
    HWND oh = overlay_browser_->GetHost()->GetWindowHandle();
    RootedPopupPlace(main_window_, oh, CenteredRect(460, height));
    ::ShowWindow(oh, SW_SHOWNOACTIVATE);  // child window: keyboard focus via SetFocus below
    overlay_visible_ = true;RootedRequestDevToolsLayout(this);Layout();
    PushEventTo(overlay_browser_, payload);
    overlay_browser_->GetHost()->SetFocus(true);
    return;
  }
  if(overlay_creating_)return;overlay_creating_=true;
  const CefRect rect = CenteredRect(460, height);
  CefWindowInfo window_info;
  CefBrowserSettings settings;
  settings.background_color = RootedThemeSurfaceArgb("confirm");
  overlay_osr_ = RootedOsrPopup::Create(main_window_, RootedOsrPopup::Kind::kConfirm);
  if (overlay_osr_) {
    // 8.9.10.13 (OSR-PLAN stage 1): a click on the scrim = «Отмена».
    HWND main = main_window_;
    overlay_osr_->SetBackdropClick([main]() { auto it = g_shells.find(main); if (it != g_shells.end() && it->second) it->second->HideCloseConfirm(); });
    PlaceOsrPopup(overlay_osr_, rect, kAnchorClose);
    window_info.SetAsWindowless(overlay_osr_->hwnd());
    window_info.external_begin_frame_enabled = true;
    window_info.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
    settings.windowless_frame_rate = overlay_osr_->FrameRate();
  } else {
    RootedPopupWindowInfo(window_info, main_window_, rect, true);  // 8.9.9.4: square child window
  }
  const std::string url =
      "rooted://app/confirm.html?count=" + std::to_string(tabs_.size()) +
      "&downloads=" + std::to_string(downloads) +
      (overlay_osr_ ? "&osr=1" : "");  // 8.9.10.16: html[data-osr] (rounded card, common.css)
  const bool created = CefBrowserHost::CreateBrowser(
      window_info, new ConfirmClient(this, overlay_osr_.get()), url, settings, nullptr, nullptr);
  if(created)NoteBrowserCreated();else{overlay_creating_=false;if(overlay_osr_){overlay_osr_->Detach();overlay_osr_=nullptr;}}
  LOG(INFO) << "rooted: confirm overlay CreateBrowser=" << created;
}

void RootedShell::AttachOverlay(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  if (closing_) {
    CefPostDelayedTask(TID_UI, base::BindOnce(&CloseBrowserDeferred, browser),
                       300);
    return;
  }
  overlay_browser_ = browser;overlay_creating_=false;
  overlay_visible_ = true;RootedRequestDevToolsLayout(this);
  if (overlay_osr_) {
    // 8.9.10.13: the lift starts on the first fresh frame (osr_popup.cc).
    overlay_osr_->Attach(browser);
    rooted::osr::Timing timing;const auto effect=PopupEffect("confirm",&timing);
    PlaceOsrPopup(overlay_osr_, CenteredRect(460, overlay_height_css_), kAnchorClose);
    overlay_osr_->Animate(true, effect, timing);overlay_osr_->Raise();
  } else {
    RootedPopupRound(browser->GetHost()->GetWindowHandle());
  }
  Layout();
  browser->GetHost()->SetFocus(true);
}

void RootedShell::HideCloseConfirm() {
  if (overlay_browser_ && overlay_osr_) {
    if (!overlay_visible_) return;
    rooted::osr::Timing timing;const auto effect=PopupEffect("confirm",&timing);
    overlay_visible_ = false;RootedRequestDevToolsLayout(this);
    overlay_osr_->Animate(false, effect, timing);
    Layout();
    FocusContent();
    return;
  }
  if (overlay_browser_) {
    // NEVER CloseBrowser mid-session (CEF 144 crash); hide for reuse.
    const HWND oh = overlay_browser_->GetHost()->GetWindowHandle();
    const bool was_active = ::GetActiveWindow() == oh;
    ::ShowWindow(oh, SW_HIDE);
    if (was_active) ::SetActiveWindow(main_window_);
    overlay_visible_ = false;RootedRequestDevToolsLayout(this);
    Layout();  // re-fit the chrome + tabs to the (possibly changed) window
    FocusContent();
  }
}

// ---------------------------------------------------------------------------
// Main menu (≡): a card-sized child browser pinned top-right, Brave-style.
// The page around the card stays visible because the child HWND only covers
// the card area; clicks outside land in the page/chrome and close the menu
// via OnGotFocus.

CefRect RootedShell::MenuRect() const {
  const UINT dpi = main_window_ ? RootedUiDpi(main_window_) : 96;
  const int scale = static_cast<int>(dpi);
  RECT rc;
  ::GetClientRect(main_window_, &rc);
  const int w = ::MulDiv(322, scale, 96);
  const int h = (std::min)(static_cast<int>(rc.bottom)-40, ::MulDiv(444, scale, 96));
  // Anchor the menu right under the ≡ button (no huge gap, macOS-style):
  //   • right edge aligned with ≡'s right edge — ≡ is the first of four
  //     46-px-wide win-controls, so its right edge is 3×46 CSS px in.
  //   • top sits just below the tabstrip (34 CSS px) + 4 px breathing room.
  // The card floats over the toolbar — that's the normal look for a dropdown
  // anchored to a chrome button (Chromium's own menu does the same).
  constexpr int kMenuRightOffsetCSS = 3 * 46;  // width of min/max/close
  auto design=RootedDesignCurrentGeometry();
  int x=rc.right-w-::MulDiv(kMenuRightOffsetCSS,scale,96);
  int y=::MulDiv(design.tab_height,scale,96)+::MulDiv(4,scale,96);
  if(design.tabs_position=="bottom"){
    // Chrome at the bottom: the menu card rises above the ≡ button.
    y=(std::max)(0,static_cast<int>(rc.bottom)-::MulDiv(design.tab_height,scale,96)-::MulDiv(4,scale,96)-h);
  }else if(design.tabs_position!="top"){
    const int side=::MulDiv(design.chrome_width,scale,96);y=8;
    x=design.tabs_position=="left"?side+8:rc.right-side-w-8;
  }
  return CefRect((std::max)(0,x),y,w,h);
}

// ---------------------------------------------------------------------------
// 8.9.10.13 (OSR-PLAN stage 1): menu / downloads / shields / close confirm as
// off-screen surfaces (osr_popup.cc). The chrome page sends the rect of the
// button that opened a popup; the native genie/fold flows into it.
void RootedShell::NotePopupAnchor(int which,CefRefPtr<CefDictionaryValue> d){
  if(which<0||which>=kAnchorCount)return;
  popup_anchor_set_[which]=false;
  if(!main_window_||!d||d->GetType("anchor")!=VTYPE_DICTIONARY)return;
  auto a=d->GetDictionary("anchor");
  auto num=[&](const char* key,int* out)->bool{
    const auto type=a->GetType(key);
    if(type==VTYPE_INT){*out=a->GetInt(key);return true;}
    if(type==VTYPE_DOUBLE){const double v=a->GetDouble(key);if(!std::isfinite(v)||std::abs(v)>100000)return false;*out=static_cast<int>(std::lround(v));return true;}
    return false;
  };
  int x=0,y=0,w=0,h=0;
  if(!num("x",&x)||!num("y",&y)||!num("w",&w)||!num("h",&h))return;
  if(w<=0||h<=0||w>2000||h>2000||x<-200||y<-200||x>20000||y>20000)return;
  const int dpi=static_cast<int>(RootedUiDpi(main_window_));
  const CefRect chrome=ChromeRect();
  RECT r{chrome.x+::MulDiv(x,dpi,96),chrome.y+::MulDiv(y,dpi,96),0,0};
  r.right=r.left+(std::max)(1,::MulDiv(w,dpi,96));r.bottom=r.top+(std::max)(1,::MulDiv(h,dpi,96));
  RECT client{};::GetClientRect(main_window_,&client);
  RECT hit{};if(!::IntersectRect(&hit,&r,&client))return;  // off-window: use the fallback
  popup_anchor_[which]=r;popup_anchor_set_[which]=true;
}
RECT RootedShell::PopupAnchorRect(int which,const CefRect& card) const{
  if(which>=0&&which<kAnchorCount&&popup_anchor_set_[which])return popup_anchor_[which];
  // Fallback (no rect from the page): a 30 CSS px button next to the card's
  // end on the chrome side (OSR-PLAN §5.1).
  const int dpi=main_window_?static_cast<int>(RootedUiDpi(main_window_)):96;
  const int b=::MulDiv(30,dpi,96),gap=::MulDiv(4,dpi,96);
  const auto geo=RootedDesignCurrentGeometry();
  RECT r{};
  if(which==kAnchorClose){
    r.left=card.x+card.width/2-b/2;r.top=card.y+card.height-b;
  }else if(geo.tabs_position=="bottom"){
    r.left=card.x+card.width-b;r.top=card.y+card.height+gap;
  }else if(geo.tabs_position=="left"){
    r.left=card.x-gap-b;r.top=card.y;
  }else if(geo.tabs_position=="right"){
    r.left=card.x+card.width+gap;r.top=card.y;
  }else{
    r.left=card.x+card.width-b;r.top=card.y-gap-b;
  }
  r.right=r.left+b;r.bottom=r.top+b;
  return r;
}
rooted::osr::Effect RootedShell::PopupEffect(const char* scope,rooted::osr::Timing* timing) const{
  using rooted::osr::Effect;
  const std::string name=scope?scope:"";
  const bool confirm=name=="confirm";
  if(timing)*timing=rooted::osr::Timing{};
  BOOL system_motion=TRUE;::SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&system_motion,0);
  if(!system_motion)return Effect::kNone;
  const std::string setting=rooted::osr::MigrateMotionSetting(RootedStorage::Setting("motion"));
  Effect e=setting=="fade"?Effect::kFade:setting=="slide"?Effect::kSlide:setting=="none"?Effect::kNone:(confirm?Effect::kLift:Effect::kGenie);
  auto design=RootedDesignDocument();
  auto scopes=design?design->GetDictionary("scopes"):nullptr;
  auto sc=scopes&&!name.empty()?scopes->GetDictionary(name):nullptr;
  for(auto layer:{design?design->GetDictionary("motion"):nullptr,sc?sc->GetDictionary("motion"):nullptr}){
    if(!layer)continue;
    if(layer->GetType("enabled")==VTYPE_BOOL&&!layer->GetBool("enabled"))return Effect::kNone;
    if(layer->GetType("reducedMotion")==VTYPE_STRING&&layer->GetString("reducedMotion")=="reduce")return Effect::kNone;
  }
  auto pm=sc?sc->GetDictionary("panelMotion"):nullptr;
  int duration=-1;
  std::shared_ptr<const rooted::osr::CustomMotion> custom;
  if(pm){
    Effect m;
    if(pm->GetType("mode")==VTYPE_STRING&&rooted::osr::ParsePopupMode(pm->GetString("mode"),&m)){
      if(m==Effect::kCustom){
        // Design API custom keyframes (the collapse; open = reverse), natively.
        auto parsed=std::make_shared<rooted::osr::CustomMotion>();std::string why;
        const std::string keyframes=pm->GetType("keyframes")==VTYPE_STRING?pm->GetString("keyframes").ToString():std::string();
        const std::string easing=pm->GetType("easing")==VTYPE_STRING?pm->GetString("easing").ToString():std::string();
        // 8.9.10.16: + panelMotion.shader / mesh / overflow (RSL, docs/CUSTOM-EFFECTS-PLAN.md).
        const std::string shader=pm->GetType("shader")==VTYPE_STRING?pm->GetString("shader").ToString():std::string();
        const auto num=[&](const char* key,double fallback){const auto t=pm->GetType(key);return t==VTYPE_INT?static_cast<double>(pm->GetInt(key)):t==VTYPE_DOUBLE?pm->GetDouble(key):fallback;};
        std::string warning;
        if(rooted::osr::ParseCustomEffect(keyframes,easing,shader,num("mesh",8),num("overflow",0),parsed.get(),&why,&warning)){custom=parsed;if(!warning.empty())RootedOsrLog("popup "+name+": "+warning);}
        else{RootedOsrLog("popup "+name+": custom effect unusable ("+why+"), default effect");m=Effect::kGenie;}
      }
      // lift belongs to the confirm; genie on the confirm = its lift. The session
      // strip has no button to fold / field into: its genie is the orb motion.
      if(name=="session"&&(m==Effect::kFold||m==Effect::kField||m==Effect::kLift))m=Effect::kGenie;
      if(m==Effect::kLift&&!confirm)m=Effect::kGenie;
      if(m==Effect::kGenie&&confirm)m=Effect::kLift;
      e=m;
    }
    if(pm->GetType("duration")==VTYPE_INT||pm->GetType("duration")==VTYPE_DOUBLE)
      duration=(std::max)(0,(std::min)(3000,static_cast<int>(std::lround(pm->GetType("duration")==VTYPE_INT?pm->GetInt("duration"):pm->GetDouble("duration")))));
  }
  if(e==Effect::kNone||duration==0)return Effect::kNone;
  if(e==Effect::kCustom){
    // Same duration both ways (one CSS animation, reversed to open); defaults of
    // common.js panelMotionConfig: menu 240, toolbar popups 220, session 360, else 980.
    rooted::osr::Timing t;
    t.open_ms=t.close_ms=duration>0?duration:name=="menu"?240:(name=="downloadsPopup"||name=="shieldsPopup")?220:name=="session"?360:980;
    if(custom){auto copy=std::make_shared<rooted::osr::CustomMotion>(*custom);copy->duration_ms=t.open_ms;custom=copy;}
    t.custom=custom;
    if(timing)*timing=t;
    return e;
  }
  rooted::osr::Timing t=rooted::osr::PopupTiming(e);
  if(duration>0&&t.open_ms>0){t.close_ms=(std::max)(1,::MulDiv(t.close_ms,duration,t.open_ms));t.open_ms=duration;}
  if(timing)*timing=t;
  return e;
}
void RootedShell::PlaceOsrPopup(CefRefPtr<RootedOsrPopup> popup,const CefRect& card,int which){
  if(!popup)return;
  const RECT c{card.x,card.y,card.x+card.width,card.y+card.height};
  popup->Place(c,PopupAnchorRect(which,card));
  const COLORREF accent=RootedCurrentColors().accent;
  popup->SetAccent(0xFF000000u|(static_cast<uint32_t>(GetRValue(accent))<<16)|(static_cast<uint32_t>(GetGValue(accent))<<8)|GetBValue(accent));
}

void RootedShell::BeginMenuMotion(bool show){
  if(!menu_browser_||!menu_ready_)return;
  if(menu_osr_){
    // 8.9.10.13: the native genie/fold of the off-screen card; the page stays still.
    rooted::osr::Timing timing;const auto effect=PopupEffect("menu",&timing);
    menu_visible_=show;menu_motion_active_=false;menu_motion_progress_=show?1.0:0.0;KillTimer(main_window_,0x524E);
    PushEventTo(menu_browser_,show?"{\"type\":\"panelMotion\",\"show\":true,\"owner\":\"native\",\"osr\":true}":"{\"type\":\"panelMotion\",\"show\":false,\"owner\":\"native\",\"osr\":true}");
    if(show)PlaceOsrPopup(menu_osr_,MenuRect(),kAnchorMenu);
    menu_osr_->Animate(show,effect,timing);
    if(show){menu_osr_->Raise();Layout();}
    return;
  }
  menu_motion_duration_=220;
  auto design=RootedDesignDocument();
  auto scopes=design?design->GetDictionary("scopes"):nullptr;
  auto menu=scopes?scopes->GetDictionary("menu"):nullptr;
  auto motion=menu?menu->GetDictionary("panelMotion"):nullptr;
  if(motion){
    if(motion->HasKey("duration"))menu_motion_duration_=(std::max)(0,(std::min)(3000,motion->GetInt("duration")));
    if(motion->GetString("mode")=="none")menu_motion_duration_=0;
  }
  if(MotionDelay()==0)menu_motion_duration_=0;
  menu_motion_from_=menu_motion_progress_;menu_motion_to_=show?1.0:0.0;menu_motion_started_=GetTickCount64();menu_motion_active_=menu_motion_duration_>0;menu_visible_=show;
  PushEventTo(menu_browser_,show?"{\"type\":\"panelMotion\",\"show\":true,\"owner\":\"native\"}":"{\"type\":\"panelMotion\",\"show\":false,\"owner\":\"native\"}");
  if(!menu_motion_active_){menu_motion_progress_=menu_motion_to_;KillTimer(main_window_,0x524E);Layout();return;}
  SetTimer(main_window_,0x524E,16,nullptr);Layout();
}
void RootedShell::TickMenuMotion(){
  if(!menu_motion_active_)return;
  const double distance=(std::max)(.001,std::abs(menu_motion_to_-menu_motion_from_));
  const double t=(std::max)(0.0,(std::min)(1.0,(GetTickCount64()-menu_motion_started_)/(static_cast<double>((std::max)(1,menu_motion_duration_))*distance)));
  menu_motion_progress_=menu_motion_from_+(menu_motion_to_-menu_motion_from_)*RootedRevealEase(t,menu_motion_to_>menu_motion_from_);
  HWND hwnd=menu_browser_?menu_browser_->GetHost()->GetWindowHandle():nullptr;
  if(t>=1){
    menu_motion_progress_=menu_motion_to_;menu_motion_active_=false;KillTimer(main_window_,0x524E);
    if(menu_motion_to_<=0&&hwnd)::ShowWindow(hwnd,SW_HIDE);
    Layout();return;
  }
  // Only the region moves between frames (no full Layout per tick).
  RootedRevealClip(hwnd,menu_motion_progress_,false,RootedUiDpi(main_window_),menu_clip_,kRootedPopupRadiusCss,false);
}
void RootedShell::ShowMenu(){if(closing_)return;menu_visible_=true;if(menu_browser_){BeginMenuMotion(true);menu_browser_->GetHost()->SetFocus(true);return;}if(menu_creating_)return;menu_creating_=true;const CefRect rect=MenuRect();CefWindowInfo wi;CefBrowserSettings bs;bs.background_color=RootedThemeSurfaceArgb("menu");
  // 8.9.10.13: off-screen card (OSR-PLAN stage 1); windowed child = fallback / kill switch osr-popups-off.
  menu_osr_=RootedOsrPopup::Create(main_window_,RootedOsrPopup::Kind::kMenu);
  if(menu_osr_){PlaceOsrPopup(menu_osr_,rect,kAnchorMenu);wi.SetAsWindowless(menu_osr_->hwnd());wi.external_begin_frame_enabled=true;wi.runtime_style=CEF_RUNTIME_STYLE_ALLOY;bs.windowless_frame_rate=menu_osr_->FrameRate();}
  else{wi.SetAsChild(main_window_,rect);wi.runtime_style=CEF_RUNTIME_STYLE_ALLOY;wi.style&=~WS_VISIBLE;}
  if(CefBrowserHost::CreateBrowser(wi,new MenuClient(this,menu_osr_.get()),"rooted://app/menu.html",bs,nullptr,nullptr))NoteBrowserCreated();
  else{menu_creating_=false;menu_visible_=false;if(menu_osr_){menu_osr_->Detach();menu_osr_=nullptr;}}}
void RootedShell::MenuToggle(){if(menu_visible_)HideMenu();else ShowMenu();}
void RootedShell::FinishHideMenu(RootedShell* s,int serial){if(s&&!s->menu_visible_)s->BeginMenuMotion(false);}
void RootedShell::HideMenu(){if(menu_browser_&&(menu_visible_||menu_motion_active_)){menu_visible_=false;RootedRequestDevToolsLayout(this);BeginMenuMotion(false);FocusContent();}}
void RootedShell::AttachMenu(CefRefPtr<CefBrowser> browser){CEF_REQUIRE_UI_THREAD();if(closing_){CefPostDelayedTask(TID_UI,base::BindOnce(&CloseBrowserDeferred,browser),300);return;}menu_browser_=browser;menu_creating_=false;menu_ready_=false;menu_clip_[0]=menu_clip_[1]=menu_clip_[2]=menu_clip_[3]=-1;if(menu_osr_)menu_osr_->Attach(browser);else ::ShowWindow(browser->GetHost()->GetWindowHandle(),SW_HIDE);Layout();}
void RootedShell::PopupReady(CefRefPtr<CefBrowser> browser,const std::string& page){
  // 8.9.10.15: off-screen popups mark their page (html[data-osr]) so the CSS
  // can drop the square page background under the rounded card (common.css).
  {const bool osr=(page=="menu"&&menu_osr_&&menu_browser_&&browser->IsSame(menu_browser_))||(page=="downloadsPopup"&&downloads_osr_&&downloads_browser_&&browser->IsSame(downloads_browser_))||(page=="shieldsPopup"&&shields_osr_&&shields_browser_&&browser->IsSame(shields_browser_));
   if(osr&&browser->GetMainFrame())browser->GetMainFrame()->ExecuteJavaScript("document.documentElement.dataset.osr='1'","rooted://app/internal",0);}
  if(page=="downloadsPopup"&&downloads_browser_&&browser->IsSame(downloads_browser_)){downloads_ready_=true;Layout();ToolbarMotion(PanelKind::Downloads,downloads_visible_);return;}
  if(page=="shieldsPopup"&&shields_browser_&&browser->IsSame(shields_browser_)){shields_ready_=true;Layout();ToolbarMotion(PanelKind::Shields,shields_visible_);return;}
  if(page=="menu"&&menu_browser_&&browser->IsSame(menu_browser_)){menu_ready_=true;menu_motion_progress_=0;BeginMenuMotion(menu_visible_);if(menu_visible_)menu_browser_->GetHost()->SetFocus(true);}else if(page=="session"&&session_browser_&&browser->IsSame(session_browser_)){session_ready_=true;session_motion_progress_=0;BeginSessionMotion(session_visible_);if(session_visible_)session_browser_->GetHost()->SetFocus(true);}}

void RootedShell::OnMenuClosed(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  if (ui_router_) {
    ui_router_->OnBeforeClose(browser);
  }
  if(menu_osr_){menu_osr_->Detach();menu_osr_=nullptr;}
  menu_browser_=nullptr;menu_visible_=false;menu_ready_=false;menu_motion_active_=false;menu_clip_[0]=menu_clip_[1]=menu_clip_[2]=menu_clip_[3]=-1;RootedRequestDevToolsLayout(this);
  NoteBrowserClosed();
  FocusContent();
}

void RootedShell::NewPrivateWindow() {
  if (!main_window_) return;
  static const ULONG_PTR kMagic = 0x524F4F54;  // must match rooted_main.cc
  const std::wstring payload = L"private|";
  COPYDATASTRUCT cds;
  cds.dwData = kMagic;
  cds.cbData = static_cast<DWORD>((payload.size() + 1) * sizeof(wchar_t));
  cds.lpData = (PVOID)payload.c_str();
  ::SendMessageTimeoutW(main_window_, WM_COPYDATA, 0, (LPARAM)&cds,
                        SMTO_NORMAL, 2000, nullptr);
}

void RootedShell::NewWindow() {
  // Reuse the second-launch handoff: WM_COPYDATA "openwindow" to our own
  // window runs CreateRootedWindow with a fresh RootedShell.
  if (!main_window_) {
    return;
  }
  static const ULONG_PTR kMagic = 0x524F4F54;  // must match rooted_main.cc
  const std::wstring payload = L"openwindow";
  COPYDATASTRUCT cds;
  cds.dwData = kMagic;
  cds.cbData = static_cast<DWORD>((payload.size() + 1) * sizeof(wchar_t));
  cds.lpData = (PVOID)payload.c_str();
  ::SendMessageTimeoutW(main_window_, WM_COPYDATA, 0, (LPARAM)&cds,
                        SMTO_NORMAL, 2000, nullptr);
}

void RootedShell::PushEventTo(CefRefPtr<CefBrowser> browser,
                              const std::string& json) {
  if (!browser) {
    return;
  }
  CefRefPtr<CefFrame> frame = browser->GetMainFrame();
  if (!frame || !frame->IsValid()) {
    return;
  }
  const std::string js =
      "try{const e=JSON.parse(decodeURIComponent('"+UrlEncode(json)+"'));window.dispatchEvent(new CustomEvent('rooted-native',{detail:e}));window.__rootedEvent&&window.__rootedEvent(e);}catch(e){}";
  frame->ExecuteJavaScript(js, "rooted://app/internal", 0);
}

void RootedShell::OnOverlayClosed(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  if (ui_router_) {
    ui_router_->OnBeforeClose(browser);
  }
  if (overlay_osr_) { overlay_osr_->Detach(); overlay_osr_ = nullptr; }
  overlay_browser_ = nullptr;
  overlay_visible_ = false;RootedRequestDevToolsLayout(this);
  NoteBrowserClosed();
  FocusContent();
}

void RootedShell::CloseAll() {
  if (closing_) {
    return;
  }
  closing_ = true;
  RootedOmniboxShutdown(this);
  // Wipe secrets now, not when asynchronous OnBeforeClose eventually arrives.
  if (ui_browser_) RootedPasswordManagerCancelForBrowser(ui_browser_->GetIdentifier());
  for (const auto& tab : tabs_) if (tab.browser) RootedPasswordManagerCancelForBrowser(tab.browser->GetIdentifier());
  for (const auto& pooled : browser_pool_) RootedPasswordManagerCancelForBrowser(pooled->GetIdentifier());
  RootedExternalProtocolForgetWindow(main_window_);
  if (ui_handler_) ui_handler_->CancelAllImports();
  RootedCancelTabDrag(this);
  AiCancel(this);
  RootedTelegramWindowClosed(main_window_);
  if (ai_browser_) ai_browser_->GetHost()->CloseBrowser(true);
  if (downloads_browser_) downloads_browser_->GetHost()->CloseBrowser(true);
  if (shields_browser_) shields_browser_->GetHost()->CloseBrowser(true);
  RootedCloseDevTools(this);
  // Window destruction is asynchronous; all remaining HWNDs may already be closing.
  const bool last_window = (Primary() == nullptr);
  bool other_normal=false;for(const auto& [hwnd,other]:g_shells)other_normal=other_normal||(other&&other!=this&&!other->closing_&&!other->incognito_);
  if(!incognito_&&!other_normal)SaveSession(); // Do not overwrite the surviving window session with an empty transfer source.
  if(last_window){
    // A second launch must not adopt this hidden, dying window (cause C).
    if(main_window_)::SetPropW(main_window_,L"RootedExiting",reinterpret_cast<HANDLE>(1));
    // Confirmed in the close dialog: cancel, record «Отменено», release the
    // browsers kept for downloads of already closed tabs.
    ShutdownDownloads();
    AiBeginShutdown();if(g_pendingImports==0)RootedArmExitDeadline();}
  if (main_window_) {
    // 8.9.10.13 (OSR-PLAN stage 4): the CRT plays over the closing window
    // (osr_crt.cc); popups go first so the snapshot shows the browser itself.
    if (MotionDelay() > 0) {
      for (auto p : {menu_osr_, downloads_osr_, shields_osr_, overlay_osr_}) if (p) p->HideNow();
      if (overlay_browser_ && !overlay_osr_) ::ShowWindow(overlay_browser_->GetHost()->GetWindowHandle(), SW_HIDE);
      if (ai_stage_) ai_stage_->Stop();
      RootedCrtStart(main_window_);
    }
    ::ShowWindow(main_window_, SW_HIDE);  // instant visual close
  } else {
    NoteWindowClosed();  // window never finished attaching
  }
  if (overlay_browser_) {
    overlay_browser_->GetHost()->CloseBrowser(true);
  }
  if(error_browser_)error_browser_->GetHost()->CloseBrowser(true);
  if (menu_browser_) {
    menu_browser_->GetHost()->CloseBrowser(true);
  }
  if (session_browser_) {
    session_browser_->GetHost()->CloseBrowser(true);
  }
  for (auto& pooled : browser_pool_) {
    AiTabClosing(pooled->GetIdentifier());
    pooled->GetHost()->CloseBrowser(true);
  }
  browser_pool_.clear();
  pool_clients_.clear();
  for (const Tab& tab : tabs_) {
    if (tab.browser) {
      AiTabClosing(tab.browser->GetIdentifier());
      // Other windows stay open: a running download keeps its source browser.
      if (!last_window && KeepDownloadSource(tab.browser)) continue;
      tab.browser->GetHost()->CloseBrowser(true);
    }
  }
  tabs_.clear();
  if (ui_browser_) {
    ui_browser_->GetHost()->CloseBrowser(true);
  } else if(last_window && g_aliveBrowsers<=0) {
    NoteWindowClosed();
  }
  // A pending UI creation closes from AttachUi. Do not quit CEF prematurely.
  if (false && last_window) {
    // Disabled: never CefShutdown with live browser observers. Last-resort watchdog: quit if teardown is truly wedged. Must stay WELL
    // above normal exit time (~200ms) — quitting while CEF is still tearing
    // down browsers trips the observers_ CHECK (CEF 144 crash).
    CefPostDelayedTask(TID_UI, base::BindOnce(&RootedShell::ForceQuit), 15000);
  }
}

void RootedShell::DragWindow() {
  if (!main_window_) {
    return;
  }
  ::ReleaseCapture();
  ::PostMessageW(main_window_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
}

void RootedShell::Minimize() {
  if (main_window_) {
    ::ShowWindow(main_window_, SW_MINIMIZE);
  }
}

void RootedShell::MaxOrRestore() {
  if (!main_window_) {
    return;
  }
  ::ShowWindow(main_window_,
               ::IsZoomed(main_window_) ? SW_RESTORE : SW_MAXIMIZE);
}

void RootedShell::FocusContent() {
  if(error_overlay_visible_&&error_browser_){error_browser_->GetHost()->SetFocus(true);return;}
  if (CefRefPtr<CefBrowser> browser = ActiveBrowser()) {
    browser->GetHost()->SetFocus(true);
  }
}

void RootedShell::CloseWindow() {
  if (closing_) {
    return;
  }
  LOG(INFO) << "rooted: closeWindow, tabs=" << tabs_.size();
  if (tabs_.size() > 1 || ExitCancelsDownloads()) {
    ShowCloseConfirm();  // full-window overlay, Brave-style
  } else {
    CloseAll();  // single tab (or none): force close right away
  }
}

bool RootedShell::ExitCancelsDownloads() const {
  if (closing_ || ActiveDownloads() <= 0) return false;
  for (const auto& [hwnd, other] : g_shells)
    if (other && other != this && !other->closing_) return false;
  return true;
}

void RootedShell::ReorderTabs(std::vector<int64_t> order) {
  std::list<Tab> reordered;
  for (const int64_t id : order) {
    TabIt it = Find(id);
    if (it != tabs_.end()) {
      reordered.splice(reordered.end(), tabs_, it);
    }
  }
  // Any tabs missing from |order| keep their relative order at the end.
  reordered.splice(reordered.end(), tabs_);
  tabs_ = std::move(reordered);
  SendTabsState();
}

void RootedShell::Navigate(std::string url) {
  RootedOmniboxHide(this);
  if (url.empty()) {
    return;
  }
  if (!OmniboxHostPort(url) && RootedIsExternalProtocol(url)) {
    if (auto browser = ActiveBrowser()) RootedRequestExternalProtocol(main_window_, active_id_, browser, browser->GetMainFrame(), url, false);
    return;
  }
  RootedExternalProtocolInvalidate(main_window_);
  url = NormalizeUrl(url);
  TabIt it = Find(active_id_);
  if (it == tabs_.end()) {
    NewTab(url);
    return;
  }
  it->url = url;
  if (it->browser) {
    it->browser->GetMainFrame()->LoadURL(url);
    FocusContent();
  }
  SendTabsState();
}

bool RootedShell::AdoptPopupTab(bool foreground,
                                int64_t opener_id,
                                const std::string& url,
                                CefWindowInfo& window_info,
                                CefRefPtr<CefClient>& client,
                                CefBrowserSettings& settings) {
  CEF_REQUIRE_UI_THREAD();
  if (closing_ || !main_window_) return false;
  RootedExternalProtocolInvalidate(main_window_);
  if (foreground) {
    if (auto current = ActiveBrowser()) RootedPasswordManagerCancelForBrowser(current->GetIdentifier());
    ExitContentFullscreen();
  }
  Tab tab;
  tab.id = next_id_++;
  const int64_t new_id = tab.id;
  tab.url = url.empty() ? "about:blank" : url;
  tab.opener_id = opener_id;
  tab.loading = true;
  tab.created_at = ::GetTickCount64();
  // Hide the current content now; the popup browser attaches asynchronously.
  if (foreground) {
    if (auto current = ActiveBrowser()) ::ShowWindow(current->GetHost()->GetWindowHandle(), SW_HIDE);
    active_id_ = tab.id;
  }
  tab.client = new ContentClient(this, new_id);
  client = tab.client;
  tabs_.push_back(std::move(tab));

  RECT rc;
  ::GetClientRect(main_window_, &rc);
  // The popup lives inside the ROOTED window as a tab, never as a bare OS window.
  (void)rc;
  window_info.SetAsChild(main_window_, ContentRect());
  window_info.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
  window_info.style &= ~WS_VISIBLE;
  settings.background_color = RootedThemeSurfaceArgb();
  SendTabsState();
  return true;
}

int64_t RootedShell::NewTab(std::string url, bool activate) {
  if (closing_) return 0;
  const auto previous_id=active_id_;
  RootedExternalProtocolInvalidate(main_window_);
  if (activate) if (auto current = ActiveBrowser()) RootedPasswordManagerCancelForBrowser(current->GetIdentifier());
  if(activate)ExitContentFullscreen();
  const std::string load_url =
      url.empty() ? "rooted://app/newtab.html" : NormalizeUrl(url);
  Tab tab;
  tab.id = next_id_++;
  const int64_t new_id=tab.id;
  tab.url = load_url;
  tab.loading = true;
  tab.created_at = ::GetTickCount64();
  // Hide the previously active content NOW: the new browser attaches
  // asynchronously, and otherwise the old page stays visible under the new
  // tab's chip (the "content moved into the empty tab" bug).
  if (activate) {
    if (auto current = ActiveBrowser()) ::ShowWindow(current->GetHost()->GetWindowHandle(), SW_HIDE);
    active_id_ = tab.id;
  }

  if (!browser_pool_.empty() && !incognito_) {
    // Reuse a parked browser: no CreateBrowser, no CloseBrowser mid-session.
    tab.browser = browser_pool_.back();
    tab.client = pool_clients_.back();
    tab.client->set_tab_id(tab.id);
    browser_pool_.pop_back();
    pool_clients_.pop_back();
    tabs_.push_back(std::move(tab));
    HWND hwnd = tabs_.back().browser->GetHost()->GetWindowHandle();
    ::ShowWindow(hwnd, activate?SW_SHOWNOACTIVATE:SW_HIDE);
    RaiseContent(hwnd);
    tabs_.back().browser->GetMainFrame()->LoadURL(load_url);
    if(activate)tabs_.back().browser->GetHost()->SetFocus(true);
    Layout();
    SendTabsState();
    return new_id;
  }

  tab.client = new ContentClient(this, new_id);
  tabs_.push_back(std::move(tab));

  RECT rc;
  ::GetClientRect(main_window_, &rc);
  (void)rc;
  CefWindowInfo window_info;
  window_info.SetAsChild(main_window_, ContentRect());
  window_info.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
  CefBrowserSettings settings;
  settings.background_color = RootedThemeSurfaceArgb();
  window_info.style &= ~WS_VISIBLE;
  const bool created = CefBrowserHost::CreateBrowser(
      window_info, tabs_.back().client, load_url, settings, nullptr,
      incognito_ ? private_context_ : nullptr);
  if (!created) {
    // Roll the placeholder back out instead of leaving a ghost tab.
    LOG(ERROR) << "rooted: CreateBrowser failed for " << load_url;
    tabs_.pop_back();
    active_id_ = previous_id;
    if(auto b=ActiveBrowser())::ShowWindow(b->GetHost()->GetWindowHandle(),SW_SHOW);
  } else {
    NoteBrowserCreated();
  }
  SendTabsState();
  return created?new_id:0;
}

void RootedShell::CloseTab(int64_t id, bool user_initiated) {
  if (closing_) {
    return;
  }
  TabIt it = Find(id);
  if (it == tabs_.end()) {
    return;
  }
  // Settings «Закрытие последней вкладки»: confirm (default) / close / keep.
  // Only user actions (×, Ctrl+W, tab menu) close the window; automation,
  // window.close() and bulk closes keep the old «replace with new tab» path.
  if (user_initiated && tabs_.size() == 1) {
    const std::string mode = RootedLastTabCloseMode(RootedStorage::Setting("lastTabClose"));
    if (mode == "close") { if (ExitCancelsDownloads()) ShowCloseConfirm(); else CloseAll(); return; }
    if (mode == "confirm") { ShowCloseConfirm(); return; }
  }
  RootedExternalProtocolInvalidate(main_window_);
  if (it->browser) {
    CancelBrowserImports(it->browser->GetIdentifier());
    RootedPasswordManagerCancelForBrowser(it->browser->GetIdentifier());
    if (ui_router_) ui_router_->OnBeforeClose(it->browser);
  }
  if(id==content_fullscreen_tab_)ExitContentFullscreen();
  LOG(INFO) << "rooted tabs: close id=" << id;
  if(!it->url.empty()&&it->url!="about:blank"){closed_tabs_.push_front(it->url);if(closed_tabs_.size()>32)closed_tabs_.pop_back();if(!incognito_)RootedJumpListScheduleUpdate(closed_tabs_);}
  const bool was_active = (id == active_id_);
  // Closing the final tab opens a new-tab page; only explicit window close exits.
  if(tabs_.size()==1){NewTab("rooted://app/newtab.html");it=Find(id);if(tabs_.size()==1||it==tabs_.end())return;}
  const bool is_last = false;
  CefRefPtr<CefBrowser> browser = it->browser;
  CefRefPtr<ContentClient> client = it->client;
  const uint64_t created_at = it->created_at;

  // A script-opened tab returns to its opener, even after tab reordering.
  // If that tab was closed, use the adjacent surviving tab instead.
  TabIt next = tabs_.end();
  if (was_active && !is_last) {
    next = Find(it->opener_id);
    if (next == tabs_.end()) {
      next = std::next(it);
      if (next == tabs_.end()) next = std::prev(it);
    }
  }
  if(browser){AiTabClosing(browser->GetIdentifier());RootedCloseDevToolsForBrowser(browser->GetIdentifier());}
  auto closed=CefDictionaryValue::Create();closed->SetString("type","aiTabClosed");closed->SetInt("tabId",static_cast<int>(id));
  auto cv=CefValue::Create();cv->SetDictionary(closed);BroadcastAI(CefWriteJSON(cv,JSON_WRITER_DEFAULT));
  tabs_.erase(it);

  if (was_active) {
    // Switch to a neighbour immediately — browser teardown is async, so this
    // keeps the visible UI responsive instead of showing a stale gap.
    active_id_ = next->id;
    if (next->browser) {
      HWND hwnd = next->browser->GetHost()->GetWindowHandle();
      ::ShowWindow(hwnd, SW_SHOW);
      RaiseContent(hwnd);
      next->browser->GetHost()->SetFocus(true);
    }
  }
  Layout();
  SendTabsState();
  FocusContent();  // return focus to the page, not to the clicked button
  if (browser) {
    ::ShowWindow(browser->GetHost()->GetWindowHandle(), SW_HIDE);
    browser->GetHost()->SetAudioMuted(false);
    // Legacy pool (ROOTED_TAB_POOL=1 only): park one browser for reuse.
    if (TabPoolEnabled() && !incognito_ && browser_pool_.size() < 1 && client && !browser->IsPopup()) {
      browser->StopLoad();
      browser->GetMainFrame()->LoadURL("about:blank");
      browser_pool_.push_back(browser);
      pool_clients_.push_back(client);
    } else if (KeepDownloadSource(browser)) {
      // Its download still runs: CEF reports (and on 144 keeps) it only while
      // this browser lives. Closed by the registry once the download ends.
    } else {
      // At least 300 ms from now (as before) and 800 ms from creation.
      const uint64_t now = ::GetTickCount64();
      const uint64_t not_before = created_at + 800 > now ? created_at + 800 : now;
      CefPostDelayedTask(TID_UI, base::BindOnce(&CloseTabBrowserWhenSafe, browser,
                                                not_before, 0), 300);
    }
  }
}

void RootedShell::ActivateTab(int64_t id, bool focus) {
  RootedOmniboxHide(this);
  if (Find(id) == tabs_.end()) return;
  if(id!=active_id_)ExitContentFullscreen();
  if (id == active_id_ && Find(id) != tabs_.end()) {
    SendTabsState();
    return;
  }
  RootedExternalProtocolInvalidate(main_window_);
  if (CefRefPtr<CefBrowser> current = ActiveBrowser()) {
    RootedPasswordManagerCancelForBrowser(current->GetIdentifier());
    ::ShowWindow(current->GetHost()->GetWindowHandle(), SW_HIDE);
  }
  active_id_ = id;
  TabIt it = Find(id);
  if (it != tabs_.end() && it->browser) {
    HWND hwnd = it->browser->GetHost()->GetWindowHandle();
    ::ShowWindow(hwnd, focus ? SW_SHOW : SW_SHOWNOACTIVATE);
    RaiseContent(hwnd);
    if(focus)it->browser->GetHost()->SetFocus(true);
  }
  SyncErrorOverlay();
  Layout();
  SendTabsState();
}

void RootedShell::Back() {
  if (CefRefPtr<CefBrowser> browser = ActiveBrowser()) {
    RootedExternalProtocolInvalidate(main_window_);
    browser->GoBack();
  }
}

void RootedShell::Forward() {
  if (CefRefPtr<CefBrowser> browser = ActiveBrowser()) {
    RootedExternalProtocolInvalidate(main_window_);
    browser->GoForward();
  }
}

void RootedShell::Reload() {
  if (CefRefPtr<CefBrowser> browser = ActiveBrowser()) {
    RootedExternalProtocolInvalidate(main_window_);
    browser->Reload();
  }
}

void RootedShell::Stop() {
  if (CefRefPtr<CefBrowser> browser = ActiveBrowser()) {
    browser->StopLoad();
  }
}

void RootedShell::ToggleTabAudio(int64_t id) {
  TabIt it=Find(id);if(it==tabs_.end()||!it->browser)return;
  CefRefPtr<CefBrowserHost> host=it->browser->GetHost();
  const bool muted=!host->IsAudioMuted();
  host->SetAudioMuted(muted);it->muted=muted;SendTabsState();
}

// Tab «audible» = the main-frame media report OR any embedded frame that
// reported sound. Frames that are gone (removed, navigated away with the
// page) are dropped on every report; the main-frame script reports every 2 s.
void RootedShell::OnAudioState(int64_t id,bool audible) {
  CEF_REQUIRE_UI_THREAD();
  TabIt it=Find(id);if(it==tabs_.end())return;
  it->page_audible=audible;
  UpdateTabAudible(it);
}

void RootedShell::OnFrameAudio(int64_t id,const std::string& frame_id,bool audible) {
  CEF_REQUIRE_UI_THREAD();
  TabIt it=Find(id);if(it==tabs_.end()||frame_id.empty())return;
  if(!audible)it->audible_frames.erase(frame_id);
  else if(it->audible_frames.size()<64)it->audible_frames.insert(frame_id);
  UpdateTabAudible(it);
}

void RootedShell::UpdateTabAudible(TabIt it) {
  for(auto f=it->audible_frames.begin();f!=it->audible_frames.end();){
    auto frame=it->browser?it->browser->GetFrameByIdentifier(*f):nullptr;
    if(!frame||!frame->IsValid())f=it->audible_frames.erase(f);else ++f;
  }
  const bool audible=it->page_audible||!it->audible_frames.empty();
  if(it->audible==audible)return;
  it->audible=audible;
  if(it->browser)it->muted=it->browser->GetHost()->IsAudioMuted();
  SendTabsState();
}

void RootedShell::CycleTab(int direction) {
  if (tabs_.size() < 2) {
    return;
  }
  TabIt it = Find(active_id_);
  if (it == tabs_.end()) {
    return;
  }
  if (direction > 0) {
    ++it;
    if (it == tabs_.end()) {
      it = tabs_.begin();
    }
  } else {
    it = it == tabs_.begin() ? std::prev(tabs_.end()) : std::prev(it);
  }
  ActivateTab(it->id);
}

void RootedShell::FocusOmnibox() {
  if (!ui_browser_) {
    return;
  }
  ui_browser_->GetHost()->SetFocus(true);
  PushEvent("{\"type\":\"focusOmnibox\"}");
}

void RootedShell::ReopenClosedTab(){if(closed_tabs_.empty())return;auto url=closed_tabs_.front();closed_tabs_.pop_front();NewTab(url);}
void RootedShell::ActivateTabByIndex(int index,bool last){if(tabs_.empty())return;auto it=last?std::prev(tabs_.end()):tabs_.begin();if(!last){index=(std::max)(1,index);for(int i=1;i<index&&std::next(it)!=tabs_.end();++i)++it;}ActivateTab(it->id);}
void RootedShell::ToggleActiveBookmark(){auto it=Find(active_id_);if(it==tabs_.end())return;RootedStorage::ToggleBookmark(it->url,it->title,it->fav);NotifyBookmarksChanged();SendTabsState();}
void RootedShell::FocusPageSearch(){auto b=ActiveBrowser();if(!b||!b->GetMainFrame())return;b->GetHost()->SetFocus(true);b->GetMainFrame()->ExecuteJavaScript("(()=>{const x=document.querySelector('input[type=search],#search,#q');if(x){x.focus();x.select&&x.select();}})()",b->GetMainFrame()->GetURL(),0);}

void RootedShell::AttachUi(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  if (closing_) {
    // The window was closed while the UI browser was being created; closing
    // a fresh browser synchronously crashes CEF 144, so defer.
    CefPostDelayedTask(TID_UI, base::BindOnce(&CloseBrowserDeferred, browser),
                       300);
    return;
  }
  ui_browser_ = browser;
  Layout();
}
void RootedShell::AdjustZoom(double delta){page_zoom_level_=(std::max)(-5.0,(std::min)(5.0,page_zoom_level_+delta));auto b=ActiveBrowser();if(b)b->GetHost()->SetZoomLevel(page_zoom_level_);const int percent=static_cast<int>(std::lround(std::pow(1.2,page_zoom_level_)*100.0));PushEvent("{\"type\":\"zoom\",\"percent\":"+std::to_string(percent)+"}");}
void RootedShell::ResetZoom(){page_zoom_level_=0;auto b=ActiveBrowser();if(b){if(b->GetMainFrame()&&RootedTrustedPage(b->GetMainFrame()->GetURL().ToString()))RootedApplyUiZoom(b);else b->GetHost()->SetZoomLevel(0);}PushEvent("{\"type\":\"zoom\",\"percent\":100}");}
void RootedShell::PrintActive(){auto b=ActiveBrowser();if(b)b->GetHost()->Print();}

void RootedShell::OnUiClosed(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  if (ui_router_) {
    ui_router_->OnBeforeClose(browser);
  }
  ui_browser_ = nullptr;
  if (ui_handler_) ui_handler_->CancelAllImports();
  if(main_window_){RootedExternalProtocolForgetWindow(main_window_);g_shells.erase(main_window_);::DestroyWindow(main_window_);main_window_=nullptr;}
  NoteWindowClosed();
  NoteBrowserClosed();
}

void RootedShell::AttachBrowser(int64_t id, CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  TabIt it = Find(id);
  if (it == tabs_.end()) {
    // Tab was closed while its browser was still creating; closing a fresh
    // browser synchronously crashes CEF, so defer.
    CefPostDelayedTask(TID_UI, base::BindOnce(&CloseBrowserDeferred, browser), 300);
    return;
  }
  it->browser = browser;
  HWND hwnd = browser->GetHost()->GetWindowHandle();
  ::ShowWindow(hwnd, id == active_id_ ? SW_SHOW : SW_HIDE);
  RaiseContent(hwnd);
  Layout();
}

void RootedShell::OnTabClosed(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  RootedExternalProtocolInvalidate(main_window_);
  CancelBrowserImports(browser->GetIdentifier());
  if(ui_router_)ui_router_->OnBeforeClose(browser);
  // window.close() may reach here without a UI CloseTab command.
  for(auto it=tabs_.begin();it!=tabs_.end();++it)if(it->browser && it->browser->IsSame(browser)){
    const auto id=it->id;
    auto next=Find(it->opener_id);
    if(next==tabs_.end()){
      next=std::next(it);
      if(next==tabs_.end()&&it!=tabs_.begin())next=std::prev(it);
    }
    const int64_t return_id=next==tabs_.end()?0:next->id;
    tabs_.erase(it);
    if(!closing_){
      auto ev=CefDictionaryValue::Create();ev->SetString("type","aiTabClosed");ev->SetInt("tabId",static_cast<int>(id));
      auto v=CefValue::Create();v->SetDictionary(ev);BroadcastAI(CefWriteJSON(v,JSON_WRITER_DEFAULT));
      if(tabs_.empty())NewTab("rooted://app/newtab.html");
      else if(id==active_id_)ActivateTab(return_id);
    }break;
  }
  for(size_t i=0;i<browser_pool_.size();)if(browser_pool_[i]->IsSame(browser)){
    browser_pool_.erase(browser_pool_.begin()+i);pool_clients_.erase(pool_clients_.begin()+i);
  }else ++i;
  NoteBrowserClosed();
  SendTabsState();
}

void RootedShell::OnTitle(int64_t id, std::string title) {
  TabIt it = Find(id);
  if (it == tabs_.end()) {
    return;
  }
  it->title = std::move(title);
  // History was recorded at load end (OnLoading). Title churn here only
  // refreshes the stored entry — never dates, never counts.
  if (!it->seed && !it->url.empty() && it->url.rfind("rooted://", 0) != 0 &&
      it->url == it->hist_url) {
    RootedStorage::UpdateVisitMeta(it->url, it->title, it->fav);
  }
  SendTabsState();
}

void RootedShell::OnFavicon(int64_t id, std::string icon_url) {
  TabIt it = Find(id);
  if (it == tabs_.end()) {
    return;
  }
  if (it->fav == icon_url) {
    return;
  }
  it->fav = std::move(icon_url);
  // The favicon usually lands after the visit was recorded — backfill it.
  RootedStorage::UpdateVisitFav(it->url, it->fav);
  SendTabsState();
}

void RootedShell::OnUrl(int64_t id, std::string url) {
  TabIt it = Find(id);
  if (it == tabs_.end()) {
    return;
  }
  if (it->url != url) it->fav.clear();
  it->url = std::move(url);
  SendTabsState();
}

void RootedShell::OnNavStarted(int64_t id, const std::string& url,
                               uint32_t transition) {
  TabIt it = Find(id);
  if (it == tabs_.end()) {
    return;
  }
  ++it->nav_version;
  it->nav_url = url;
  it->nav_transition = transition;
  it->nav_failed = false;
  // Keep the ROOTED error surface until something else really commits: DNS
  // probes and retry hops re-enter the SAME url, and clearing here handed the
  // tab back to Chromium's built-in error page mid-flight.
  if(it->error_code==0||it->error_url.empty()||url!=it->error_url){
    it->error_code=0;it->http_status=0;it->error_text.clear();it->error_url.clear();it->error_nav_version=-1;
  }
  if(RootedStorage::Setting("errorPages")!="chromium"&&url.rfind("rooted://",0)!=0)EnsureErrorOverlay();
  if(id==active_id_)SyncErrorOverlay();
  HideMenu();  // navigating away closes the floating menu
  auto event=CefDictionaryValue::Create();
  event->SetInt("tabId",static_cast<int>(id));event->SetString("url",url);
  event->SetDouble("navigationVersion",static_cast<double>(it->nav_version));
  auto value=CefValue::Create();value->SetDictionary(event);
  RootedAutomationEmit("nav.started",CefWriteJSON(value,JSON_WRITER_DEFAULT));
}

void RootedShell::OnNavFailed(int64_t id) {
  TabIt it = Find(id);
  if (it != tabs_.end()) {
    it->nav_failed = true;
    auto event=CefDictionaryValue::Create();event->SetInt("tabId",static_cast<int>(id));
    event->SetBool("ok",false);event->SetString("url",it->url);
    auto value=CefValue::Create();value->SetDictionary(event);
    RootedAutomationEmit("nav.completed",CefWriteJSON(value,JSON_WRITER_DEFAULT));
  }
}

void RootedShell::OnHttpStatus(int64_t id,int status){
  auto it=Find(id);if(it==tabs_.end())return;it->http_status=status;
  if(id==active_id_&&it->error_code!=0)SyncErrorOverlay();
}
void RootedShell::OnPageError(int64_t id,int code,std::string text,std::string url){
  auto it=Find(id);if(it==tabs_.end())return;
  it->error_code=code;it->error_text=std::move(text);it->error_url=std::move(url);it->error_nav_version=it->nav_version;
  if(id==active_id_)SyncErrorOverlay();
}
void RootedShell::OnPageLoadFinished(int64_t id,const std::string& url,int status){
  auto it=Find(id);if(it==tabs_.end())return;
  const bool chrome_error=url.rfind("chrome-error:",0)==0||url.rfind("chrome://network-error",0)==0;
  if(status>=400&&it->http_status==0)it->http_status=status;
  if(it->error_code==0&&chrome_error&&RootedStorage::Setting("errorPages")!="chromium"){
    // Catch-all: Chromium committed its own error document and we never saw a
    // matching OnLoadError. Adopt it so the built-in page is never left up.
    it->error_code=-2;it->error_text="ERR_FAILED";it->error_url=it->nav_url.empty()?it->url:it->nav_url;
    it->error_nav_version=it->nav_version;
    if(id==active_id_)SyncErrorOverlay();
    return;
  }
  if(it->error_code!=0&&!chrome_error&&it->error_nav_version!=it->nav_version){
    // A later navigation committed a real document: the error is stale.
    it->error_code=0;it->http_status=0;it->error_text.clear();it->error_url.clear();it->error_nav_version=-1;
    if(id==active_id_)SyncErrorOverlay();
    return;
  }
  if(it->error_code!=0&&id==active_id_)SyncErrorOverlay();
}
void RootedShell::EnsureErrorOverlay(){
  if(error_browser_||error_overlay_creating_||closing_)return;
  error_overlay_creating_=true;
  CefWindowInfo wi;wi.SetAsChild(main_window_,ContentRect());
  wi.runtime_style=CEF_RUNTIME_STYLE_ALLOY;wi.style&=~WS_VISIBLE;CefBrowserSettings bs;bs.background_color=RootedThemeSurfaceArgb();
  if(CefBrowserHost::CreateBrowser(wi,new ErrorOverlayClient(this),"rooted://app/error.html",bs,nullptr,nullptr))NoteBrowserCreated();else error_overlay_creating_=false;
}
void RootedShell::AttachErrorOverlay(CefRefPtr<CefBrowser> browser){
  CEF_REQUIRE_UI_THREAD();if(closing_){CefPostDelayedTask(TID_UI,base::BindOnce(&CloseBrowserDeferred,browser),300);return;}
  error_browser_=browser;error_overlay_creating_=false;error_overlay_ready_=false;::ShowWindow(browser->GetHost()->GetWindowHandle(),SW_HIDE);Layout();
}
void RootedShell::ErrorOverlayReady(){CEF_REQUIRE_UI_THREAD();error_overlay_ready_=true;SyncErrorOverlay();}
void RootedShell::OnErrorOverlayClosed(CefRefPtr<CefBrowser> browser){
  CEF_REQUIRE_UI_THREAD();if(ui_router_)ui_router_->OnBeforeClose(browser);error_browser_=nullptr;error_overlay_ready_=false;error_overlay_creating_=false;error_overlay_visible_=false;NoteBrowserClosed();
}
void RootedShell::SyncErrorOverlay(){
  auto it=Find(active_id_);const bool custom=RootedStorage::Setting("errorPages")!="chromium";
  const bool want=custom&&it!=tabs_.end()&&it->error_code!=0;error_overlay_visible_=want;
  if(it!=tabs_.end()&&it->browser)::ShowWindow(it->browser->GetHost()->GetWindowHandle(),want?SW_HIDE:SW_SHOWNOACTIVATE);
  if(!want){if(error_browser_)::ShowWindow(error_browser_->GetHost()->GetWindowHandle(),SW_HIDE);Layout();return;}
  EnsureErrorOverlay();
  if(error_browser_&&error_overlay_ready_){
    const std::string event="{\"type\":\"pageError\",\"code\":"+std::to_string(it->error_code)+",\"text\":\""+EscapeJson(it->error_text)+"\",\"url\":\""+EscapeJson(it->error_url)+"\",\"httpStatus\":"+std::to_string(it->http_status)+"}";
    PushEventTo(error_browser_,event);::ShowWindow(error_browser_->GetHost()->GetWindowHandle(),SW_SHOWNOACTIVATE);error_browser_->GetHost()->SetFocus(true);
  }
  Layout();
}
void RootedShell::RetryPageError(){auto it=Find(active_id_);if(it==tabs_.end()||it->error_url.empty())return;const std::string url=it->error_url;it->error_code=0;SyncErrorOverlay();it->browser->GetMainFrame()->LoadURL(url);it->browser->GetHost()->SetFocus(true);}
void RootedShell::OnLoading(int64_t id, bool loading, bool can_back,
                            bool can_forward) {
  TabIt it = Find(id);
  if (it == tabs_.end()) {
    return;
  }
  it->loading = loading;
  it->can_back = can_back;
  it->can_forward = can_forward;
  if (!loading && !it->seed) {
    // A load just settled: record ONE visit, Chromium-style. The nav
    // snapshot's flags decide: pure redirect hops (server/JS redirects that
    // are not the chain end) are merged into the chain and not recorded.
    const uint32_t t = it->nav_transition;
    const bool redirect_hop =
        (t & TT_IS_REDIRECT_MASK) && !(t & TT_CHAIN_END_FLAG);
    if (!it->nav_failed && !it->nav_url.empty() &&
        it->nav_url.rfind("rooted://", 0) != 0 &&
        it->url != it->hist_url && !redirect_hop && !incognito_) {
      it->hist_url = it->url;
      RootedStorage::AddVisit(it->url, it->title, it->fav);
      RootedJumpListTouch();  // «Недавние»
      LOG(INFO) << "rooted: visit recorded " << it->url;
    }
    it->nav_failed = false;
    it->nav_url.clear();  // a stale snapshot must never fire next settle
  }
  if (it->seed && !loading) {
    // Restored tab's first load settled: baseline, no visit recorded.
    it->seed = false;
    it->hist_url = it->url;
    it->nav_url.clear();
  }
  if(!loading){
    auto event=CefDictionaryValue::Create();event->SetInt("tabId",static_cast<int>(id));
    event->SetBool("ok",!it->nav_failed);event->SetString("url",it->url);
    event->SetString("title",it->title);event->SetBool("canBack",can_back);
    event->SetBool("canForward",can_forward);auto value=CefValue::Create();
    value->SetDictionary(event);RootedAutomationEmit("nav.completed",CefWriteJSON(value,JSON_WRITER_DEFAULT));
  }
  SendTabsState();
}

std::string RootedShell::ActivePageKind() const {
  const Tab* tab = nullptr;
  for (const auto& t : tabs_) if (t.id == active_id_) { tab = &t; break; }
  if (!tab) return "rooted";  // window start: the new tab page
  const std::string& url = tab->url;
  // tab.url changes when the navigation commits (address change), so the top
  // strip switches with the page, not when a load merely starts.
  if (tab->error_code != 0 || url.rfind("chrome-error:", 0) == 0 || url.rfind("chrome://network-error", 0) == 0) return "error";
  if (url.rfind("view-source:", 0) == 0) return "viewSource";
  if (url.empty() || url.rfind("rooted://", 0) == 0) return "rooted";
  std::string lower = url.substr(0, (std::min)(url.size(), static_cast<size_t>(2048)));
  for (auto& c : lower) c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
  if (lower.rfind("data:application/pdf", 0) == 0) return "pdf";
  // PDF by the URL path (CEF does not report the MIME type of the main document here).
  const size_t end = lower.find_first_of("?#");
  const std::string path = lower.substr(0, end);
  if (path.size() > 4 && path.compare(path.size() - 4, 4, ".pdf") == 0) return "pdf";
  return "web";
}

RootedShell::TabIt RootedShell::Find(int64_t id) {
  for (auto it = tabs_.begin(); it != tabs_.end(); ++it) {
    if (it->id == id) {
      return it;
    }
  }
  return tabs_.end();
}

CefRefPtr<CefBrowser> RootedShell::ActiveBrowser() {
  TabIt it = Find(active_id_);
  return it != tabs_.end() ? it->browser : nullptr;
}

void RootedShell::SendTabsState() {
  std::string json = "{\"type\":\"tabs\",\"active\":";
  json += std::to_string(active_id_);
  json += ",\"tabs\":[";
  bool first = true;
  for (const Tab& tab : tabs_) {
    if (!first) {
      json += ",";
    }
    first = false;
    json += "{\"id\":";
    json += std::to_string(tab.id);
  json += ",\"url\":\"";
  json += EscapeJson(tab.url);
  json += "\",\"fav\":\"";
  json += EscapeJson(tab.fav);
  json += "\",\"title\":\"";
  json += EscapeJson(tab.title);
  json += "\",\"loading\":";
    json += tab.loading ? "true" : "false";
    json += ",\"star\":";
    json += RootedStorage::IsBookmarked(tab.url) ? "true" : "false";
    json += ",\"canBack\":";
    json += tab.can_back ? "true" : "false";
    json += ",\"canForward\":";
    json += tab.can_forward ? "true" : "false";
    json += ",\"audible\":";
    json += tab.audible ? "true" : "false";
    json += ",\"muted\":";
    json += tab.muted ? "true" : "false";
    json += "}";
  }
  json += "],\"bookmarks\":";
  json += RootedStorage::BookmarksArrayJson();
  json += ",\"showBar\":";
  json += RootedStorage::Setting("showBar") == "0" ? "false" : "true";
  const bool audio_viz = RootedStorage::Setting("audioVisualizer") != "0";
  const std::string viz_style = RootedStorage::Setting("audioVizStyle");
  const bool tab_mode = AudioVizTabMode();
  json += ",\"audioViz\":";
  json += audio_viz ? "true" : "false";
  json += ",\"audioVizStyle\":\"";
  json += RootedAudioVizStyleId(viz_style) ? viz_style : "bars";
  json += "\",\"audioVizScope\":\"";
  json += tab_mode ? "tab" : "browser";
  json += "\",\"audioVizOrder\":\"";
  json += RootedAudioVizOrderId(RootedStorage::Setting("audioVizOrder"));
  json += "\",\"audioVizFade\":\"";
  json += RootedAudioVizFadeId(RootedStorage::Setting("audioVizFade"));
  json += "\",\"audioVizFadeStrength\":";
  json += RootedAudioVizFadeStrength(RootedStorage::Setting("audioVizFadeStrength"));
  // OWNER-REQUESTS-8.9.10.6 §3: "" = not set by the user (theme decides).
  json += ",\"audioVizRound\":\"";
  json += RootedAudioVizRoundId(RootedStorage::Setting("audioVizRound"));
  // 8.9.10.9 · «Учитывать громкость» (owner notes 2026-10-08 #10): default on.
  const bool viz_volume = RootedStorage::Setting("audioVizVolume") != "0";
  json += "\",\"audioVizVolume\":";
  json += viz_volume ? "true" : "false";
  json += "}";
  PushEvent(json);
  // The bars follow the loudness (Windows volume included) unless the user
  // switched «Учитывать громкость» off; then the volume monitor stays idle.
  RootedAudioVisualizerUseWindowsVolume(audio_viz && viz_volume);
  // Tab mode: only the active, audible tab runs its page analyser. Calling
  // __rootedVizTap(1) again is a no-op, and it re-arms after a reload.
  int64_t tap = 0;
  if (audio_viz && tab_mode) {
    auto active = Find(active_id_);
    if (active != tabs_.end() && active->audible && !active->muted && active->browser) tap = active->id;
  }
  if (viz_tap_tab_ && viz_tap_tab_ != tap) {
    auto previous = Find(viz_tap_tab_);
    if (previous != tabs_.end() && previous->browser && previous->browser->GetMainFrame())
      previous->browser->GetMainFrame()->ExecuteJavaScript("window.__rootedVizTap&&window.__rootedVizTap(0)", "", 0);
  }
  if (tap) {
    auto active = Find(tap);
    if (active->browser->GetMainFrame())
      active->browser->GetMainFrame()->ExecuteJavaScript("window.__rootedVizTap&&window.__rootedVizTap(1)", "", 0);
  }
  if (tap != viz_tap_tab_) { page_viz_tab_ = 0; page_viz_time_ = 0; }
  viz_tap_tab_ = tap;
  RootedAudioVisualizerSetActive(AudioLoopbackWanted());
  RootedAutomationEmit("tabs.changed", TabsForAI());
  Layout();
}

void RootedShell::SendWinState() {
  const bool maxed = main_window_ && ::IsZoomed(main_window_);
  PushEvent(std::string("{\"type\":\"winstate\",\"maximized\":") +
            (maxed ? "true" : "false") + "}");
}

void RootedShell::PushEvent(const std::string& json) {
  if (!ui_browser_) {
    return;
  }
  CefRefPtr<CefFrame> frame = ui_browser_->GetMainFrame();
  if (!frame || !frame->IsValid()) {
    return;
  }
  // The payload travels URL-encoded inside a JS string literal: no quote,
  // brace or newline from the data can ever break the enclosing JS again.
  const std::string js =
      "try{window.__rootedEvent&&window.__rootedEvent(JSON.parse("
      "decodeURIComponent('" + UrlEncode(json) + "')));}catch(e){window."
      "cefQuery&&window.cefQuery({request:JSON.stringify({cmd:'debugPush',"
      "err:String(e)})});}";
  frame->ExecuteJavaScript(js, "rooted://app/internal", 0);
}

void RootedShell::PresentAfterResize(){
  // Invalidate(PET_VIEW) is OSR-only; these browsers own HWNDs.
  std::vector<CefRefPtr<CefBrowser>> surfaces={ui_browser_,ActiveBrowser()};
  if(ai_visible_)surfaces.push_back(ai_browser_);
  if(menu_visible_)surfaces.push_back(menu_browser_);
  if(downloads_visible_)surfaces.push_back(downloads_browser_);
  if(shields_visible_)surfaces.push_back(shields_browser_);
  for(auto& browser:surfaces)if(browser&&browser->GetHost()){
    auto host=browser->GetHost();host->NotifyMoveOrResizeStarted();
    ::RedrawWindow(host->GetWindowHandle(),nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_NOERASE);
  }
}

// Module page observers registered after a page loaded reach it here.
void RootedShell::ReinjectModuleObservers(){
  for(const auto& pair:g_shells){auto s=pair.second;if(!s||s->closing_)continue;
    for(const auto& tab:s->tabs_)if(tab.browser&&tab.browser->GetMainFrame()&&!RootedTrustedPage(tab.url))RootedModuleExtInjectObservers(tab.browser->GetMainFrame());}
}

void RootedShell::SettingsChanged(){
  const std::string e=std::string("{\"type\":\"settingsChanged\",\"locale\":\"")+RootedUi().locale()+"\",\"design\":"+RootedDesignJson()+",\"moduleDesignOverrides\":"+RootedModuleV2DesignJson()+"}";
  RootedModuleV2SystemChanged();  // system.watch subscribers
  for(const auto& pair:g_shells){auto s=pair.second;if(!s||s->closing_)continue;RootedRefreshTaskbarIcon(s->main_window_);s->SendTabsState();s->PushEventTo(s->ui_browser_,e);s->PushEventTo(s->menu_browser_,e);s->PushEventTo(s->ai_browser_,e);s->PushEventTo(s->error_browser_,e);s->PushEventTo(s->downloads_browser_,e);s->PushEventTo(s->shields_browser_,e);s->PushEventTo(s->session_browser_,e);
    // The close confirmation is hidden for reuse. Its next presentation
    // receives counts, not a new document, so keep its language current too.
    s->PushEventTo(s->overlay_browser_,e);
    RootedOmniboxSettingsChanged(s,e);for(const auto& tab:s->tabs_)if(RootedTrustedPage(tab.url))s->PushEventTo(tab.browser,e);else if(tab.browser)RootedApplyAllScrollbars(tab.browser);for(auto b:{s->ui_browser_,s->menu_browser_,s->ai_browser_,s->downloads_browser_,s->shields_browser_,s->session_browser_})if(b&&b->GetMainFrame())RootedModuleV2InjectFrame(b->GetMainFrame());for(const auto& tab:s->tabs_)if(tab.browser&&RootedTrustedPage(tab.url)&&tab.browser->GetMainFrame())RootedModuleV2InjectFrame(tab.browser->GetMainFrame());s->SyncErrorOverlay();s->Layout();RootedRefreshDevTools(s);}
  // E3: «Масштаб интерфейса» applies live: zoom every UI surface, then
  // re-lay out the native rects with the new RootedUiDpi().
  static double applied_ui_scale=1.0;const double ui_scale=RootedUiScale();if(std::fabs(ui_scale-applied_ui_scale)>0.001){applied_ui_scale=ui_scale;
  for(const auto& pair:g_shells){auto s=pair.second;if(!s||s->closing_)continue;for(auto b:{s->ui_browser_,s->menu_browser_,s->ai_browser_,s->error_browser_,s->downloads_browser_,s->shields_browser_,s->session_browser_})RootedApplyUiZoom(b);for(const auto& tab:s->tabs_)if(tab.browser&&RootedTrustedPage(tab.url))RootedApplyUiZoom(tab.browser);if(s->main_window_)s->Layout();}}
  // AI-CHAT-STYLES-PLAN §10: the AI window shape follows «Вид ИИ-чата» live.
  static std::string applied_ai_style="\x01";const std::string ai_style=RootedStorage::Setting("aiChatStyle");
  if(ai_style!=applied_ai_style){applied_ai_style=ai_style;for(const auto& pair:g_shells){auto s=pair.second;if(s&&!s->closing_)s->Layout();}}
}

int RootedShell::MotionDelay(){BOOL enabled=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0);return enabled&&RootedStorage::Setting("motion")!="none"?200:0;}

void ContentClient::OnLoadEnd(CefRefPtr<CefBrowser> browser,CefRefPtr<CefFrame> f,int status){
  // E3: rooted:// pages in tabs follow «Масштаб интерфейса».
  if(f&&f->IsMain()&&RootedTrustedPage(f->GetURL().ToString()))RootedApplyUiZoom(browser);
  RootedApplyPageScrollbars(f);RootedShieldsInjectCosmetics(f);RootedModuleV2InjectFrame(f);
  // Reconcile the ROOTED error surface with what actually committed: some
  // failures (DNS probe reloads, https-only fallbacks, redirect chains)
  // commit Chromium's own error document without a fresh OnLoadError, and a
  // retry that finally succeeds has to drop the overlay again.
  if(f&&f->IsMain())shell_->OnPageLoadFinished(tab_id_,f->GetURL().ToString(),status);
  // Last: consent may destroy the shell in its nested native message loop.
  RootedPasswordManagerLoadFinished(browser, f, status, PasswordActiveResolver(shell_->NativeWindow()));
}

void RootedShell::NotifyBookmarksChanged(){RootedJumpListTouch();  // «Сайты» in the taskbar menu
  for(const auto& entry:g_shells)if(entry.second&&!entry.second->closing_)entry.second->SendTabsState();}
