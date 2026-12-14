#pragma once

#include <windows.h>

#include <cstdint>
#include <memory>
#include <list>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <deque>
#include "import_wizard.h"
#include "session_osr.h"
#include "osr_popup.h"
#include "osr_ai.h"

#include "include/cef_app.h"
#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/cef_context_menu_handler.h"
#include "include/cef_display_handler.h"
#include "include/cef_download_handler.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/cef_keyboard_handler.h"
#include "include/cef_life_span_handler.h"
#include "include/cef_load_handler.h"
#include "include/cef_request_context.h"
#include "include/cef_request_handler.h"
#include "include/cef_resource_request_handler.h"
#include "include/wrapper/cef_helpers.h"
#include "include/wrapper/cef_message_router.h"

class RootedShell;

// Height of the HTML chrome strip in CSS pixels: tabstrip 34px + toolbar
// 30px (nav + omnibox) + bookmarks bar 26px = 90px. The Win32 child browser
// needs physical pixels — convert via RootedShell::ToolbarH(), otherwise
// Windows display scaling clips the strip.
inline constexpr int kToolbarH = 90;

// 8.9.9.9: служебные окна (интерфейс, панели ИИ/загрузок/щитов, меню, оверлеи,
// подсказки омнибокса) никогда не создают нативных окон-попапов. Ссылка
// target=_blank / window.open из них: http(s) и rooted:// — вкладка ROOTED,
// внешний протокол — обычный диалог, остальное блокируется. Всегда true.
bool RootedRouteUiPopup(RootedShell* shell, CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefFrame> frame, const std::string& url,
                        CefLifeSpanHandler::WindowOpenDisposition disposition,
                        bool user_gesture);
// E3 (8.9.9.9): applies «Масштаб интерфейса» to a trusted UI browser.
void RootedApplyUiZoom(CefRefPtr<CefBrowser> browser);

#define ROOTED_UI_NO_NATIVE_POPUPS(SHELL)                                              \
  bool OnBeforePopup(CefRefPtr<CefBrowser> popup_opener, CefRefPtr<CefFrame> popup_frame, \
                     int, const CefString& popup_url, const CefString&,                \
                     CefLifeSpanHandler::WindowOpenDisposition popup_disposition,       \
                     bool popup_gesture, const CefPopupFeatures&, CefWindowInfo&,       \
                     CefRefPtr<CefClient>&, CefBrowserSettings&,                        \
                     CefRefPtr<CefDictionaryValue>&, bool*) override {                  \
    return RootedRouteUiPopup(SHELL, popup_opener, popup_frame, popup_url.ToString(),   \
                              popup_disposition, popup_gesture);                        \
  }

// ---------------------------------------------------------------------------
// UIClient hosts the rooted://app chrome layer. Routes window.cefQuery()
// commands (tabs/navigation) into RootedShell via the browser-side router.
class UIClient : public CefClient, public CefLifeSpanHandler, public CefLoadHandler, public CefKeyboardHandler, public CefContextMenuHandler {
 public:
  explicit UIClient(RootedShell* shell) : shell_(shell) {}
  // Chrome layer menu: a tab menu on a tab (context_menu.cc), the default
  // edit menu in text fields, nothing elsewhere (no Back/Print/View source).
  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override { return this; }
  void OnBeforeContextMenu(CefRefPtr<CefBrowser>,CefRefPtr<CefFrame>,CefRefPtr<CefContextMenuParams>,CefRefPtr<CefMenuModel>) override;
  bool OnContextMenuCommand(CefRefPtr<CefBrowser>,CefRefPtr<CefFrame>,CefRefPtr<CefContextMenuParams>,int, CefContextMenuHandler::EventFlags) override;
  CefRefPtr<CefKeyboardHandler> GetKeyboardHandler() override { return this; }
  bool OnPreKeyEvent(CefRefPtr<CefBrowser>, const CefKeyEvent&, CefEventHandle, bool*) override;

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
  ROOTED_UI_NO_NATIVE_POPUPS(shell_)

  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;
  void OnLoadEnd(CefRefPtr<CefBrowser> browser,
                 CefRefPtr<CefFrame> frame,
                 int http_status_code) override;

  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                CefProcessId source_process,
                                CefRefPtr<CefProcessMessage> message) override;

 private:
  RootedShell* shell_;
  int64_t menu_tab_ = 0;

  IMPLEMENT_REFCOUNTING(UIClient);
  DISALLOW_COPY_AND_ASSIGN(UIClient);
};

// ---------------------------------------------------------------------------
// ContentClient hosts one web tab (a regular http(s) page).
class ContentClient : public CefClient,
                      public CefLifeSpanHandler,
                      public CefDisplayHandler,
                      public CefLoadHandler,
                      public CefRequestHandler,
                      public CefFocusHandler,
                      public CefKeyboardHandler,
                      public CefContextMenuHandler {
 public:
  ContentClient(RootedShell* shell, int64_t tab_id)
      : shell_(shell), tab_id_(tab_id) {}

  // Called when a parked browser from the pool is reused for a new tab.
  void set_tab_id(int64_t id) { tab_id_ = id; }
  void Rebind(RootedShell* shell,int64_t id) { shell_=shell; tab_id_=id; }

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
  CefRefPtr<CefDownloadHandler> GetDownloadHandler() override;
  CefRefPtr<CefFocusHandler> GetFocusHandler() override { return this; }
  CefRefPtr<CefKeyboardHandler> GetKeyboardHandler() override { return this; }

  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override { return this; }
  void OnBeforeContextMenu(CefRefPtr<CefBrowser>,CefRefPtr<CefFrame>,CefRefPtr<CefContextMenuParams>,CefRefPtr<CefMenuModel>) override;
  bool OnContextMenuCommand(CefRefPtr<CefBrowser>,CefRefPtr<CefFrame>,CefRefPtr<CefContextMenuParams>,int, CefContextMenuHandler::EventFlags) override;

  // CefRequestHandler: fires ONLY for real navigations (click, typed URL,
  // JS location change) — server redirects inside one load never reach it.
  // This is the trigger that arms history recording.
  bool OnBeforeBrowse(CefRefPtr<CefBrowser> browser,
                      CefRefPtr<CefFrame> frame,
                      CefRefPtr<CefRequest> request,
                      bool user_gesture,
                      bool is_redirect) override;

  // CefRequestHandler: opens that no script can reference (link clicks with
  // rel=noopener, ctrl/middle/shift clicks). An ordinary click stays in the
  // current tab here; only an explicit gesture creates a tab.
  bool OnOpenURLFromTab(CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefFrame> frame,
                        const CefString& target_url,
                        CefRequestHandler::WindowOpenDisposition target_disposition,
                        bool user_gesture) override;

  void OnRenderProcessTerminated(CefRefPtr<CefBrowser> browser,
      TerminationStatus status, int error_code, const CefString& error_string) override;

  // Ф4: every page request passes through Shields (src/shields.cc) for ad and
  // tracker blocking, utm/fbclid cleanup, https upgrades and referrer trimming.
  CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(
      CefRefPtr<CefBrowser> browser,
      CefRefPtr<CefFrame> frame,
      CefRefPtr<CefRequest> request,
      bool is_navigation,
      bool is_download,
      const CefString& request_initiator,
      bool& disable_default_handling) override;

  // CefLifeSpanHandler:
  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
  bool DoClose(CefRefPtr<CefBrowser> browser) override;
  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;

  void OnFullscreenModeChange(CefRefPtr<CefBrowser>, bool fullscreen) override;

  // CefDisplayHandler:
  void OnTitleChange(CefRefPtr<CefBrowser> browser,
                     const CefString& title) override;
  void OnAddressChange(CefRefPtr<CefBrowser> browser,
                       CefRefPtr<CefFrame> frame,
                       const CefString& url) override;
  void OnFaviconURLChange(CefRefPtr<CefBrowser> browser,
                          const std::vector<CefString>& icon_urls) override;
  void OnLoadingStateChange(CefRefPtr<CefBrowser> browser,
                            bool is_loading,
                            bool can_go_back,
                            bool can_go_forward) override;

  // No CefAudioHandler: in CEF an audio handler CAPTURES the stream (the
  // sound goes to the handler instead of the speakers). The tab «audible»
  // state comes from the page media report (module_api_v2.cc).

  // CefKeyboardHandler:
  bool OnPreKeyEvent(CefRefPtr<CefBrowser> browser,
                     const CefKeyEvent& event,
                     CefEventHandle os_event,
                     bool* is_keyboard_shortcut) override;

  bool OnSetFocus(CefRefPtr<CefBrowser>, FocusSource source) override;
  // CefFocusHandler: clicking the page dismisses the floating menu.
  void OnGotFocus(CefRefPtr<CefBrowser> browser) override;

  // CefLoadHandler:
  void OnLoadError(CefRefPtr<CefBrowser> browser,
                   CefRefPtr<CefFrame> frame,
                   ErrorCode errorCode,
                   const CefString& errorText,
                   const CefString& failedUrl) override;
  void OnLoadEnd(CefRefPtr<CefBrowser> browser,
                 CefRefPtr<CefFrame> frame,
                 int http_status_code) override;

  // CefLifeSpanHandler: popups (target=_blank, window.open) become tabs.
  bool OnBeforePopup(CefRefPtr<CefBrowser> browser,
                     CefRefPtr<CefFrame> frame,
                     int popup_id,
                     const CefString& target_url,
                     const CefString& target_frame_name,
                     CefLifeSpanHandler::WindowOpenDisposition target_disposition,
                     bool user_gesture,
                     const CefPopupFeatures& popupFeatures,
                     CefWindowInfo& windowInfo,
                     CefRefPtr<CefClient>& client,
                     CefBrowserSettings& settings,
                     CefRefPtr<CefDictionaryValue>& extra_info,
                     bool* no_javascript_access) override;

  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                CefProcessId source_process,
                                CefRefPtr<CefProcessMessage> message) override;

 private:
  RootedShell* shell_;
  int64_t tab_id_;

  IMPLEMENT_REFCOUNTING(ContentClient);
  DISALLOW_COPY_AND_ASSIGN(ContentClient);
};

// ---------------------------------------------------------------------------
// Browser-side handler for window.cefQuery() commands coming from the chrome
// UI page.
class UiCommandHandler : public CefMessageRouterBrowserSide::Handler {
 public:
  explicit UiCommandHandler(RootedShell* shell) : shell_(shell) {}

  bool OnQuery(CefRefPtr<CefBrowser> browser,
               CefRefPtr<CefFrame> frame,
               int64_t query_id,
               const CefString& request,
               bool persistent,
               CefRefPtr<Callback> callback) override;

  void OnQueryCanceled(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                       int64_t query_id) override;
  void CancelBrowserImports(int browser_id);
  void CancelAllImports();

 private:
  struct ImportQuery {
    RootedImportHandle operation;
    CefRefPtr<Callback> callback;
    bool completed = false;
  };
  struct ImportState {
    bool closing = false;
    std::map<std::pair<int, int64_t>, std::shared_ptr<ImportQuery>> queries;
    std::map<int, std::shared_ptr<ImportQuery>> latest;
  };
  bool HandleImport(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                    int64_t query_id, CefRefPtr<CefDictionaryValue> request,
                    CefRefPtr<Callback> callback);
  std::shared_ptr<ImportState> imports_ = std::make_shared<ImportState>();
  RootedShell* shell_;

  DISALLOW_COPY_AND_ASSIGN(UiCommandHandler);
};

// ---------------------------------------------------------------------------
// ConfirmClient hosts the full-window close-confirmation overlay
// (rooted://app/confirm.html) shown above everything when the user closes a
// window that has more than one tab.
class ConfirmClient : public CefClient, public CefLifeSpanHandler {
 public:
  // 8.9.10.13: osr != null -> off-screen confirm (osr_popup.cc).
  explicit ConfirmClient(RootedShell* shell, CefRefPtr<RootedOsrSurface> osr = nullptr) : shell_(shell), osr_(osr) {}

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefRenderHandler> GetRenderHandler() override { return osr_.get(); }
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return osr_.get(); }
  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override { return osr_.get(); }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return osr_.get(); }  // 8.9.10.16: renderer hang/crash -> osr.log
  ROOTED_UI_NO_NATIVE_POPUPS(shell_)

  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;

  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                CefProcessId source_process,
                                CefRefPtr<CefProcessMessage> message) override;

 private:
  RootedShell* shell_;
  CefRefPtr<RootedOsrSurface> osr_;

  IMPLEMENT_REFCOUNTING(ConfirmClient);
  DISALLOW_COPY_AND_ASSIGN(ConfirmClient);
};

// ---------------------------------------------------------------------------
// ErrorOverlayClient hosts rooted://app/error.html in one reusable native child
// above the content browser. It never navigates the failed tab, so history and
// F5 retain Chromium semantics.
class ErrorOverlayClient : public CefClient, public CefLifeSpanHandler, public CefLoadHandler, public CefKeyboardHandler {
 public:
  explicit ErrorOverlayClient(RootedShell* shell) : shell_(shell) {}
  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
  CefRefPtr<CefKeyboardHandler> GetKeyboardHandler() override { return this; }
  ROOTED_UI_NO_NATIVE_POPUPS(shell_)
  bool OnPreKeyEvent(CefRefPtr<CefBrowser>,const CefKeyEvent&,CefEventHandle,bool*) override;
  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;
  void OnLoadEnd(CefRefPtr<CefBrowser> browser,CefRefPtr<CefFrame> frame,int status) override;
  bool OnProcessMessageReceived(CefRefPtr<CefBrowser>,CefRefPtr<CefFrame>,CefProcessId,CefRefPtr<CefProcessMessage>) override;
 private:
  RootedShell* shell_;
  IMPLEMENT_REFCOUNTING(ErrorOverlayClient);
  DISALLOW_COPY_AND_ASSIGN(ErrorOverlayClient);
};

// ---------------------------------------------------------------------------
// SessionClient hosts the startup session-restore prompt
// (rooted://app/session.html) — a full-window overlay that asks the user
// whether to reopen tabs from the previous run.
class SessionClient : public CefClient, public CefLifeSpanHandler, public CefFocusHandler {
 public:
  // 8.9.10.12: osr != null -> windowless strip (render/display/context menu
  // handled by RootedSessionOsr, a RootedOsrSurface); null -> the classic windowed strip.
  explicit SessionClient(RootedShell* shell, CefRefPtr<RootedSessionOsr> osr = nullptr) : shell_(shell), osr_(osr) {}

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefRenderHandler> GetRenderHandler() override { return osr_.get(); }
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return osr_.get(); }
  // 8.9.10.13: the shared OSR surface also drops the (windowless) context menu.
  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override { return osr_.get(); }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return osr_.get(); }  // 8.9.10.16: renderer hang/crash -> osr.log
  ROOTED_UI_NO_NATIVE_POPUPS(shell_)
  CefRefPtr<CefFocusHandler> GetFocusHandler() override { return this; }
  bool OnSetFocus(CefRefPtr<CefBrowser>, FocusSource source) override {
    return source == FOCUS_SOURCE_NAVIGATION;
  }

  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;

  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                CefProcessId source_process,
                                CefRefPtr<CefProcessMessage> message) override;

 private:
  RootedShell* shell_;
  CefRefPtr<RootedSessionOsr> osr_;

  IMPLEMENT_REFCOUNTING(SessionClient);
  DISALLOW_COPY_AND_ASSIGN(SessionClient);
};

// ---------------------------------------------------------------------------
// MenuClient hosts the full-window main-menu overlay (rooted://app/menu.html)
// opened from the ≡ button; the card sits top-right, backdrop closes it.
class MenuClient : public CefClient, public CefLifeSpanHandler {
 public:
  // 8.9.10.13: osr != null -> off-screen menu (osr_popup.cc).
  explicit MenuClient(RootedShell* shell, CefRefPtr<RootedOsrSurface> osr = nullptr) : shell_(shell), osr_(osr) {}

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefRenderHandler> GetRenderHandler() override { return osr_.get(); }
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return osr_.get(); }
  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override { return osr_.get(); }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return osr_.get(); }  // 8.9.10.16: renderer hang/crash -> osr.log
  ROOTED_UI_NO_NATIVE_POPUPS(shell_)

  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;

  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                CefProcessId source_process,
                                CefRefPtr<CefProcessMessage> message) override;

 private:
  RootedShell* shell_;
  CefRefPtr<RootedOsrSurface> osr_;

  IMPLEMENT_REFCOUNTING(MenuClient);
  DISALLOW_COPY_AND_ASSIGN(MenuClient);
};

// ---------------------------------------------------------------------------
// DownloadClient: saves files to %USERPROFILE%\Downloads\RootedBrowser
// (Telegram-style app subfolder) and notifies the chrome UI.
// One registry per process (DOWNLOADS-STALL-ANALYSIS, causes A/B/D): a
// download outlives its tab and window; CEF only reports it through the
// client of the browser that started it, so that browser is kept alive
// (hidden, detached from any window) until the download is finished.
class DownloadClient : public CefClient, public CefDownloadHandler {
 public:
  static DownloadClient* Get();

  CefRefPtr<CefDownloadHandler> GetDownloadHandler() override { return this; }

  bool OnBeforeDownload(CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefDownloadItem> download_item,
                        const CefString& suggested_name,
                        CefRefPtr<CefBeforeDownloadCallback> callback) override;
  void OnDownloadUpdated(CefRefPtr<CefBrowser> browser,
                         CefRefPtr<CefDownloadItem> download_item,
                         CefRefPtr<CefDownloadItemCallback> callback) override;

 public:
  std::map<int,CefRefPtr<CefDownloadItemCallback>> controls;
  std::map<uint32_t,int> ids;
  std::map<int,std::string> states;
  std::map<int,std::string> live;
  std::map<int,std::wstring> paths;
  std::map<int,int> sources;  // download id -> source browser id
  // «Сохранить как…» просит системный диалог ровно для одной загрузки.
  void PromptNext(){prompt_next_=true;}
  // start/progress/paused only; an interrupted item waits for «Повторить».
  bool IsActive(int id) const;
  int ActiveCount() const;
  // The browser still delivers updates for a download worth waiting for.
  bool BrowserBusy(int browser_id) const;
  // Takes a closed tab's browser off its window; false = close it normally.
  bool Keep(CefRefPtr<CefBrowser> browser);
  void BrowserGone(int browser_id);
  bool Control(int id, const std::string& action);
  // «Убрать» for a row that is not active: cancels a waiting item.
  bool Forget(int id);
  // «Повторить» for an item that cannot Resume(): a new request from the
  // original address into the same row and file (fresh signed GitHub links).
  bool Restart(int id);
  void RetryStuck(int id);
  bool CanRetry(int id, const std::string& reason) const;
  std::string LiveJson(int* count) const;
  // Last window closes: cancel, record final status, release kept browsers.
  void Shutdown();
 private:
  DownloadClient() = default;
  void Finish(int id, uint32_t item);
  void ReleaseIdle();
  std::map<int,CefRefPtr<CefBrowser>> kept_;  // browser id -> hidden browser
  struct Origin{std::string url;CefRefPtr<CefBrowser> browser;bool incognito=false;};
  std::map<int,Origin> origins_;  // download id -> where it came from
  struct Again{int id=0;std::wstring path;int browser_id=0;};
  std::map<std::string,Again> restarts_;  // original url -> row waiting for OnBeforeDownload
  HWND keeper_=nullptr;
  bool prompt_next_=false;

  IMPLEMENT_REFCOUNTING(DownloadClient);
  DISALLOW_COPY_AND_ASSIGN(DownloadClient);
};

// ---------------------------------------------------------------------------
// RootedShell owns one browser WINDOW: the chrome UI browser, its tabs, and
// the event flow between them. All public methods run on the browser UI
// thread. Multiple windows = multiple shells; the app quits when the last
// one closes.
class RootedShell {
 public:
  // Read-only lookup for subsystems that must route events to the shell that
  // owns a given HWND (e.g. desktop notifications). Null if unregistered.
  static RootedShell* ForWindow(HWND hwnd) {
    const auto it = g_shells.find(hwnd);
    return it == g_shells.end() ? nullptr : it->second;
  }
  // Phase 6 automation routes process-wide commands through the first live
  // shell while preserving explicit tab ownership for tab-scoped commands.
  static RootedShell* Primary();
  static void CloseAllWindows();
  // App exit sequencing: quit only after every window is gone AND every
  // browser has fired OnBeforeClose (else CEF aborts in destruction).
  static void NotifyBookmarksChanged();
  static void NoteWindowOpened() {
    ++g_aliveWindows;
    // Accepted asynchronous CreateBrowser requests are pre-counted;
    // AttachUi must not count the same request twice.
  }
  static void NoteImportStarted() { ++g_pendingImports; }
  static void NoteImportFinished();
  static void NoteBrowserCreated() { ++g_aliveBrowsers; }
  static void NoteBrowserClosed() {
    if (g_aliveBrowsers > 0) {
      --g_aliveBrowsers;
    }
    if (g_aliveWindows <= 0 && g_aliveBrowsers <= 0 && g_pendingImports == 0) {
      CefQuitMessageLoop();
    }
  }
  static void NoteWindowClosed() {
    if (--g_aliveWindows <= 0) {
      // Some OnBeforeClose callbacks (e.g. parked browsers) may lag behind;
      // give them a moment, then quit regardless — CefShutdown cleans up.
      CefPostDelayedTask(TID_UI, base::BindOnce(&QuitIfIdle), 200);
    }
  }
  static void QuitIfIdle() {
    if (g_aliveWindows <= 0 && g_aliveBrowsers <= 0 && g_pendingImports == 0) {
      CefQuitMessageLoop();
    }
  }
  // Emergency exit valve: normal teardown relies on every browser firing
  // OnBeforeClose; when CEF 144 stalls on one of them the process used to
  // linger invisibly with all its subprocesses. CefQuitMessageLoop is
  // idempotent, so a late watchdog call is a harmless no-op on normal exit.
  static void ForceQuit() { CefQuitMessageLoop(); }
 public:
  void Init(HWND main_window);
  // Private window: in-memory request context (no disk cookies/cache), no
  // history, session, closed-tab or jump-list records. Call before Init().
  void SetIncognito(bool incognito);
  bool incognito() const { return incognito_; }
  void Layout();
  void RaiseContent(HWND hwnd);
  void CloseAll();

  // Commands from the UI page (UiCommandHandler):
  void Navigate(std::string url);
  int64_t NewTab(std::string url, bool activate = true);
  // Adopts the browser CEF is about to create for window.open()/target=_blank
  // as a real ROOTED tab. Letting CEF create it keeps window.open() returning a
  // live window, so sites stop reporting "your browser is blocking popups".
  bool AdoptPopupTab(bool foreground,
                     int64_t opener_id,
                     const std::string& url,
                     CefWindowInfo& window_info,
                     CefRefPtr<CefClient>& client,
                     CefBrowserSettings& settings);
  // user_initiated: ×, Ctrl+W, tab context menu — honours «lastTabClose».
  void CloseTab(int64_t id, bool user_initiated = false);
  void ActivateTab(int64_t id, bool focus = true);
  void Back();
  void Forward();
  void Reload();
  void Stop();
  void ToggleTabAudio(int64_t id);
  void SendTabsState();
  // {"type":"winstate","maximized":bool} — the maxbtn glyph follows it.
  void SendWinState();
  void PushEventTo(CefRefPtr<CefBrowser> browser, const std::string& json);

  // Window management (frameless custom chrome):
  void DragWindow();
  void Minimize();
  void MaxOrRestore();
  bool HandleGlobalKey(const CefKeyEvent& event);
  bool IsFullscreen() const { return browser_fullscreen_ || content_fullscreen_tab_ != 0; }
  void ToggleFullscreen();
  void ContentFullscreen(int64_t id, bool enter);
  void ExitContentFullscreen();
  void ApplyFullscreen();
  static RootedShell* OwnerForTab(int64_t id);
  static bool ForwardTab(int64_t id);
  static void BroadcastAI(const std::string& json);
  // Toolbar audio visualizer frames (audio_visualizer.cc) for windows with a playing tab.
  static void BroadcastAudioViz(const std::string& json);
  static bool AnyAudibleTab();
  // Per-tab spectrum (Settings → «Где показывать» = «Только на вкладке со звуком»):
  // frames from the active tab's page analyser (cmd audioVizBands).
  bool OnPageAudioViz(CefRefPtr<CefBrowser> browser, CefRefPtr<CefDictionaryValue> request,
                      CefRefPtr<CefMessageRouterBrowserSide::Callback> callback);
  static bool AudioVizTabMode();
  static bool AudioLoopbackWanted();
  // Tab context menu (context_menu.cc): the chrome page reports the right-clicked
  // tab on pointerdown, the menu itself is CEF's (same look as the page menu).
  void SetTabContextTarget(int64_t id) { tab_context_target_ = id; tab_context_time_ = ::GetTickCount64(); }
  int64_t TakeTabContextTarget();
  bool BuildTabContextMenu(int64_t id, CefRefPtr<CefMenuModel> model);
  void RunTabContextCommand(int64_t id, int command);
  static void ReinjectModuleObservers();
  void FocusContent();
  // Ask for confirmation when several tabs are open; force-close otherwise.
  void CloseWindow();
  void ReorderTabs(std::vector<int64_t> order);
  void ShowCloseConfirm();
  void HideCloseConfirm();
  bool ConfirmVisible() const { return overlay_visible_; }
  void ShowMenu();
  void HideMenu();
  void MenuToggle();  // ≡ button: open if closed, close if open
  void PopupReady(CefRefPtr<CefBrowser> browser,const std::string& page);
  void BeginMenuMotion(bool show); void TickMenuMotion();
  void BeginSessionMotion(bool show); void TickSessionMotion(); void PositionSessionWindow(); void StackSessionWindow();
  int SessionMotionY(const CefRect& r) const;
  bool MenuVisible() const { return menu_visible_; }
  bool DevToolsBlocked() const { return IsFullscreen() || menu_visible_ || downloads_visible_ || shields_visible_ || overlay_visible_ || session_visible_; }
  // Card-sized rect (top-right, DPI-scaled) the floating menu occupies.
  CefRect MenuRect() const;
  // DPI-scaled rect of a centered card dialog (wCss x hCss in CSS px).
  CefRect CenteredRect(int w_css, int h_css) const;
  CefRect SessionRect() const;
  // 8.9.10.12 OSR strip: window that currently hosts the strip (layered OSR
  // child or the windowed browser HWND), its rect (strip + glow margins),
  // and the end of the page-driven hide motion.
  HWND SessionHwnd() const;
  CefRect SessionOsrRect() const;
  void FinishSessionHide(int serial);
  bool SessionIsOsr() const { return session_osr_ != nullptr; }
  void NewPrivateWindow();  // same handoff, "private|" payload
  void NewWindow();  // spawns a second Rooted window via the WM_COPYDATA path
  void ShowDevTools(int inspectX=-1,int inspectY=-1);
  void PromptNextDownload();  // следующая загрузка спросит путь
  HWND NativeWindow() const {return main_window_;}
  bool IsClosing() const {return closing_;}
  // Last live window + running downloads: closing it cancels them.
  bool ExitCancelsDownloads() const;
  CefRect NativeChromeRect() const {return ChromeRect();}
  void ComposeAI(const std::string& text);
  bool AskFromOmnibox(const std::string& text,const std::string& request_id);
  void BeforeAuxiliaryClose(CefRefPtr<CefBrowser> b) { if(ui_router_)ui_router_->OnBeforeClose(b); }
  std::string AutomationAIStatus() const;
  void SendAIUnread();void ReadAI();void ReplyReady(const std::string& title,const std::string& summary="");void OpenAIResult();
  bool AIVisibleToUser() const;
  static int MotionDelay();
  void SettingsChanged();
  void PresentAfterResize();
  void ContextToAI(int64_t tab,const std::string& text,const std::string& url,bool send,
                   const std::string& context_kind="",int x=0,int y=0);
  void MoveTabOut(int64_t id, int x, int y, bool physical = false);
  bool IsChrome(CefRefPtr<CefBrowser> b) const {return ui_browser_ && b && b->IsSame(ui_browser_);}
  bool CanDragTab(int64_t id) {auto t=Find(id);return !closing_&&t!=tabs_.end()&&t->browser&&t->browser->IsValid();}
  std::string TabTitle(int64_t id) {auto t=Find(id);return t==tabs_.end()?"":t->title;}
  void ChromeEvent(const std::string& json) {PushEvent(json);}
  // Opens a fresh Rooted window with |url| via the WM_COPYDATA handoff.
  void NewWindowWithUrl(const std::string& url);
  // Transient download toast/event to the chrome UI page.
  static void PushDownloadEvent(const std::string& json);
  // Opens a finished download file by storage id.
  void OpenDownload(int id);
  void OnFavicon(int64_t id, std::string icon_url);
  void OnAudioState(int64_t id, bool audible);
  // Embedded frame sound (cefQuery «frameAudio» from a non-main frame).
  void OnFrameAudio(int64_t id, const std::string& frame_id, bool audible);
  void SaveSession();
  static std::vector<std::string> LoadSavedSession();
  static void SetSessionPath(std::wstring path);
  static void RegisterShell(HWND hwnd, RootedShell* shell);
  static RootedShell* FindShellForPoint(int screen_x, int screen_y,
                                        RootedShell* exclude);

  // Startup session prompt: ask the user before reopening the previous run.
  void PromptRestoreSession(std::vector<std::string> urls);
  void RestoreSessionFromPrompt();
  void RestoreSessionTabs(std::vector<std::string> urls, int64_t placeholder);
  void DiscardSessionPrompt();
  void ShowSessionPrompt();
  void HideSessionPrompt();

  // Commands from content tabs (keyboard shortcuts):
  int64_t ActiveId() const { return active_id_; }
  // OWNER-REQUESTS-8.9.10.6 §2 «Фон в области вкладок»: kind of the active tab —
  // "rooted" | "error" | "pdf" | "viewSource" | "web" (by the committed URL).
  std::string ActivePageKind() const;
  CefRefPtr<CefBrowser> ActiveBrowser();
  // Ф4: Shields needs the URL of the tab the panel is talking about.
  std::string ActiveTabUrl() const;
  void CycleTab(int direction);
  void FocusOmnibox();
  void FocusPageSearch();
  void AdjustZoom(double delta);
  void ResetZoom();
  void PrintActive();
  void ReopenClosedTab();
  void ActivateTabByIndex(int index, bool last = false);
  void ToggleActiveBookmark();

  // Forwarded from UIClient::OnProcessMessageReceived.
  bool HandleUiMessage(CefRefPtr<CefBrowser> browser,
                       CefRefPtr<CefFrame> frame,
                       CefProcessId source_process,
                       CefRefPtr<CefProcessMessage> message) {
    return ui_router_ && ui_router_->OnProcessMessageReceived(
                             browser, frame, source_process, message);
  }

  void CancelBrowserImports(int browser_id) { if (ui_handler_) ui_handler_->CancelBrowserImports(browser_id); }
  void BeforeContentBrowse(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame);
  void ContentRendererTerminated(CefRefPtr<CefBrowser> browser);

  // Callbacks from the clients:
  void AttachUi(CefRefPtr<CefBrowser> browser);
  void OnUiClosed(CefRefPtr<CefBrowser> browser);
  void AttachOverlay(CefRefPtr<CefBrowser> browser);
  void OnOverlayClosed(CefRefPtr<CefBrowser> browser);
  void AttachMenu(CefRefPtr<CefBrowser> browser);
  void OnMenuClosed(CefRefPtr<CefBrowser> browser);
  void AttachSession(CefRefPtr<CefBrowser> browser);
  void OnSessionClosed(CefRefPtr<CefBrowser> browser);
  void AttachBrowser(int64_t id, CefRefPtr<CefBrowser> browser);  void OnTabClosed(CefRefPtr<CefBrowser> browser);
  void OnTitle(int64_t id, std::string title);
  // Main-frame navigation hop (fires once per redirect hop): stores the
  // nav snapshot. Chromium semantics: record at load end, skip redirect hops.
  void OnNavStarted(int64_t id, const std::string& url, uint32_t transition);
  void OnNavFailed(int64_t id);
  void OnPageError(int64_t id,int code,std::string text,std::string url);
  void OnPageLoadFinished(int64_t id, const std::string& url, int http_status);
  void OnHttpStatus(int64_t id,int status);
  void SyncErrorOverlay(); void EnsureErrorOverlay(); void RetryPageError();
  void AttachErrorOverlay(CefRefPtr<CefBrowser> browser); void ErrorOverlayReady(); void OnErrorOverlayClosed(CefRefPtr<CefBrowser> browser);
  void OnUrl(int64_t id, std::string url);
  void OnLoading(int64_t id, bool loading, bool can_back, bool can_forward);

 public:
  // Дочерние панели, привязанные к тулбару: боковая панель ИИ,
  // загрузки и (V6.7) меню щитов текущего сайта.
  enum class PanelKind { Ai, Downloads, Shields };
  CefRefPtr<CefDownloadHandler> DownloadsHandler() { return CefRefPtr<CefDownloadHandler>(DownloadClient::Get()); }
  static void NotifyAIConfig();
  void ToggleAI();
  void SetAIVisible(bool visible);
  void BeginAIMotion(bool show);
  bool BeginAISnapshotMotion(bool show);  // 8.9.10.13 OSR-PLAN stage 3
  std::string AiSnapKey() const;
  void TickAIMotion();
  void SendAIMotionState();
  static void FinishHideAI(RootedShell* s,int serial);
  static void FinishHideMenu(RootedShell* s,int serial); void ToggleDownloads(); void HideDownloads();
  // V6.7 — щиты открываются такой же дочерней панелью, как загрузки.
  void ToggleShields(); void HideShields();
  void ToolbarMotion(PanelKind kind,bool show);
  // 8.9.10.4: native reveal of the downloads/shields popups (like the menu).
  void TickToolbarMotion();
  void ApplyToolbarClip(PanelKind kind);
  bool ShieldsVisible() const { return shields_visible_; }
  CefRect DownloadsRect() const;
  CefRect ShieldsRect() const;
  void AttachPanel(CefRefPtr<CefBrowser> browser, PanelKind kind);
  void ClosePanel(CefRefPtr<CefBrowser> browser, PanelKind kind);
  bool HandlePanelCommand(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefDictionaryValue>, CefRefPtr<CefMessageRouterBrowserSide::Callback>);
  // 8.9.10.13 (OSR-PLAN §5.1): toolbar button rects reported by the chrome
  // page with the toggle commands. 0 menu, 1 downloads, 2 shields, 3 AI, 4 close.
  enum PopupAnchor { kAnchorMenu = 0, kAnchorDownloads, kAnchorShields, kAnchorAi, kAnchorClose, kAnchorCount };
  void NotePopupAnchor(int which, CefRefPtr<CefDictionaryValue> d);
  RECT PopupAnchorRect(int which, const CefRect& card) const;
  rooted::osr::Effect PopupEffect(const char* scope, rooted::osr::Timing* timing) const;
  void PlaceOsrPopup(CefRefPtr<RootedOsrPopup> popup, const CefRect& card, int which);
  bool IsAI(CefRefPtr<CefBrowser> b) const { return ai_browser_ && b->IsSame(ai_browser_); }
  void AiEvent(const std::string& s);
  // v8.9.3 — команда управления из Telegram. Доставляется панели ИИ; если панель
  // ещё не создана, открывает её и ставит событие в очередь до aiReady.
  void TelegramCommand(const std::string& text);
  int TabIdForBrowser(CefRefPtr<CefBrowser> browser) const;
  CefRefPtr<CefBrowser> BrowserForAI(int id) { auto s=OwnerForTab(id); if(!s)return nullptr; auto it=s->Find(id); return it->browser; }
  std::string TabsForAI();
  std::string pending_ai_prompt_;
  bool DownloadControl(int id, const std::string& action);
  std::string AllDownloadsJson();
  // 1 removed, 0 failed (file/row), -1 still active.
  static int RemoveDownloadRow(int id, bool delete_file);
  static void ClearDownloadRows(bool delete_files);
  static void DownloadSourceClosed(CefRefPtr<CefBrowser> browser);
  static bool KeepDownloadSource(CefRefPtr<CefBrowser> browser);
  static int ActiveDownloads();
  static void ShutdownDownloads();
  int NavVersion(int id) { auto s=OwnerForTab(id); return s?s->Find(id)->nav_version:-1; }
 private:
  CefRefPtr<CefBrowser> ai_browser_, downloads_browser_, shields_browser_;
  bool ai_ready_=false,downloads_ready_=false,shields_ready_=false;
  int toolbar_motion_serial_=0;
  struct ToolbarAnim{double progress=0.0,from=0.0,to=0.0;ULONGLONG started=0;int duration=220;bool active=false;int clip[4]{-1,-1,-1,-1};};
  ToolbarAnim toolbar_anim_[2];  // [0] downloads, [1] shields
  // 8.9.10.13: off-screen popups (null = windowed path / kill switch).
  CefRefPtr<RootedOsrPopup> menu_osr_, downloads_osr_, shields_osr_, overlay_osr_;
  // 8.9.10.13 (OSR-PLAN stage 3): AI snapshot stage, its cache and the rest rect.
  CefRefPtr<RootedAiStage> ai_stage_;
  bool ai_snap_hold_ = false;  // live AI window kept hidden under the opening snapshot
  rooted::osr::Image ai_snap_image_;
  RECT ai_snap_rect_{0, 0, 0, 0};
  std::string ai_snap_key_;
  RECT ai_rest_rect_{0, 0, 0, 0};
  int ai_rest_radius_ = 0;
  bool ai_rest_valid_ = false;
  // No cached snapshot (first open, size/theme/design changed): the chat is
  // laid out at rest with an empty window region while DevTools takes its
  // picture (osr_ai.h RootedAiDevToolsShot), then the open plays from it.
  bool ai_priming_ = false, ai_prime_capturing_ = false;
  int ai_prime_serial_ = 0, ai_prime_radius_ = 0;
  RECT ai_prime_rect_{0, 0, 0, 0};
  std::string ai_prime_key_, ai_prime_failed_key_;
  void BeginAiPrime(const std::string& key);
  void AiPrimeStep(int serial);
  void AiPrimeCapture(int serial);
  void AiPrimeDone(int serial, bool ok, rooted::osr::Image image);
  void CancelAiPrime();
  RECT popup_anchor_[kAnchorCount]{};
  bool popup_anchor_set_[kAnchorCount]{};
  std::vector<std::string> pending_ai_events_;
  int ai_width_=410;
  int ai_motion_serial_=0,menu_motion_serial_=0;
  bool ai_motion_active_=false;
  double ai_motion_progress_=0.0,ai_motion_from_=0.0,ai_motion_to_=0.0;
  ULONGLONG ai_motion_started_=0;
  int ai_motion_duration_=560;
  std::string ai_motion_mode_="macos";
  int ai_clip_width_=-1,ai_clip_height_=-1,ai_clip_radius_=0,ai_clip_full_h_=-1;  // cached AI window region (§10)
  bool ai_visible_=false, ai_creating_=false, downloads_visible_=false, downloads_creating_=false, shields_visible_=false, shields_creating_=false;
  static int g_aliveWindows;
  static int g_aliveBrowsers;
  static int g_pendingImports;
  static std::wstring g_sessionPath;
  static std::map<HWND, RootedShell*> g_shells;

  std::deque<std::string> closed_tabs_;
  bool incognito_ = false;
  CefRefPtr<CefRequestContext> private_context_;
  struct Tab {
    int nav_version = 0;
    int64_t id = 0;
    int64_t opener_id = 0;  // Stable tab id, not its position in the tab strip.
    int sidebar_scroll = 0; // Survives rooted:// origin changes within this tab.
    CefRefPtr<CefBrowser> browser;
    CefRefPtr<ContentClient> client;
    std::string url;
    std::string title;
    std::string fav;
    std::string hist_url;  // last URL recorded into history for this tab
    bool seed = false;     // restored from session: first load is not a visit
    // In-flight navigation snapshot (Chromium-style, set per OnBeforeBrowse
    // hop; the LAST hop before load end carries the chain verdict flags).
    std::string nav_url;
    uint32_t nav_transition = 0;
    bool nav_failed = false;
    int error_code = 0;
    int http_status = 0;
    std::string error_text;
    std::string error_url;
    int error_nav_version = -1;  // nav_version that produced error_code
    bool loading = false;
    bool can_back = false;
    bool can_forward = false;
    bool audible = false;          // page_audible || audible_frames
    bool page_audible = false;     // main-frame media report
    std::set<std::string> audible_frames;  // embedded frames with sound
    bool muted = false;
    uint64_t created_at = 0;  // GetTickCount64 at CreateBrowser time
  };

  using TabIt = std::list<Tab>::iterator;
  TabIt Find(int64_t id);
  void UpdateTabAudible(TabIt it);
  // Design-aware chrome geometry. ToolbarH() is zero for vertical chrome;
  // ChromeRect() then occupies the configured left/right sidebar.
  int ToolbarH() const;
  // Hotfix 5: height of a horizontal chrome band (top or bottom layout).
  int ChromeBandH() const;
  CefRect ChromeRect() const;
  // Page area outside the chrome (top band, bottom band or side bar).
  CefRect ContentRect() const;
  void PushEvent(const std::string& json);

  bool browser_fullscreen_ = false, native_fullscreen_ = false;
  int64_t content_fullscreen_tab_ = 0;
  LONG_PTR restored_style_ = 0;
  WINDOWPLACEMENT restored_placement_{sizeof(WINDOWPLACEMENT)};
  HWND main_window_ = nullptr;
  unsigned ai_unread_=0;
  CefRefPtr<CefBrowser> ui_browser_;
  CefRefPtr<CefBrowser> overlay_browser_;
  CefRefPtr<CefBrowser> error_browser_;
  bool error_overlay_visible_=false,error_overlay_ready_=false,error_overlay_creating_=false;
  bool overlay_visible_ = false;
  bool overlay_creating_=false, menu_creating_=false, session_creating_=false;
  CefRefPtr<CefBrowser> session_browser_;
  bool session_visible_=false,session_ready_=false,session_motion_active_=false;
  // BUGS-r8954 DO-NOT: никакого региона/флага на session HWND (см. shell.cc).
  double session_motion_progress_=0.0,session_motion_from_=0.0,session_motion_to_=0.0;
  ULONGLONG session_motion_started_=0;
  int session_motion_duration_=220;
  int session_clip_[4]{-1,-1,-1,-1};  // 8.9.10.6: reveal region cache
  int64_t session_placeholder_tab_id_=0;
  CefRefPtr<RootedSessionOsr> session_osr_;  // 8.9.10.12, null = windowed strip
  int session_hide_serial_=0;
  CefRefPtr<CefBrowser> menu_browser_;
  bool menu_visible_=false,menu_ready_=false,menu_motion_active_=false;
  double menu_motion_progress_=0.0,menu_motion_from_=0.0,menu_motion_to_=0.0;
  ULONGLONG menu_motion_started_=0;
  int menu_motion_duration_=220;
  int menu_clip_[4]{-1,-1,-1,-1};  // 8.9.10.5: reveal region cache (RootedRevealClip)
  // Parked (hidden) tab browsers. CEF 144 crashes when destroying browsers
  // mid-session, so closed tabs are parked and reused for new tabs instead.
  std::vector<CefRefPtr<CefBrowser>> browser_pool_;
  std::vector<CefRefPtr<ContentClient>> pool_clients_;
  // URLs that the startup prompt is asking about; cleared once the user
  // picks Restore / New session.
  std::vector<std::string> pending_session_;
  CefRefPtr<CefMessageRouterBrowserSide> ui_router_;
  // Router handlers are not ref-counted; the router holds a raw view and
  // RootedShell outlives it (process-lifetime object).
  UiCommandHandler* ui_handler_ = nullptr;
  std::list<Tab> tabs_;
  int64_t tab_context_target_ = 0;
  ULONGLONG tab_context_time_ = 0;
  int64_t viz_tap_tab_ = 0;      // tab whose page analyser is switched on
  int64_t page_viz_tab_ = 0;     // tab that delivered the last page frame
  ULONGLONG page_viz_time_ = 0;  // when; loopback frames are suppressed while fresh
  bool PageVizLive() const { return page_viz_tab_ && page_viz_tab_ == active_id_ && ::GetTickCount64() - page_viz_time_ < 1000; }
  int64_t active_id_ = 0;
  static int64_t next_id_; // Process-unique, stable across window transfers.
  double page_zoom_level_ = 0.0;
  int last_zoom_ = -1;  // last pushed IsZoomed state, -1 = unknown
  bool closing_ = false;
  int overlay_height_css_ = 240;  // close confirm grows for the downloads line
};
