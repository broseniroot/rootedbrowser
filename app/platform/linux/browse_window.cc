// Opt-in ROOTED Linux browsing session. The native host owns all tab IDs,
// commands, context boundaries and view lifetimes. A web client is NEVER
// upgraded to a bundled client or vice versa, even on back/forward navigation.
#include "browse_window.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <utility>

#include "bookmark_html.h"
#include "bookmark_picker.h"
#include "browse_close.h"
#include "cold_web_gate.h"
#include "chat_approval.h"
#include "chat_transport.h"
#include "browse_context_menu.h"
#include "browse_downloads.h"
#include "browse_error.h"
#include "browse_tab_menu.h"
#include "browse_find.h"
#include "browse_keys.h"
#include "browse_presentation.h"
#include "offline_view.h"
#include "browser_backdrop.h"
#include "include/cef_color_ids.h"
#include "tab_cycle.h"
#include "ui_scale.h"
#include "window_layout.h"

#include "include/cef_app.h"
#include "include/cef_client.h"
#include "include/cef_frame_handler.h"
#include "include/cef_request_context.h"
#include "include/cef_cookie.h"
#include "include/cef_task.h"
#include "include/views/cef_box_layout.h"
#include "include/views/cef_browser_view.h"
#include "include/views/cef_browser_view_delegate.h"
#include "include/views/cef_fill_layout.h"
#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_panel.h"
#include "include/views/cef_window.h"
#include "include/views/cef_window_delegate.h"
#include "include/wrapper/cef_byte_read_handler.h"
#include "include/wrapper/cef_message_router.h"
#include "include/wrapper/cef_stream_resource_handler.h"

namespace rooted::linux_pilot {
namespace {
using Browser = CefRefPtr<CefBrowser>;
using Frame = CefRefPtr<CefFrame>;
using View = CefRefPtr<CefBrowserView>;
using Window = CefRefPtr<CefWindow>;
using Router = CefMessageRouterBrowserSide;
using S = Surface;
using Key = BrowseKey;
using Clock = std::chrono::steady_clock;

// Positive slots are network browsers. A new tab may additionally own one
// *separate* negative slot containing an immutable local start/data page.
// Zero is the local strip, INT_MIN the local, non-activating suggestions view.
constexpr TabId kStrip = 0;
constexpr TabId kPopup = std::numeric_limits<TabId>::min();
constexpr TabId kCard = kPopup + 1;
constexpr TabId kMenu = kPopup + 2;
// A single hidden local child replaces the failed web view visually. It is
// not a tab, does not navigate the web browser and is never an opener.
constexpr TabId kError = kPopup + 3;
constexpr TabId kConfirm = kPopup + 4;
constexpr TabId kWelcome = kPopup + 5;  // startup only, not a tab or overlay
constexpr TabId kSession = kPopup + 6;  // once, over the initial blank tab
constexpr TabId kChat = kPopup + 7;  // isolated chat dock, not a tab or overlay
bool Overlay(TabId slot) {
  return slot == kPopup || slot == kCard || slot == kMenu || slot == kConfirm || slot == kSession;
}
class BrowseWindow;

struct Workspace {
  using Context = CefRefPtr<CefRequestContext>;
  static Context WebContext(const std::string& root) {
    CefRequestContextSettings config;
    // Only cookies with a lifetime set by the site may outlive the process.
    // Session cookies must expire even when the user remembers open tabs.
    config.persist_session_cookies = false;
    if (!root.empty()) CefString(&config.cache_path) = root + "/Web";
    auto context = CefRequestContext::CreateContext(config, nullptr);
    if (!context || context->IsGlobal() ||
        context->GetCachePath().ToString() != CefString(&config.cache_path).ToString()) {
      std::cerr << "CEF could not create the requested website storage context\n";
      return nullptr;
    }
    return context;
  }

  Workspace(std::shared_ptr<BrowseSession> state, std::shared_ptr<const Files> assets,
            std::shared_ptr<WindowLifetime> windows_alive, const std::string& site_root = {})
      : session(std::move(state)), files(std::move(assets)), lifetime(std::move(windows_alive)),
        network(WebContext(session->keep_site_data() ? site_root : std::string())),
        local(CefRequestContext::CreateContext(CefRequestContextSettings(), nullptr)) {}

  std::shared_ptr<Workspace> NewPrivate() const {
    // Never call the CreateContext(other, ...) overload that shares storage.
    // Isolate the bundled UI's HTML storage as well as the web cookie jar.
    auto fresh = std::make_shared<Workspace>(session->NewPrivateSession(), files, lifetime);
    const auto isolated = [&](const Context& context) {
      return context && !context->IsGlobal() && context->GetCachePath().empty() &&
             !context->IsSharingWith(network) && !context->IsSharingWith(local);
    };
    if (!isolated(fresh->network) || !isolated(fresh->local) ||
        fresh->local->IsSharingWith(fresh->network)) return nullptr;
    return fresh;
  }

  const std::shared_ptr<BrowseSession> session;
  // Replaced once on the UI thread after choosing a language. Existing
  // readers keep their own immutable snapshot; no shared buffer is edited.
  std::shared_ptr<const Files> files;
  const std::shared_ptr<WindowLifetime> lifetime;
  const Context network;
  const Context local;
  void DownloadEvent(TabId source, const std::string& json, bool reveal);
  const std::shared_ptr<BrowseDownloads> downloads = std::make_shared<BrowseDownloads>(
      [this](TabId slot, const std::string& event, bool show) { DownloadEvent(slot, event, show); });
  TabIds ids;
  std::set<BrowseWindow*> windows;  // UI-thread only, registered until drained.
};

class Later final : public CefTask {
 public:
  explicit Later(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }
 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(Later);
};

// CEF creates disk-backed Chrome profiles asynchronously. Attaching web
// views before the context is ready fails, even when the directory exists.
class StorageReady final : public CefCompletionCallback {
 public:
  explicit StorageReady(std::function<void()> open) : open_(std::move(open)) {}
  void OnComplete() override {
    auto open = std::move(open_);
    if (open) open();
  }
 private:
  std::function<void()> open_;
  IMPLEMENT_REFCOUNTING(StorageReady);
};

class ImportChoice final : public CefRunFileDialogCallback {
 public:
  using Chosen = std::function<void(const std::vector<CefString>&)>;
  explicit ImportChoice(Chosen chosen) : chosen_(std::move(chosen)) {}
  void OnFileDialogDismissed(const std::vector<CefString>& paths) override {
    auto chosen = std::move(chosen_);
    if (chosen) chosen(paths);
  }
 private:
  Chosen chosen_;
  IMPLEMENT_REFCOUNTING(ImportChoice);
};

class BrowseView final : public CefBrowserViewDelegate {
 public:
  explicit BrowseView(S page) : page_(page) {}
  cef_runtime_style_t GetBrowserRuntimeStyle() override { return CEF_RUNTIME_STYLE_ALLOY; }
  CefSize GetPreferredSize(CefRefPtr<CefView>) override {
    if (page_ == S::Chat) return CefSize(width, 360);
    return page_ == S::Chrome ? CefSize(width > 0 ? width : 640, height) : CefSize(640, 360);
  }
  int height = kChromeHeight;
  int width = 0;
 private:
  S page_;
  IMPLEMENT_REFCOUNTING(BrowseView);
};

class BrowseWindow final : public CefWindowDelegate {
 public:
  explicit BrowseWindow(std::shared_ptr<Workspace> shared, Files chat_files = {},
                        ChatMode mode = ChatMode::Off, std::string external_url = {})
      : shared_(std::move(shared)), scale_(shared_->session->ui_scale()), model_(shared_->ids),
        external_url_(std::move(external_url)),
        chat_files_(chat_files.empty() ? nullptr : std::make_shared<const Files>(std::move(chat_files))),
        chat_(mode) {}
  cef_runtime_style_t GetWindowRuntimeStyle() override { return CEF_RUNTIME_STYLE_ALLOY; }
  CefSize GetMinimumSize(CefRefPtr<CefView> view) override { return PilotWindowMinimum(view); }
  bool GetLinuxWindowProperties(Window, CefLinuxWindowProperties& props) override {
    constexpr char id[] = "org.rooted.LinuxPilot";
    CefString(&props.wayland_app_id) = id;
    CefString(&props.wm_class_class) = id;
    CefString(&props.wm_class_name) = id;
    return true;
  }
  void OnWindowCreated(Window window) override;
  void OnThemeChanged(CefRefPtr<CefView> view) override {
    if (window_ && view.get() == window_.get()) PaintBackdrop();
  }
  void OnWindowFullscreenTransition(Window window, bool completed) override {
    LayoutChat();
    auto active = Get(ActiveSlot());
    if (completed && !window->IsFullscreen() && active && active->GetHost()->IsFullscreen())
      active->GetHost()->ExitFullscreen(false);
  }
  bool OnKeyEvent(Window, const CefKeyEvent& event) override {
    // A native Find textfield is outside CefKeyboardHandler.
    const auto key = BrowseShortcut(event, ChatEnabled());
    if (!find_.visible() || key == Key::Pass || key == Key::Stop) return false;
    if (key == Key::NextTab || key == Key::PreviousTab) {
      // A visible Find bar can coexist with a focused page or chat. Never
      // turn a key declined by either one into a second tab switch.
      if (!find_.HasFocus()) return false;
      return Cycle(model_.active(), event);
    }
    if (key == Key::Consume) return find_.HasFocus();
    return Action(key, event.windows_key_code);
  }
  bool CanClose(Window window) override;
  void OnWindowClosing(Window) override {
    const bool last = shared_->lifetime->BeginClose(window_id_);
    if (!model_.stopping()) {
      shared_->session->CancelWelcome();
      if (last) CaptureSession();
    }
    Stop();
  }
  void OnWindowDestroyed(Window) override;
  void OnWindowActivationChanged(Window, bool active) override {
    if (!active) {
      DiscardBookmarkClear(true);
      HideSuggestions(false);
      ShowMenu(false);
    }
  }
  void OnLayoutChanged(CefRefPtr<CefView>, const CefRect&) override {
    ScheduleSideStripResize();
    LayoutOverlays();
  }

 private:
  friend class CommonClient;
  friend class LocalClient;
  friend class WebClient;
  friend struct Workspace;
  bool Post(std::function<void()> fn) {
    if (CefPostTask(TID_UI, new Later(std::move(fn)))) return true;
    shared_->lifetime->Failed(window_id_);
    std::cerr << "ROOTED UI task was rejected\n";
    return false;
  }
  void StartBrowser(Window window);
  bool ChatEnabled() const;
  int ChatWidth() const;
  bool ToggleChat();
  void ChatState();
  void LayoutChat();
  void ResetChat();
  void CloseChat();
  void SyncChat();
  bool ChatFrame(Browser browser, Frame frame) const;
  void ChatQuery(Browser browser, Frame frame, int64_t query_id, const CefString& raw,
                 bool persistent, CefRefPtr<Router::Callback> cb);
  void CancelChatQuery(int64_t query_id);
  void FailChat(int status);
  void DiscardReview();
  using ChatTicket = ChatSession::Ticket;
  Frame ManualFrame(const std::string& frame_id) const;
  void ReviewChat(const ChatTicket& ticket, const std::string& frame_id);
  void ReviewedChat(const ChatTicket& ticket, const std::string& frame_id,
                    std::string model, std::string&& key, ChatEffort effort);
  void CompleteChat(const ChatTicket& ticket, const std::string& frame_id, ChatResult result);
  void FinishWelcome();
  bool VisibleDocument(const LocalSource& source, S expected) const;
  void DiscardBookmarkClear(bool notify);
  std::optional<std::string> ClearCommand(const LocalSource& source, Dict request);
  bool ImportView(const ImportSource& source) const;
  bool AllowPicker(TabId slot, Browser browser) const;
  void LaunchPicker(ImportTicket ticket);
  void ChosenFile(const ImportTicket& ticket, const std::vector<CefString>& paths);
  void PreviewFile(const ImportTicket& ticket, const BookmarkInput* input);
  void AbandonImport(TabId tab);
  std::optional<std::string> ImportCommand(const ImportSource& source, Dict request);
  void CaptureSession();
  bool PositionRestore();
  bool BlankSeed(TabId id) const;
  void ShowRestore();
  bool DecideRestore(bool accept);
  bool MountSession(TabId seed, const std::vector<std::string>& targets);
  bool LoadSaved(TabId id, SavedGesture gesture);
  std::optional<std::string> SessionCommand(TabId slot, Dict request);
  void Stop();
  void Fail(const char* reason);
  void MaybeQuit();
  bool Attach(TabId slot, S page, const std::string& url);
  void Drop(TabId slot);
  void Created(TabId slot);
  void Retire(TabId id);
  void Closed(TabId slot);
  bool Owns(TabId slot, Browser browser) const;
  Browser Get(TabId slot) const;
  WebTab* Page(TabId id, Browser browser);
  TabId ActiveSlot() const;
  TabId ShownSlot() const {
    const auto active = ActiveSlot();
    return errors_.Visible(active) ? kError : active;
  }
  CloseContents ClosingContents() const;
  void ReviewClose();
  void ScheduleConfirm();
  void SyncConfirm();
  bool PositionConfirm();
  void CancelConfirm();
  void ConfirmUnavailable();
  std::optional<std::string> ConfirmCommand(Dict request);
  void RefreshError();
  void ErrorUnavailable();
  bool RetryError(TabId id, int ticket);
  bool Apply(const Effects& out, const std::string& url = {});
  bool Open(const std::string& target, bool foreground = true, TabId opener = 0,
            TabId after = 0);
  bool GoHome(TabId id);
  bool Navigate(const std::string& target);
  struct ColdRecord {
    ColdWebGate gate;
    ColdWebKey key;
    std::string target;
    bool started = false, failed = false;
  };
  void ArmCold(TabId id, Browser browser, Frame frame, const std::string& target);
  bool AllowColdBrowse(TabId id, Browser browser, Frame frame, const std::string& url,
                       bool direct, bool redirect);
  void RebindCold(TabId id, Browser browser, Frame old_frame, Frame fresh);
  void CommitCold(TabId id, Browser browser, Frame frame);
  void ColdBrowserError(TabId id, Browser browser, Frame frame, const std::string& failed_url,
                        bool protected_card);
  void CancelCold(TabId id);
  void ExpireCold(TabId id, int browser_id, uint64_t generation);
  bool ColdCovered(TabId id) const;
  bool ShowColdCover(TabId selected);
  bool ColdMaskVisible() const;
  bool PositionColdOverlay();
  bool OwnsCold(const ColdRecord& state, Browser browser, Frame frame) const;
  std::map<TabId, ColdRecord> cold_;
  uint64_t cold_serial_ = 0;
  CefRefPtr<CefPanel> cold_cover_;
  CefRefPtr<CefOverlayController> cold_overlay_;
  bool Action(Key key, int code = 0);
  bool Cycle(TabId source, const CefKeyEvent& event);
  bool Shortcut(TabId slot, Browser browser, const CefKeyEvent& key);
  void Follow(TabId id, Browser browser, const CefString& url, bool foreground);
  bool OpenWindow(bool isolated, TabId source = 0, std::string target = {});
  std::optional<std::string> Query(TabId slot, S page, Browser browser, Frame frame,
                                   bool persistent, const CefString& raw);
  void Send(TabId slot, const std::string& json);
  void ApplyUiZoom(TabId slot, Browser browser);
  void SyncSettings(TabId slot);
  void NotifyLibrary(LibraryChange change, TabId origin = kStrip);
  void SyncLibrary(TabId slot);
  void Publish();
  cef_color_t Canvas() const;
  void PaintBackdrop();
  void Changed(bool settings = false);
  void Refresh(bool focus);
  void Location();
  enum class TabDispatch { Direct, Bulk };
  bool TabCommand(const CefString& raw, Dict d, TabDispatch source = TabDispatch::Direct);
  bool CloseTab(TabId id, TabDispatch source = TabDispatch::Direct);
  void CloseSoleWindow(TabId id);
  bool ToggleAudio(TabId id);
  void RunTabAction(const TabSelection& selection, TabAction action);
  void HideSuggestions(bool grace);
  bool LayoutChrome();
  void ScheduleSideStripResize();
  CefRect ChromeBounds() const;
  void LayoutOverlays();
  bool PositionSuggestions();
  bool PositionMenu();
  bool ShowMenu(bool visible, bool return_focus = false);
  void DismissMenuFor(Key action);
  bool WithMenu() const {
    return menu_wanted_ && menu_ready_ && menu_ && menu_->IsValid() && menu_->IsVisible();
  }
  bool PositionDownloads();
  bool ShowDownloads(bool visible);
  bool WithDownloads() const { return card_ && card_->IsValid() && card_->IsVisible(); }
  std::optional<std::string> Suggestions(Dict request);

  const std::shared_ptr<Workspace> shared_;
  UiScale scale_;
  FindBar find_;
  TabModel model_;
  StripContext tab_context_;
  // Only this window owns the operation; workers hold a weak cancellation
  // token and never own a window, browser, JS callback or profile.
  ClearRequest clearing_;
  std::shared_ptr<ImportTicket> importing_;
  BookmarkPicker bookmark_picker_;
  TabId restore_seed_ = 0;
  CefRefPtr<CefOverlayController> restore_bar_;
  std::set<TabId> restore_disabled_;
  bool restore_ready_ = false;
  bool restore_posted_ = false;
  CloseGate close_gate_;
  CefRefPtr<CefOverlayController> confirm_;
  std::set<TabId> disabled_views_;
  bool confirm_ready_ = false;
  bool confirm_failed_ = false;
  bool confirm_posted_ = false;
  bool confirm_downloads_ = false;
  PageErrors errors_;
  TabId focus_error_ = 0;
  bool error_ready_ = false;
  bool error_disabled_ = false;
  TabLedger ledger_;
  std::set<TabId> local_slots_;
  std::map<TabId, View> views_;
  std::map<TabId, WebTab> pages_;
  std::vector<std::string> closed_;
  Window window_;
  CefRefPtr<CefPanel> lane_;   // Find and content stay together when chrome moves.
  CefRefPtr<CefPanel> content_;
  std::optional<ChromeDock> laid_out_dock_;
  bool side_resize_posted_ = false;
  // An external URL is delivered only to the initial temporary window.
  std::string external_url_;
  // The grant and the optional bundle belong to the initial ordinary window,
  // not the workspace shared with Ctrl+N or its isolated private counterpart.
  const std::shared_ptr<const Files> chat_files_;
  CefRefPtr<CefPanel> dock_;
  CefRefPtr<BrowseView> chat_view_;
  Workspace::Context chat_context_;
  ChatSession chat_;
  ChatApproval consent_;
  ChatTransport transport_;
  CefRefPtr<Router::Callback> chat_reply_;
  int64_t chat_query_ = 0;
  int chat_message_ = 0;
  int chat_width_ = 0;
  bool chat_ready_ = false;
  bool chat_layout_posted_ = false;
  CefRefPtr<BrowseView> strip_;
  CefRefPtr<CefOverlayController> popup_;
  CefRefPtr<CefOverlayController> card_;
  CefRefPtr<CefOverlayController> menu_;
  Dict suggestions_;
  Dict dismissed_;
  Clock::time_point dismissed_at_{};
  TabId suggestion_owner_ = 0;
  TabId displayed_ = 0;
  int popup_height_ = 0;
  bool ready_ = false;
  bool popup_ready_ = false;
  bool card_ready_ = false;
  bool card_wanted_ = false;
  bool menu_ready_ = false;
  bool menu_wanted_ = false;
  bool publish_pending_ = false;
  bool drained_ = false;
  WindowLifetime::Id window_id_ = 0;
  IMPLEMENT_REFCOUNTING(BrowseWindow);
};

void Workspace::DownloadEvent(TabId source, const std::string& json, bool reveal) {
  // Only windows in this workspace see these events, never another profile.
  for (auto* window : windows) {
    if (!window->ready_ || window->model_.stopping()) continue;
    window->ReviewClose();
    window->Send(kStrip, json);
    if (window->card_) window->Send(kCard, json);
    for (const auto& [id, page] : window->pages_)
      if (page.surface == S::Downloads) window->Send(-id, json);
    if (reveal && source > 0 && window->pages_.count(source)) {
      window->Post([target = CefRefPtr<BrowseWindow>(window)] {
        if (target->ready_ && !target->model_.stopping()) target->ShowDownloads(true);
      });
    }
  }
}

// Common denials: no OS handlers, client certs, file drops, elevated
// permissions or script-controlled UI. Save As is issued by the strip only.
class CommonClient : public CefClient, public CefLifeSpanHandler,
                     public CefRequestHandler, public CefResourceRequestHandler,
                     public CefLoadHandler, public CefContextMenuHandler,
                     public CefKeyboardHandler, public CefFocusHandler, public CefFindHandler,
                     public CefPermissionHandler, public CefDialogHandler,
                     public CefDownloadHandler, public CefDragHandler,
                     public CefJSDialogHandler {
 public:
  CommonClient(CefRefPtr<BrowseWindow> owner, TabId slot) : owner_(owner), slot_(slot) {}
  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
  CefRefPtr<CefKeyboardHandler> GetKeyboardHandler() override { return this; }
  CefRefPtr<CefFindHandler> GetFindHandler() override { return this; }
  void OnFindResult(Browser browser, int identifier, int count, const CefRect&,
                    int active, bool final_update) override {
    owner_->find_.Result(browser, count, active, final_update, identifier);
  }
  CefRefPtr<CefFocusHandler> GetFocusHandler() override { return this; }
  CefRefPtr<CefPermissionHandler> GetPermissionHandler() override { return this; }
  CefRefPtr<CefDialogHandler> GetDialogHandler() override { return this; }
  CefRefPtr<CefDownloadHandler> GetDownloadHandler() override { return this; }
  CefRefPtr<CefDragHandler> GetDragHandler() override { return this; }
  CefRefPtr<CefJSDialogHandler> GetJSDialogHandler() override { return this; }
  void OnAfterCreated(Browser) override { owner_->Created(slot_); }
  void OnBeforeClose(Browser browser) override {
    owner_->find_.Forget(browser->GetIdentifier());
    owner_->Closed(slot_);
  }
  bool DoClose(Browser) override {
    if (slot_ <= 0) return false;
    owner_->Retire(slot_);
    return true;
  }
  void OnGotFocus(Browser browser) override {
    if (slot_ != kChat && owner_->Owns(slot_, browser)) owner_->DiscardReview();
    // Returning focus to page content dismisses the menu. The strip handles
    // its own outside pointer presses, so clicking ≡ twice remains a toggle.
    if (owner_->menu_wanted_ && slot_ != kStrip && slot_ == owner_->ShownSlot() &&
        owner_->Owns(slot_, browser)) owner_->ShowMenu(false);
  }
  bool OnSetFocus(Browser, FocusSource source) override {
    return slot_ == kPopup || source == FOCUS_SOURCE_NAVIGATION ||
           (slot_ != kSession && owner_->restore_seed_) ||
           (slot_ != kConfirm && owner_->close_gate_.visible());
  }
  bool OnPreKeyEvent(Browser browser, const CefKeyEvent& event, CefEventHandle, bool*) override {
    return owner_->Shortcut(slot_, browser, event);
  }
  void OnBeforeContextMenu(Browser, Frame, CefRefPtr<CefContextMenuParams>,
                           CefRefPtr<CefMenuModel> menu) override { menu->Clear(); }
  bool OnBeforePopup(Browser browser, Frame, int, const CefString& url, const CefString&,
                     CefLifeSpanHandler::WindowOpenDisposition disposition, bool user_gesture,
                     const CefPopupFeatures&, CefWindowInfo&, CefRefPtr<CefClient>&,
                     CefBrowserSettings&, Dict&, bool*) override {
    if (slot_ > 0 && user_gesture && disposition != CEF_WOD_SAVE_TO_DISK &&
        disposition != CEF_WOD_IGNORE_ACTION)
      owner_->Follow(slot_, browser, url, disposition != CEF_WOD_NEW_BACKGROUND_TAB);
    return true;  // never create a popup or grant opener access
  }
  bool OnOpenURLFromTab(Browser browser, Frame, const CefString& url,
                        CefRequestHandler::WindowOpenDisposition disposition, bool gesture) override {
    if (slot_ > 0 && gesture && HttpURL(url) &&
        (disposition == CEF_WOD_CURRENT_TAB || disposition == CEF_WOD_SAVE_TO_DISK))
      return false;  // normal CEF navigation/download handling, still gated below
    if (slot_ > 0 && gesture && (disposition == CEF_WOD_NEW_FOREGROUND_TAB ||
                                disposition == CEF_WOD_NEW_BACKGROUND_TAB))
      owner_->Follow(slot_, browser, url, disposition == CEF_WOD_NEW_FOREGROUND_TAB);
    return true;
  }
  void OnProtocolExecution(Browser, Frame, CefRefPtr<CefRequest>, bool& allow) override {
    allow = false;
  }
  bool OnRequestMediaAccessPermission(Browser, Frame, const CefString&, uint32_t,
                                      CefRefPtr<CefMediaAccessCallback> callback) override {
    callback->Cancel();
    return true;
  }
  bool OnShowPermissionPrompt(Browser, uint64_t, const CefString&, uint32_t,
                              CefRefPtr<CefPermissionPromptCallback> callback) override {
    callback->Continue(CEF_PERMISSION_RESULT_DENY);
    return true;
  }
  bool OnFileDialog(Browser, FileDialogMode, const CefString&, const CefString&,
                    const std::vector<CefString>&, const std::vector<CefString>&,
                    const std::vector<CefString>&, CefRefPtr<CefFileDialogCallback> callback) override {
    callback->Cancel();
    return true;
  }
  bool CanDownload(Browser, const CefString&, const CefString&) override { return false; }
  bool OnBeforeDownload(Browser, CefRefPtr<CefDownloadItem>, const CefString&,
                        CefRefPtr<CefBeforeDownloadCallback>) override { return false; }
  bool OnDragEnter(Browser, CefRefPtr<CefDragData>, DragOperationsMask) override { return true; }
  bool OnSelectClientCertificate(Browser, bool, const CefString&, int,
                                 const X509CertificateList&,
                                 CefRefPtr<CefSelectClientCertificateCallback> cb) override {
    cb->Select(nullptr);
    return true;
  }
  bool OnJSDialog(Browser, const CefString&, JSDialogType, const CefString&, const CefString&,
                  CefRefPtr<CefJSDialogCallback>, bool& suppress) override {
    suppress = true;
    return false;
  }

 protected:
  CefRefPtr<BrowseWindow> owner_;
  const TabId slot_;
};

class LocalClient final : public CommonClient, public Router::Handler {
 public:
  LocalClient(CefRefPtr<BrowseWindow> owner, TabId slot, S page)
      : CommonClient(owner, slot), page_(page),
        document_(Document(page, owner->shared_->session->private_window())),
        files_(page == S::Chat ? owner->chat_files_ : owner->shared_->files),
        router_(Router::Create(CefMessageRouterConfig())) {
    router_->AddHandler(this, false);
  }
  void OnAfterCreated(Browser browser) override {
    CommonClient::OnAfterCreated(browser);
    // Match Windows UIClient. A CEF view that has not finished attaching
    // yet also gets the current level at the trusted main-frame load end.
    owner_->ApplyUiZoom(slot_, browser);
  }
  bool OnFileDialog(Browser browser, FileDialogMode mode, const CefString& title, const CefString& path,
                    const std::vector<CefString>& filters, const std::vector<CefString>&,
                    const std::vector<CefString>&, CefRefPtr<CefFileDialogCallback> cb) override {
    if (page_ == S::Import && owner_->AllowPicker(slot_, browser) &&
        owner_->bookmark_picker_.Accept(owner_->importing_->number, mode, title, path, filters))
      return false;
    // Only the native picker we explicitly requested on this trusted host.
    // The web view itself inherits the unconditional denial for all dialogs.
    if (page_ == S::Chrome && slot_ == kStrip && mode == FILE_DIALOG_SAVE &&
        owner_->Owns(slot_, browser) && owner_->shared_->downloads->Choosing(owner_->ActiveSlot()))
      return false;
    cb->Cancel();
    return true;
  }
  void OnBeforeContextMenu(Browser browser, Frame frame, CefRefPtr<CefContextMenuParams> params,
                           CefRefPtr<CefMenuModel> menu) override {
    enabled_.clear();
    omnibox_.Clear();
    if (!menu || !menu->Clear() || slot_ != kStrip) return;
    auto& context = owner_->tab_context_;
    if (!StripFrame(browser, frame) || !params || params->IsCustomMenu()) {
      context.Reset();
      return;
    }
    const bool ru = owner_->shared_->session->locale() == "ru-RU";
    if (params->IsEditable()) {
      context.Reset();
      omnibox_.Prepare(browser, frame, params, menu, true, ru);
      return;
    }
    const auto& model = owner_->model_;
    const auto id = context.Begin(model, Clock::now());
    const auto it = owner_->pages_.find(id);
    if (!id || it == owner_->pages_.end()) return;
    const bool web = it->second.surface == S::Web;
    const auto view = owner_->Get(web ? id : -id);
    if (!view) return;
    const TabMenuInput state{web, web && view->GetHost()->IsAudioMuted(),
                             owner_->ledger_.CanCreate(), model.tabs().size() < kTabLimit,
                             model.tabs().size() > 1, model.tabs().back().id != id,
                             !owner_->closed_.empty(),
                             owner_->shared_->session->last_tab_close() == LastTab::Keep};
    for (const auto& item : TabOptions(state, ru)) {
      // A placeholder is bound to its original tab and preview consent.
      if ((it->second.surface == S::Session || it->second.surface == S::Import) &&
          item.action == TabAction::Duplicate) continue;
      const int command = MENU_ID_USER_FIRST + 100 + static_cast<int>(item.action);
      if ((item.separator && !menu->AddSeparator()) || !menu->AddItem(command, item.label) ||
          (!item.enabled && !menu->SetEnabled(command, false))) {
        menu->Clear();
        ResetMenu();
        return;
      }
      if (item.key)
        menu->SetAccelerator(command, item.key, item.action == TabAction::Reopen, true, false);
      if (item.enabled) enabled_.emplace(command, item.action);
    }
  }
  bool OnContextMenuCommand(Browser browser, Frame frame, CefRefPtr<CefContextMenuParams> params,
                            int command, EventFlags) override {
    if (slot_ != kStrip) return true;
    const auto offered = std::move(enabled_);
    const auto selection = owner_->tab_context_.Take(owner_->model_);
    const bool valid = StripFrame(browser, frame) && params && !params->IsCustomMenu();
    if (valid && params->IsEditable()) {
      omnibox_.Execute(browser, frame, params, command, true);
    } else if (valid && selection && offered.count(command)) {
      // Do not tear down a view or change focus inside Chromium's menu callback.
      owner_->Post([owner = owner_, snapshot = *selection, action = offered.at(command)] {
        owner->RunTabAction(snapshot, action);
      });
    }
    ResetMenu();
    return true;  // no fallthrough to an implicit Chromium command
  }
  void OnContextMenuDismissed(Browser, Frame) override { ResetMenu(); }
  void OnBeforeClose(Browser browser) override {
    ResetMenu();
    router_->OnBeforeClose(browser);
    router_->RemoveHandler(this);
    CommonClient::OnBeforeClose(browser);
  }
  bool OnBeforeBrowse(Browser browser, Frame frame, CefRefPtr<CefRequest> request,
                      bool, bool redirect) override {
    if (!frame || !frame->IsMain() || redirect || request->GetMethod() != "GET" ||
        request->GetURL() != document_) return true;
    if (slot_ == kStrip) {
      ResetMenu();
      owner_->ready_ = false;
    }
    if (page_ == S::Chat) {
      if (chat_started_ || slot_ != kChat || !owner_->chat_.open()) return true;
      chat_started_ = true;  // no reload, links, redirects or subframes
    }
    if (slot_ == kPopup) owner_->popup_ready_ = false;
    if (slot_ == kCard) owner_->card_ready_ = false;
    if (slot_ == kMenu) owner_->menu_ready_ = false;
    if (slot_ == kSession) owner_->restore_ready_ = false;
    if (page_ == S::Settings && owner_->clearing_ && slot_ == -owner_->clearing_->source.tab)
      owner_->DiscardBookmarkClear(false);
    if (page_ == S::Import) owner_->AbandonImport(-slot_);
    if (slot_ == kConfirm) owner_->confirm_ready_ = false;
    if (slot_ == kError) {
      owner_->error_ready_ = false;
      owner_->errors_.Dismiss();
    }
    router_->OnBeforeBrowse(browser, frame);
    return false;
  }
  CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(
      Browser, Frame, CefRefPtr<CefRequest>, bool, bool, const CefString&, bool& disable) override {
    disable = true;
    return this;
  }
  CefRefPtr<CefResourceHandler> GetResourceHandler(
      Browser, Frame, CefRefPtr<CefRequest> request) override {
    // IO thread. No UI state, no file paths derived from a URL, no fallback.
    if (request->GetMethod() != "GET") return nullptr;
    const auto url = request->GetURL().ToString();
    const std::string prefix = "rooted://app/";
    if (url.compare(0, prefix.size(), prefix) != 0) return nullptr;
    auto name = url.substr(prefix.size());
    const char* mime = nullptr;
    if (url == document_ && request->GetResourceType() == RT_MAIN_FRAME) {
      mime = "text/html";
      name = name.substr(0, name.find('?'));
    } else {
      if (request->GetResourceType() == RT_MAIN_FRAME || request->GetResourceType() == RT_SUB_FRAME)
        return nullptr;
      mime = AssetMime(page_, name);
    }
    const auto it = files_->find(name);
    if (!mime || it == files_->end()) return nullptr;
    const auto& bytes = it->second;
    auto stream = CefStreamReader::CreateForHandler(new CefByteReadHandler(
        reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size(), this));
    if (!stream) return nullptr;
    std::string csp = "default-src 'none'; script-src 'self' 'unsafe-inline'; "
                      "style-src 'self' 'unsafe-inline'; img-src 'self' data:; "
                      "font-src 'self'; base-uri 'none'; form-action 'none'; "
                      "frame-ancestors 'none'; worker-src ";
    csp += page_ == S::Chrome ? "'self'" : "'none'";
    if (page_ == S::Chat)
      csp = "default-src 'none'; script-src 'self'; style-src 'self'; font-src 'self'; "
            "connect-src 'none'; base-uri 'none'; form-action 'none'; "
            "frame-ancestors 'none'; worker-src 'none'";
    return new CefStreamResourceHandler(
        200, "OK", mime, {{"Content-Security-Policy", csp}, {"X-Content-Type-Options", "nosniff"},
                          {"Cache-Control", "no-store"}}, stream);
  }
  bool OnProcessMessageReceived(Browser browser, Frame frame, CefProcessId source,
                                CefRefPtr<CefProcessMessage> message) override {
    return source == PID_RENDERER && frame && frame->IsMain() &&
           router_->OnProcessMessageReceived(browser, frame, source, message);
  }
  void OnQueryCanceled(Browser, Frame, int64_t query_id) override {
    if (page_ == S::Chat && slot_ == kChat) owner_->CancelChatQuery(query_id);
  }
  bool OnQuery(Browser browser, Frame frame, int64_t query_id, const CefString& request,
               bool persistent, CefRefPtr<Router::Callback> cb) override {
    if (page_ == S::Chat && slot_ == kChat) {
      owner_->ChatQuery(browser, frame, query_id, request, persistent, cb);
      return true;
    }
    auto response = owner_->Query(slot_, page_, browser, frame, persistent, request);
    if (response) cb->Success(*response);
    else cb->Failure(403, owner_->shared_->session->locale() == "ru-RU"
        ? "Действие недоступно в этой сессии" : "Unavailable in this session");
    return true;
  }
  void OnLoadEnd(Browser browser, Frame frame, int) override {
    // Assets were prepared for the startup locale. A newly opened document
    // must also see any newer settings from its own workspace.
    if (frame && frame->IsMain() && frame->GetURL() == document_ && owner_->Owns(slot_, browser)) {
      if (slot_ == kChat) {
        if (!owner_->chat_.open() || page_ != S::Chat) return;
        owner_->chat_ready_ = true;
        owner_->SyncChat();
        if (owner_->window_->IsActive() && !owner_->close_gate_.pending() &&
            !owner_->WithMenu() && !owner_->WithDownloads() && !owner_->suggestions_)
          owner_->views_.at(kChat)->RequestFocus();
        return;
      }
      if (slot_ == kWelcome) {
        owner_->ApplyUiZoom(slot_, browser);
        owner_->views_.at(kWelcome)->RequestFocus();
        return;
      }
      if (slot_ == kSession) {
        owner_->ApplyUiZoom(slot_, browser);
        owner_->restore_ready_ = true;
        owner_->ShowRestore();
        return;
      }
      owner_->SyncSettings(slot_);
      owner_->SyncLibrary(slot_);
      if (slot_ == kConfirm) {
        owner_->confirm_ready_ = true;
        owner_->ScheduleConfirm();
      }
      if (slot_ == kError) {
        owner_->error_ready_ = true;
        owner_->RefreshError();
      }
    }
  }
  void OnLoadError(Browser browser, Frame frame, ErrorCode error, const CefString&, const CefString&) override {
    if (!frame || !frame->IsMain() || error == ERR_ABORTED) return;
    if (page_ == S::Chat) { owner_->CloseChat(); return; }
    if (page_ == S::Session && !owner_->Owns(slot_, browser)) return;
    if (slot_ == kSession) { owner_->DecideRestore(false); return; }
    if (slot_ == kWelcome && !owner_->shared_->session->pending_welcome()) return;
    if (slot_ == kConfirm) owner_->ConfirmUnavailable();
    else if (slot_ == kError) owner_->ErrorUnavailable();
    else owner_->Fail("bundled document unavailable");
  }
  void OnRenderProcessTerminated(Browser browser, TerminationStatus, int, const CefString&) override {
    router_->OnRenderProcessTerminated(browser);
    if (page_ == S::Chat) { owner_->CloseChat(); return; }
    if (page_ == S::Session && !owner_->Owns(slot_, browser)) return;
    if (slot_ == kSession) { owner_->DecideRestore(false); return; }
    if (slot_ == kWelcome && !owner_->shared_->session->pending_welcome()) return;
    if (slot_ == kConfirm) owner_->ConfirmUnavailable();
    else if (slot_ == kError) owner_->ErrorUnavailable();
    else owner_->Fail("bundled renderer terminated");
  }

 private:
  bool StripFrame(Browser browser, Frame frame) const {
    if (slot_ != kStrip || page_ != S::Chrome || !owner_->ready_ || owner_->restore_seed_ ||
        owner_->close_gate_.pending() ||
        !owner_->Owns(slot_, browser) ||
        !frame || !frame->IsValid() || !frame->IsMain() || frame->GetURL() != document_)
      return false;
    const auto main = browser->GetMainFrame();
    return main && main->IsValid() && main->GetIdentifier() == frame->GetIdentifier() &&
           main->GetURL() == document_;
  }
  void ResetMenu() {
    if (slot_ == kStrip) owner_->tab_context_.Reset();
    enabled_.clear();
    omnibox_.Clear();
  }
  std::map<int, TabAction> enabled_;
  WebContextMenu omnibox_{true};
  bool chat_started_ = false;
  const S page_;
  const std::string document_;
  const std::shared_ptr<const Files> files_;
  CefRefPtr<Router> router_;
  IMPLEMENT_REFCOUNTING(LocalClient);
};

filter::ResourceType FilterType(CefRequest::ResourceType type) {
  using T = filter::ResourceType;
  switch (type) {
    case RT_MAIN_FRAME: return T::kDocument;
    case RT_SUB_FRAME: return T::kSubdocument;
    case RT_STYLESHEET: return T::kStylesheet;
    case RT_SCRIPT: return T::kScript;
    case RT_IMAGE:
    case RT_FAVICON: return T::kImage;
    case RT_FONT_RESOURCE: return T::kFont;
    case RT_OBJECT: return T::kObject;
    case RT_MEDIA: return T::kMedia;
    case RT_XHR: return T::kXhr;
    case RT_PING:
    case RT_CSP_REPORT: return T::kPing;
    default: return T::kOther;
  }
}

// No router, scheme handler, app assets, script injection or message consumer.
class WebClient final : public CommonClient, public CefDisplayHandler, public CefFrameHandler {
 public:
  WebClient(CefRefPtr<BrowseWindow> owner, TabId slot)
      : CommonClient(owner, slot), shields_(owner->shared_->session->shields()) {}
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
  CefRefPtr<CefFrameHandler> GetFrameHandler() override { return this; }
  void OnMainFrameChanged(Browser browser, Frame prior, Frame fresh) override {
    owner_->RebindCold(slot_, browser, prior, fresh);
  }
  bool OnSetFocus(Browser browser, FocusSource source) override {
    return owner_->ColdCovered(slot_) || CommonClient::OnSetFocus(browser, source);
  }
  void OnLoadStart(Browser browser, Frame frame, TransitionType) override {
    owner_->CommitCold(slot_, browser, frame);
  }
  void OnBeforeContextMenu(Browser browser, Frame frame, CefRefPtr<CefContextMenuParams> params,
                           CefRefPtr<CefMenuModel> menu) override {
    if (owner_->ColdCovered(slot_)) { if (menu) menu->Clear(); return; }
    const auto& session = owner_->shared_->session;
    context_.Prepare(browser, frame, params, menu, MenuActive(browser),
                     session->locale() == "ru-RU", MenuRoom(), session->engine());
  }
  bool OnContextMenuCommand(Browser browser, Frame frame, CefRefPtr<CefContextMenuParams> params,
                            int command, EventFlags) override {
    if (!owner_->ColdCovered(slot_)) {
      if (auto launch = context_.Execute(browser, frame, params, command, MenuActive(browser),
                                         MenuRoom(), owner_->shared_->session->engine())) {
        if (launch->kind == PageMenuLaunchKind::PrivateWindow)
          owner_->OpenWindow(true, slot_, std::move(launch->url));
        else
          owner_->Follow(slot_, browser, launch->url, launch->kind == PageMenuLaunchKind::Foreground);
      }
    }
    return true;
  }
  void OnContextMenuDismissed(Browser, Frame) override { context_.Clear(); }
  bool CanDownload(Browser browser, const CefString& url, const CefString& method) override {
    // A download has its own save/cancel path, never a page retry.
    if (owner_->Page(slot_, browser)) owner_->errors_.Finish(slot_, url);
    return owner_->ready_ && !owner_->close_gate_.pending() && !owner_->model_.Replacing(slot_) &&
           owner_->window_ && owner_->window_->IsActive() &&
           slot_ == owner_->ShownSlot() && owner_->Page(slot_, browser) &&
           owner_->shared_->downloads->Offer(slot_, url, method);
  }
  bool OnBeforeDownload(Browser browser, BrowseDownloads::Item item, const CefString& suggested,
                        BrowseDownloads::Decision decision) override {
    const auto strip = owner_->Get(kStrip);
    if (!strip || !owner_->ready_ || owner_->close_gate_.pending() || !owner_->window_->IsActive() ||
        owner_->model_.Replacing(slot_) || slot_ != owner_->ShownSlot() ||
        !owner_->Page(slot_, browser)) return false;
    if (item) owner_->errors_.Finish(slot_, item->GetURL());
    const bool ru = owner_->shared_->session->locale() == "ru-RU";
    return owner_->shared_->downloads->Before(slot_, item, suggested, decision,
        [strip, ru](const std::string& name, BrowseDownloads::Dialog reply) {
          strip->GetHost()->RunFileDialog(FILE_DIALOG_SAVE,
              ru ? "ROOTED · Сохранить файл как" : "ROOTED · Save file as", name, {}, reply);
        });
  }
  void OnDownloadUpdated(Browser browser, BrowseDownloads::Item item,
                         BrowseDownloads::Control callback) override {
    if (owner_->Page(slot_, browser))
      owner_->shared_->downloads->Updated(slot_, item, callback);
  }
  bool OnBeforeBrowse(Browser browser, Frame frame, CefRefPtr<CefRequest> request,
                      bool, bool redirect) override {
    context_.Clear();
    const auto url = HttpURL(request->GetURL());
    if (!url) return true;
    if (!frame || !frame->IsMain()) return false;
    if (owner_->model_.Replacing(slot_) ||
        !owner_->AllowColdBrowse(slot_, browser, frame, *url,
                                request->GetMethod() == "GET" && !request->GetPostData(), redirect))
      return true;
    if (auto* page = owner_->Page(slot_, browser)) {
      page->direct_get = false;
      page->failed = false;
      const bool replacing = owner_->errors_.Failed(slot_);
      owner_->errors_.Begin(slot_, *url, request->GetMethod(), !!request->GetPostData(), redirect);
      if (replacing) owner_->RefreshError();
    }
    return false;
  }
  CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(
      Browser, Frame, CefRefPtr<CefRequest> request, bool, bool download,
      const CefString&, bool& disable) override {
    disable = disable || !HttpURL(request->GetURL()) || (download && request->GetMethod() != "GET");
    return this;
  }
  ReturnValue OnBeforeResourceLoad(Browser, Frame frame, CefRefPtr<CefRequest> request,
                                   CefRefPtr<CefCallback>) override {
    // No access to window state from the IO thread. The same native matcher
    // and filter lists are used for Windows and Linux.
    const auto url = HttpURL(request->GetURL());
    if (!url) return RV_CANCEL;
    auto document = request->GetFirstPartyForCookies().ToString();
    if (document.empty() && frame && frame->IsValid()) document = frame->GetURL().ToString();
    const auto result = shields_->Before({*url, document, FilterType(request->GetResourceType())},
        request->GetMethod() == "GET" && !request->GetPostData(), request->GetReferrerURL());
    if (result.block) return RV_CANCEL;
    if (!result.referrer.empty())
      request->SetReferrer(result.referrer, request->GetReferrerPolicy());
    if (!result.url.empty() && HttpURL(result.url)) request->SetURL(result.url);
    return RV_CONTINUE;
  }
  void OnAddressChange(Browser browser, Frame frame, const CefString& url) override {
    if (!frame || !frame->IsMain()) return;
    if (auto* page = owner_->Page(slot_, browser)) {
      const auto address = HttpURL(url);
      if (!address) return;
      if (page->url != *address) page->direct_get = false;
      page->url = *address;
      owner_->Publish();
    }
  }
  void OnTitleChange(Browser browser, const CefString& title) override {
    if (auto* page = owner_->Page(slot_, browser)) {
      page->title = SafeTitle(title);
      owner_->Publish();
    }
  }
  void OnLoadingStateChange(Browser browser, bool loading, bool back, bool forward) override {
    if (auto* page = owner_->Page(slot_, browser)) {
      page->loading = loading;
      // Loading state has no request identity. Only a real replacement
      // main-frame navigation can revoke a failure for this URL.
      const bool failed = owner_->errors_.Failed(slot_);
      if (failed) owner_->RefreshError();
      page->back = back;
      page->forward = forward;
      if (loading) {
        page->direct_get = false;
        if (!failed) page->failed = false;
        page->secure = false;
      }
      owner_->Publish();
    }
  }
  void OnLoadEnd(Browser browser, Frame frame, int code) override {
    if (!frame || !frame->IsMain()) return;
    auto* page = owner_->Page(slot_, browser);
    auto url = HttpURL(frame->GetURL());
    if (!page || !url || page->failed) return;
    page->direct_get = owner_->errors_.Finish(slot_, *url) && code == 200;
    page->url = *url;
    const auto entry = browser->GetHost()->GetVisibleNavigationEntry();
    const auto ssl = entry && entry->IsValid() && entry->GetURL() == *url ? entry->GetSSLStatus() : nullptr;
    page->secure = ssl && ssl->IsSecureConnection() && !CefIsCertStatusError(ssl->GetCertStatus()) &&
                   ssl->GetContentStatus() == SSL_CONTENT_NORMAL_CONTENT;
    if (code >= 200 && code < 400 &&
        owner_->shared_->session->Visit(*url, page->title, std::time(nullptr)))
      owner_->NotifyLibrary(LibraryChange::History);
    owner_->Publish();
  }
  void OnLoadError(Browser browser, Frame frame, ErrorCode error,
                   const CefString&, const CefString& failed_url) override {
    if (!frame || !frame->IsMain()) return;
    auto* page = owner_->Page(slot_, browser);
    if (!page) return;
    page->direct_get = false;
    const auto url = HttpURL(failed_url);
    if (!url) return;
    const auto result = owner_->errors_.Fail(slot_, error, *url);
    owner_->ColdBrowserError(slot_, browser, frame, *url, result == PageErrors::Result::Card);
    if (result == PageErrors::Result::Ignore) return;
    Error(browser);
    if (result == PageErrors::Result::Card) owner_->RefreshError();
  }
  void OnRenderProcessTerminated(Browser browser, TerminationStatus, int, const CefString&) override {
    if (!owner_->Page(slot_, browser)) return;
    owner_->CancelCold(slot_);
    owner_->errors_.Forget(slot_);
    owner_->RefreshError();
    Error(browser);  // explicit reload only
  }

 private:
  const std::shared_ptr<BrowseShields> shields_;
  WebContextMenu context_;
  bool MenuRoom() const {
    return owner_->ledger_.CanCreate() && owner_->model_.tabs().size() < kTabLimit &&
           !owner_->model_.Replacing(slot_);
  }
  bool MenuActive(Browser browser) const {
    return owner_->ready_ && !owner_->close_gate_.pending() &&
           owner_->window_ && !owner_->model_.stopping() &&
           slot_ == owner_->ShownSlot() && owner_->Page(slot_, browser);
  }
  void Error(Browser browser) {
    if (auto* page = owner_->Page(slot_, browser)) {
      page->loading = false;
      page->failed = true;
      page->secure = false;
      owner_->Publish();
    }
  }
  IMPLEMENT_REFCOUNTING(WebClient);
};

cef_color_t BrowseWindow::Canvas() const {
  return BrowseCanvas(shared_->session->theme(),
                      window_->GetThemeColor(CEF_ColorPrimaryBackground));
}

void BrowseWindow::PaintBackdrop() {
  const auto canvas = Canvas();
  // Only the native planes under the renderers. No changes to visibility,
  // focus, layout, website CSS, or the renderer's chosen content colour.
  window_->SetBackgroundColor(canvas);
  if (lane_) lane_->SetBackgroundColor(canvas);
  if (content_) content_->SetBackgroundColor(canvas);
  if (cold_cover_) cold_cover_->SetBackgroundColor(canvas);
  if (dock_) dock_->SetBackgroundColor(canvas);
}

void BrowseWindow::OnWindowCreated(Window window) {
  window_ = window;
  PaintBackdrop();
  window_id_ = shared_->lifetime->Register(shared_->session->private_window());
  shared_->windows.insert(this);
  if (!shared_->session->pending_welcome()) return StartBrowser(window);

  // A single local view. There is no chrome, tab or paired network browser
  // until the user finishes. No tab URL can revisit this surface.
  window->SetTitle("ROOTED Browser | Linux | Welcome");
  if (!window->SetToFillLayout() || !Attach(kWelcome, S::Welcome, Document(S::Welcome))) {
    Fail("cannot attach welcome");
    return;
  }
  CenterPilotWindow(window);
  window->Show();
  views_.at(kWelcome)->RequestFocus();
}

void BrowseWindow::FinishWelcome() {
  if (!window_ || model_.stopping() || shared_->session->pending_welcome() ||
      !views_.count(kWelcome)) return;
  if (shared_->session->cancelled_welcome()) {
    window_->Close();
    return;
  }
  auto localized = std::make_shared<Files>(*shared_->files);
  if (!SetPreparedLocale(*localized, shared_->session->locale())) {
    Fail("cannot bind welcome language");
    return;
  }
  shared_->files = std::move(localized);
  auto view = std::move(views_.at(kWelcome));
  views_.erase(kWelcome);
  if (view->IsAttached()) window_->RemoveChildView(view);
  if (window_ && !model_.stopping()) StartBrowser(window_);
}

void BrowseWindow::StartBrowser(Window window) {
  window->SetTitle("ROOTED Browser");
  CefBoxLayoutSettings settings;
  settings.horizontal = false;
  settings.cross_axis_alignment = CEF_AXIS_ALIGNMENT_STRETCH;
  lane_ = CefPanel::CreatePanel(nullptr);
  const auto lane_layout = lane_ ? lane_->SetToBoxLayout(settings) : nullptr;
  content_ = CefPanel::CreatePanel(nullptr);
  if (!lane_layout || !content_ || !content_->SetToFillLayout() ||
      !Attach(kStrip, S::Chrome, Document(S::Chrome, shared_->session->private_window()))) {
    Fail("cannot create browser controls");
    return;
  }
  window->AddChildView(lane_);
  if (!find_.Attach(lane_, shared_->session->locale() == "ru-RU")) {
    Fail("cannot attach page search");
    return;
  }
  find_.SetScale(scale_);
  find_.SetAppearance(shared_->session->theme(), shared_->session->accent());
  if (ChatEnabled()) {
    dock_ = CefPanel::CreatePanel(nullptr);
    CefBoxLayoutSettings row;
    row.horizontal = true;
    row.cross_axis_alignment = CEF_AXIS_ALIGNMENT_STRETCH;
    const auto split = dock_ ? dock_->SetToBoxLayout(row) : nullptr;
    if (!split) { Fail("cannot create diagnostic dock"); return; }
    dock_->AddChildView(content_);
    split->SetFlexForView(content_, 1);
    lane_->AddChildView(dock_);
    lane_layout->SetFlexForView(dock_, 1);
  } else {
    lane_->AddChildView(content_);
    lane_layout->SetFlexForView(content_, 1);
  }
  if (!LayoutChrome()) {
    Fail("cannot arrange browser controls");
    return;
  }
  // Panel attachment can reset per-View colours. Paint the actual
  // attached viewport before opening the first tab or showing the window.
  PaintBackdrop();
  if (!Open(std::exchange(external_url_, std::string{}))) {
    Fail("cannot attach initial browser views");
    return;
  }
  {
    // All content goes into the earlier dock/content subtree. This host
    // order keeps the overlay above Aura's BrowserView and below later
    // window-owned suggestions, menu, downloads and modal overlays.
    auto panel = CefPanel::CreatePanel(nullptr);
    if (panel) {
      panel->SetFocusable(false);
      auto controller = window->AddOverlayView(panel, CEF_DOCKING_MODE_CUSTOM, false);
      if (controller && controller->IsValid()) {
        cold_cover_ = panel;
        cold_overlay_ = controller;
        cold_cover_->SetBackgroundColor(Canvas());
      }
    }
  }
  if (!Attach(kPopup, S::Suggestions, Document(S::Suggestions))) {
    Fail("cannot attach initial browser views");
    return;
  }
  if (shared_->session->restore().Claim(model_.active())) {
    restore_seed_ = model_.active();
    if (!Attach(kSession, S::Session, Document(S::Session))) DecideRestore(false);
  }
  if (!window->IsVisible()) {
    CenterPilotWindow(window);
    window->Show();
  } else {
    // Preserve the window's position and size if the user moved it in setup.
    window->Layout();
  }
  Refresh(true);
}

bool BrowseWindow::ChatEnabled() const {
  return chat_.enabled() && ChatSession::Allowed(!!chat_files_, shared_->session->private_window(),
                                                 shared_->session->local_profile());
}

int BrowseWindow::ChatWidth() const {
  if (!window_ || !lane_ || model_.stopping() || !ChatEnabled() || window_->IsFullscreen()) return 0;
  return scale_.ChatWidth(lane_->GetBounds().width);
}

void BrowseWindow::ChatState() {
  if (!ready_ || !window_ || !ChatEnabled() || model_.stopping()) return;
  auto data = CefDictionaryValue::Create();
  data->SetString("type", "chatFixture");
  data->SetBool("manual", chat_.manual());
  data->SetBool("room", ChatWidth() > 0);
  data->SetBool("open", chat_.open());
  Send(kStrip, Json(data));
}

bool BrowseWindow::ToggleChat() {
  if (!ChatEnabled() || !dock_ || !window_ || !window_->IsActive() ||
      model_.stopping() || !ready_ || restore_seed_ || close_gate_.pending()) return false;
  if (chat_.open()) {
    CloseChat();
    return true;
  }
  if (!ChatWidth()) {
    Send(kStrip, R"({"type":"chatNarrow"})");
    return true;
  }
  if (local_slots_.count(kChat) || views_.count(kChat)) return false;
  HideSuggestions(false);
  ShowMenu(false);
  ShowDownloads(false);
  find_.Close();
  const auto context = CefRequestContext::CreateContext(CefRequestContextSettings(), nullptr);
  if (!context || context->IsGlobal() || !context->GetCachePath().empty() ||
      context->IsSharingWith(shared_->local) || context->IsSharingWith(shared_->network) ||
      !chat_.Open()) return false;
  chat_context_ = context;
  if (!Attach(kChat, S::Chat, Document(S::Chat))) {
    ResetChat();
    return false;
  }
  window_->Layout();
  ChatState();
  return true;
}

// Do not mutate a Views hierarchy from the layout callback. Work against
// the current dock width, not an old client rectangle captured on resize.
void BrowseWindow::LayoutChat() {
  if (!ChatEnabled() || !window_ || model_.stopping() || chat_layout_posted_) return;
  const int width = ChatWidth();
  if (width == chat_width_ && (!chat_.open() || width > 0)) return;
  chat_layout_posted_ = Post([self = CefRefPtr<BrowseWindow>(this)] {
    self->chat_layout_posted_ = false;
    if (!self->window_ || self->model_.stopping()) return;
    self->chat_width_ = self->ChatWidth();
    if (!self->chat_width_ && self->chat_.open()) {
      self->CloseChat();
      self->Send(kStrip, R"({"type":"chatNarrow"})");
      return;
    }
    if (self->chat_.open() && self->chat_view_ && self->views_.count(kChat) &&
        self->chat_view_->width != self->chat_width_) {
      self->chat_view_->width = self->chat_width_;
      self->views_.at(kChat)->InvalidateLayout();
      self->window_->Layout();
    }
    self->ChatState();
  });
}

void BrowseWindow::ResetChat() {
  chat_.Close();
  // A router cancellation clears this reference in CancelChatQuery. If
  // we're closing first, complete the outstanding query exactly once.
  const auto reply = chat_reply_;
  chat_reply_ = nullptr;
  chat_ready_ = false;
  chat_query_ = 0;
  chat_message_ = 0;
  consent_.Dismiss();
  transport_.Cancel();
  chat_view_ = nullptr;
  chat_context_ = nullptr;
  if (reply) reply->Failure(410, "Closed");
}

void BrowseWindow::CloseChat() {
  if (!chat_.open()) return;
  ResetChat();
  // Let the router finish dispatching the acknowledgement. Removing this
  // specific browser destroys its document, transcript and request context.
  Post([self = CefRefPtr<BrowseWindow>(this)] {
    if (!self->window_ || self->model_.stopping() || self->chat_.open() || !self->dock_ ||
        !self->views_.count(kChat)) return;
    const auto view = self->views_.at(kChat);
    const bool focus = view->HasFocus();
    self->views_.erase(kChat);
    if (view->IsAttached()) self->dock_->RemoveChildView(view);
    self->Refresh(focus);
    self->ChatState();
  });
}

void BrowseWindow::SyncChat() {
  const auto browser = Get(kChat);
  if (!chat_ready_ || !chat_.open() || !ChatEnabled() || !browser) return;
  const auto frame = browser->GetMainFrame();
  if (!frame || !frame->IsValid() || !frame->IsMain() || frame->GetURL() != Document(S::Chat))
    return;
  ApplyUiZoom(kChat, browser);
  // This is NOT the Settings DTO. The panel sees no preferences other
  // than the presentation values shared by the other UI surfaces.
  auto detail = CefDictionaryValue::Create();
  detail->SetString("type", "chatAppearance");
  detail->SetBool("manual", chat_.manual());
  detail->SetString("locale", shared_->session->locale());
  detail->SetString("theme", shared_->session->theme());
  detail->SetString("accent", shared_->session->accent());
  frame->ExecuteJavaScript(EventScript(Json(detail)), Document(S::Chat), 0);
}

bool BrowseWindow::ChatFrame(Browser browser, Frame frame) const {
  if (!chat_.open() || !chat_ready_ || !ChatEnabled() || !Owns(kChat, browser) ||
      !frame || !frame->IsValid() || !frame->IsMain() || !frame->GetBrowser() ||
      !frame->GetBrowser()->IsSame(browser) || frame->GetURL() != Document(S::Chat)) return false;
  const auto main = browser->GetMainFrame();
  return main && main->IsValid() && main->GetIdentifier() == frame->GetIdentifier() &&
         main->GetURL() == Document(S::Chat);
}

void BrowseWindow::ChatQuery(Browser browser, Frame frame, int64_t query_id,
                             const CefString& raw, bool persistent, CefRefPtr<Router::Callback> cb) {
  const auto reject = [&] { cb->Failure(403, "Unavailable"); };
  if (!CefCurrentlyOn(TID_UI) || !ChatFrame(browser, frame) || !ready_ ||
      !CanQuery(S::Chat, true, true, persistent, frame->GetURL(), raw.length(),
                shared_->session->private_window(), shared_->session->local_profile(), ChatEnabled()))
    return reject();
  const auto request = BrowseCommand(S::Chat, raw, false, ChatEnabled());
  if (!request) return reject();
  const auto cmd = request->GetString("cmd");
  if (cmd == "chatClose") {
    CloseChat();
    cb->Success("{}");
    return;
  }
  const int id = request->GetInt("id");
  if (cmd == "chatStop") {
    if (!chat_reply_ || id != chat_message_) return reject();
    FailChat(410);
    cb->Success("{}");
    return;
  }
  const auto view = views_.at(kChat);
  if (cmd != "chatSubmit" || !ChatWidth() || !window_->IsActive() || !view->HasFocus() ||
      !view->IsVisible() || !view->IsEnabled() || restore_seed_ || close_gate_.pending() ||
      WithMenu() || WithDownloads() || suggestions_ ||
      chat_reply_) return reject();
  const auto ticket = chat_.Submit(id, request->GetString("text").ToString());
  if (ticket.expired()) return reject();
  chat_query_ = query_id;
  chat_message_ = id;
  chat_reply_ = cb;
  const auto frame_id = frame->GetIdentifier().ToString();
  if (chat_.manual()) {
    if (!Post([self = CefRefPtr<BrowseWindow>(this), ticket, frame_id] {
          self->ReviewChat(ticket, frame_id);
        })) FailChat(503);
    return;
  }
  // Synthetic delay only. No fetch, provider client, worker or filesystem.
  if (!CefPostDelayedTask(TID_UI, new Later([self = CefRefPtr<BrowseWindow>(this), ticket, frame_id] {
        if (!self->chat_.Current(ticket)) return;
        const auto browser = self->Get(kChat);
        const auto frame = browser ? browser->GetMainFrame() : nullptr;
        const auto reply = self->chat_reply_;
        self->chat_reply_ = nullptr;
        self->chat_query_ = 0;
        self->chat_message_ = 0;
        auto echo = self->chat_.Echo(ticket);
        if (!reply) return;
        if (!echo || !self->ChatFrame(browser, frame) || frame->GetIdentifier() != frame_id)
          return reply->Failure(410, "Closed");
        reply->Success(*echo);  // never interpolate message text into JavaScript
      }), 1200)) {
    CancelChatQuery(query_id);
    reject();
  }
}

void BrowseWindow::CancelChatQuery(int64_t query_id) {
  if (!chat_reply_ || query_id != chat_query_) return;
  chat_.Cancel(chat_message_);
  chat_reply_ = nullptr;
  chat_query_ = 0;
  chat_message_ = 0;
  consent_.Dismiss();
  transport_.Cancel();
}

void BrowseWindow::FailChat(int status) {
  const auto reply = chat_reply_;
  if (!reply) return;
  CancelChatQuery(chat_query_);
  reply->Failure(status, "Chat unavailable");  // never surface a provider error body
}

void BrowseWindow::DiscardReview() {
  if (consent_.visible()) FailChat(409);
}

Frame BrowseWindow::ManualFrame(const std::string& frame_id) const {
  if (!chat_.manual() || !chat_reply_ || !window_ || !window_->IsValid() ||
      window_->IsClosed() || !ChatWidth() || !ready_ || !views_.count(kChat)) return nullptr;
  const auto browser = Get(kChat);
  const auto frame = browser ? browser->GetMainFrame() : nullptr;
  return ChatFrame(browser, frame) && frame->GetIdentifier() == frame_id ? frame : nullptr;
}

void BrowseWindow::ReviewChat(const ChatTicket& ticket, const std::string& frame_id) {
  const auto message = ticket.lock();
  if (!message || !chat_.Current(ticket)) return;
  if (!ManualFrame(frame_id) || !window_->IsActive() || !views_.at(kChat)->HasFocus() ||
      close_gate_.pending() || WithMenu() || WithDownloads() || suggestions_ || transport_.busy())
    return FailChat(409);
  const auto& session = shared_->session;
  if (!consent_.Show(views_.at(kChat), message->text, scale_, session->locale() == "ru-RU",
                     session->theme(), session->accent(),
                     [self = CefRefPtr<BrowseWindow>(this), ticket, frame_id](
                         std::string model, std::string&& key, ChatEffort effort) {
                       self->ReviewedChat(ticket, frame_id, std::move(model), std::move(key), effort);
                     })) FailChat(413);
}

// Sole send site. A renderer can only queue a review. Only the native
// approval button supplies the transient fields, never a posted UI task.
void BrowseWindow::ReviewedChat(const ChatTicket& ticket, const std::string& frame_id,
                                std::string model, std::string&& key, ChatEffort effort) {
  if (!chat_.Current(ticket)) return;
  auto frame = ManualFrame(frame_id);
  if (!frame || model.empty() || key.empty() || !views_.at(kChat)->IsDrawn() ||
      close_gate_.pending() || WithMenu() || WithDownloads() || suggestions_ || transport_.busy())
    return FailChat(409);
  auto text = chat_.Approve(ticket);
  if (!text) return;
  if (!transport_.Send(std::move(model), std::move(key), std::move(*text), effort,
          [self = CefRefPtr<BrowseWindow>(this), ticket, frame_id](ChatResult response) {
            self->CompleteChat(ticket, frame_id, std::move(response));
          }, chat_context_, shared_->local, shared_->network))
    return FailChat(503);
  const auto event = CefDictionaryValue::Create();
  event->SetString("type", "chatSending");
  event->SetInt("id", chat_message_);
  frame->ExecuteJavaScript(EventScript(Json(event)), Document(S::Chat), 0);
}

void BrowseWindow::CompleteChat(const ChatTicket& ticket, const std::string& frame_id,
                                ChatResult result) {
  if (!chat_.Finish(ticket)) return;  // late, duplicate or a previous dock
  if (!ManualFrame(frame_id)) return FailChat(410);
  if (result.error != ChatError::None || !ChatSession::ValidText(result.text)) {
    switch (result.error) {
      case ChatError::Auth: return FailChat(401);
      case ChatError::RateLimit: return FailChat(429);
      case ChatError::Timeout: return FailChat(504);
      case ChatError::Invalid:
      case ChatError::Rejected: return FailChat(400);
      case ChatError::InvalidResponse:
      case ChatError::Incomplete:
      case ChatError::None: return FailChat(502);
      default: return FailChat(503);
    }
  }
  const auto reply = chat_reply_;
  chat_reply_ = nullptr;
  chat_query_ = 0;
  chat_message_ = 0;
  reply->Success(result.text);  // text-only callback, never script or HTML
}

bool BrowseWindow::VisibleDocument(const LocalSource& source, S expected) const {
  if (!source.valid() || !window_ || !window_->IsVisible() || !ready_ || model_.stopping() ||
      restore_seed_ || close_gate_.pending() || menu_wanted_ || WithDownloads() ||
      model_.Replacing(source.tab) || !ledger_.Live(source.tab) || ShownSlot() != -source.tab ||
      !pages_.count(source.tab) || pages_.at(source.tab).surface != expected) return false;
  const auto browser = Get(-source.tab);
  const auto frame = browser ? browser->GetMainFrame() : nullptr;
  return frame && frame->IsValid() && frame->IsMain() && frame->GetURL() == Document(expected) &&
         frame->GetIdentifier() == source.frame && views_.at(-source.tab)->IsVisible();
}

void BrowseWindow::DiscardBookmarkClear(bool notify) {
  if (!clearing_) return;
  const auto ticket = std::move(clearing_);
  shared_->session->CancelBookmarkClear(ticket);
  if (!notify) return;
  // No title, address, bookmark count or cross-profile broadcast. Even a
  // reloaded Settings document must not receive an earlier dialog's event.
  const auto browser = Get(-ticket->source.tab);
  const auto frame = browser ? browser->GetMainFrame() : nullptr;
  if (frame && frame->IsValid() && frame->IsMain() && frame->GetURL() == Document(S::Settings) &&
      frame->GetIdentifier() == ticket->source.frame) {
    const auto event = R"({"type":"bookmarkClearExpired","ticket":)" +
                       std::to_string(ticket->number) + "}";
    frame->ExecuteJavaScript(EventScript(event), Document(S::Settings), 0);
  }
}

std::optional<std::string> BrowseWindow::ClearCommand(const LocalSource& source, Dict request) {
  auto& session = *shared_->session;
  const auto cmd = request->GetString("cmd");
  const auto now = Clock::now();
  if (cmd == "bookmarksClearPreview") {
    if (!VisibleDocument(source, S::Settings) || !window_->IsActive()) return std::nullopt;
    if (clearing_ && !session.PendingBookmarkClear(clearing_, now)) DiscardBookmarkClear(true);
    auto ticket = session.BeginBookmarkClear(source, now);
    if (!ticket) return std::nullopt;
    if (!ticket->count) return R"({"count":0})";
    clearing_ = std::move(ticket);
    return R"({"count":)" + std::to_string(clearing_->count) +
           R"(,"ticket":)" + std::to_string(clearing_->number) + "}";
  }
  if (!clearing_ || !clearing_->source.Is(source) || request->GetInt("ticket") != clearing_->number)
    return std::nullopt;
  if (cmd == "bookmarksClearCancel") {
    DiscardBookmarkClear(false);
    return "{}";
  }
  if (VisibleDocument(source, S::Settings) && window_->IsActive()) {
    if (cmd == "bookmarksClearShown" && session.PresentBookmarkClear(clearing_, now))
      return "{}";
    if (cmd == "bookmarksClearConfirm" && session.ConfirmBookmarkClear(clearing_, now)) {
      const auto removed = clearing_->count;
      clearing_.reset();
      NotifyLibrary(LibraryChange::Bookmarks, -source.tab);
      Changed();
      return R"({"removed":)" + std::to_string(removed) + "}";
    }
  }
  DiscardBookmarkClear(true);
  return std::nullopt;
}

bool BrowseWindow::ImportView(const ImportSource& source) const {
  return shared_->session->local_profile() && !shared_->session->private_window() &&
         VisibleDocument(source, S::Import);
}

bool BrowseWindow::AllowPicker(TabId slot, Browser browser) const {
  if (!importing_ || slot != -importing_->source.tab || !Owns(slot, browser)) return false;
  return ImportView(importing_->source) && shared_->session->ImportPending(*importing_) &&
         shared_->session->PickerAllowed(importing_->source);
}

void BrowseWindow::AbandonImport(TabId tab) {
  if (!importing_ || importing_->source.tab != tab) return;
  shared_->session->LeaveImport(tab);
  importing_.reset();  // revoke late chooser and file worker results
}

void BrowseWindow::LaunchPicker(ImportTicket ticket) {
  if (!shared_->session->ImportPending(ticket)) return;
  const auto slot = -ticket.source.tab;
  const auto browser = Get(slot);
  if (!browser || !AllowPicker(slot, browser) || !window_->IsActive()) {
    AbandonImport(ticket.source.tab);
    Send(slot, R"({"type":"bookmarkImportChanged"})");
    return;
  }
  const bool ru = shared_->session->locale() == "ru-RU";
  browser->GetHost()->RunFileDialog(
      FILE_DIALOG_OPEN, bookmark_picker_.Arm(ticket.number, ru),
      "", {".html", ".htm"},
      new ImportChoice([self = CefRefPtr<BrowseWindow>(this), ticket](const auto& paths) {
        self->ChosenFile(ticket, paths);
      }));
}

void BrowseWindow::ChosenFile(const ImportTicket& ticket, const std::vector<CefString>& paths) {
  auto& session = *shared_->session;
  if (!session.ImportPending(ticket)) return;
  const auto tab = ticket.source.tab;
  // Recheck after the native picker: the original tab, document or window
  // may have disappeared while the chooser was on screen.
  if (!ImportView(ticket.source) || paths.size() != 1 || paths[0].empty()) {
    AbandonImport(tab);
    Send(-tab, R"({"type":"bookmarkImportChanged"})");
    return;
  }
  if (!session.BeginRead(ticket)) return;
  const auto selected = paths[0].ToString();
  if (CefString(selected) != paths[0]) { PreviewFile(ticket, nullptr); return; }
  Send(-tab, R"({"type":"bookmarkImportChanged"})");
  const std::weak_ptr<ImportTicket> life = importing_;
  // Never invoke a view, the IPC router or the profile on a file thread.
  // The sole strong token lives in BrowseWindow and Stop() always resets it.
  if (!CefPostTask(TID_FILE_USER_VISIBLE, new Later([this, life, selected] {
        if (life.expired()) return;
        auto result = ReadBookmarkHtml(selected);
        CefPostTask(TID_UI, new Later([this, life, result = std::move(result)] {
          if (auto current = life.lock()) PreviewFile(*current, result ? &*result : nullptr);
        }));
      }))) PreviewFile(ticket, nullptr);
}

void BrowseWindow::PreviewFile(const ImportTicket& ticket, const BookmarkInput* input) {
  if (!shared_->session->ImportPending(ticket)) return;
  if (!ImportView(ticket.source)) {
    AbandonImport(ticket.source.tab);
  } else {
    if (!shared_->session->PreviewImport(ticket, input)) return;
  }
  Send(-ticket.source.tab, R"({"type":"bookmarkImportChanged"})");
}

std::optional<std::string> BrowseWindow::ImportCommand(const ImportSource& source, Dict request) {
  if (!ImportView(source)) return std::nullopt;
  auto& session = *shared_->session;
  const auto cmd = request->GetString("cmd");
  if (cmd == "importStatus") {
    auto status = session.ImportStatus(source);
    if (importing_ && importing_->source.Is(source) && !session.ImportPending(*importing_))
      importing_.reset();
    return status;
  }
  if (!window_->IsActive()) return std::nullopt;
  if (cmd == "importBookmarksHtml") {
    auto ticket = session.BeginImport(source);
    if (!ticket) return std::nullopt;
    importing_ = std::make_shared<ImportTicket>(*ticket);
    if (!Post([self = CefRefPtr<BrowseWindow>(this), ticket = *ticket] { self->LaunchPicker(ticket); })) {
      AbandonImport(source.tab);
      return std::nullopt;
    }
    return "{}";
  }
  const ImportTicket ticket{source, request->GetInt("ticket")};
  if (cmd == "importCancel" && session.CancelImport(ticket)) {
    importing_.reset();
    return "{}";
  }
  if (cmd == "importConfirm") {
    const auto count = session.ConfirmImport(ticket);
    if (!count) return std::nullopt;
    importing_.reset();
    NotifyLibrary(LibraryChange::Bookmarks, -source.tab);
    Changed();  // refresh all ordinary bars and stars, no page loads
    return std::string("{\"added\":") + std::to_string(*count) + "}";
  }
  return std::nullopt;
}

void BrowseWindow::CaptureSession() {
  auto& plan = shared_->session->restore();
  if (!plan.recording() || shared_->session->private_window() || !window_ ||
      !ready_ || !model_.CanChangeOrder()) return;
  std::vector<std::string> targets;
  for (const auto& tab : model_.tabs()) {
    if (!ledger_.Live(tab.id) || !pages_.count(tab.id)) continue;
    const auto& page = pages_.at(tab.id);
    const bool web = page.surface == S::Web;
    if (page.surface == S::Session && !shared_->session->DeferredAvailable(page)) continue;
    auto browser = Get(web ? tab.id : -tab.id);
    if (!browser || browser->IsLoading() || shared_->downloads->Busy(tab.id)) continue;
    auto frame = browser->GetMainFrame();
    if (!frame || !frame->IsValid() || !frame->IsMain()) continue;
    auto entry = web ? browser->GetHost()->GetVisibleNavigationEntry() : nullptr;
    if (web && (!entry || !entry->IsValid())) continue;
    auto target = web ? page.SnapshotTarget(frame->GetURL(), false, entry->GetURL(),
                              entry->GetOriginalURL(), entry->GetHttpStatusCode(), entry->HasPostData())
                      : page.SnapshotTarget(frame->GetURL(), false);
    if (target) targets.push_back(*target);
  }
  plan.Capture(std::move(targets));
}

bool BrowseWindow::PositionRestore() {
  if (!window_ || !lane_ || !restore_bar_ || !restore_bar_->IsValid()) return false;
  const auto area = lane_->GetBounds();
  auto bounds = scale_.Session(area.width, area.height);
  if (bounds.IsEmpty()) return false;
  bounds.x += area.x;
  bounds.y += area.y;
  if (restore_bar_->GetBounds() != bounds) restore_bar_->SetBounds(bounds);
  return true;
}

bool BrowseWindow::BlankSeed(TabId id) const {
  const auto it = pages_.find(id);
  return id > 0 && model_.active() == id && model_.tabs().size() == 1 &&
         model_.CanChangeOrder() && ledger_.Live(id) && it != pages_.end() &&
         it->second.surface == S::NewTab && it->second.previous_get.empty() &&
         !shared_->downloads->Busy(id);
}

void BrowseWindow::ShowRestore() {
  if (!restore_seed_ || restore_posted_ || !restore_ready_ || !window_ || !ready_ ||
      model_.stopping() || !ledger_.Live(restore_seed_)) return;
  if (!BlankSeed(restore_seed_) || !Get(kSession) || !PositionRestore()) {
    DecideRestore(false);
    return;
  }
  if (restore_bar_->IsVisible()) return;
  for (const auto& [slot, view] : views_) {
    if (Overlay(slot) || !view->IsValid() || !view->IsEnabled()) continue;
    restore_disabled_.insert(slot);
    view->SetEnabled(false);
  }
  restore_bar_->SetVisible(true);
  views_.at(kSession)->RequestFocus();
}

bool BrowseWindow::DecideRestore(bool accept) {
  auto& plan = shared_->session->restore();
  const auto seed = restore_seed_;
  if (!seed || !window_ || model_.stopping() || restore_posted_ || !plan.Offering(seed)) return false;
  if (accept && (!ready_ || !restore_ready_ || !window_->IsActive() || !BlankSeed(seed) ||
      !restore_bar_ || !restore_bar_->IsValid() || !restore_bar_->IsVisible())) return false;
  std::vector<std::string> targets;
  if (accept) targets = plan.Accept(seed);
  else if (!plan.Decline(seed)) return false;
  restore_posted_ = true;
  return Post([self = CefRefPtr<BrowseWindow>(this), seed, targets = std::move(targets)] {
    if (!self->window_ || self->model_.stopping() || self->restore_seed_ != seed) return;
    if (self->restore_bar_ && self->restore_bar_->IsValid()) self->restore_bar_->SetVisible(false);
    for (auto slot : self->restore_disabled_) {
      auto it = self->views_.find(slot);
      if (it != self->views_.end() && it->second->IsValid()) it->second->SetEnabled(true);
    }
    self->restore_disabled_.clear();
    self->restore_seed_ = 0;
    if (!targets.empty() && !self->MountSession(seed, targets))
      std::cerr << "Could not restore tabs; preserving the saved list\n";
    self->Refresh(true);
  });
}

bool BrowseWindow::MountSession(TabId seed, const std::vector<std::string>& targets) {
  if (!BlankSeed(seed) || targets.empty() || targets.size() > kTabLimit) return false;
  std::vector<TabId> created;
  // The extra physical slot is the existing empty seed. Keep it alive
  // through attachment so any failure can roll back without losing it.
  for (const auto& url : targets) {
    if (!ledger_.CanCreate()) break;
    const bool web = LocalDocument(url) == S::Web;
    const auto out = model_.Open(false);
    if (!out.create) break;
    if (web) {
      auto& page = pages_[out.create];
      page.surface = S::Session;
      page.deferred_get = url;
    }
    // A web address never reaches Attach: the paired network view starts
    // blank even for the first restored tab. Refresh does not redeem it.
    if (!Apply(out, web ? "" : url)) break;
    created.push_back(out.create);
  }
  if (created.size() != targets.size()) {
    for (auto id : created) Apply(model_.Close(id, LastTab::Keep));
    return false;
  }
  Apply(model_.Close(seed, LastTab::Keep));
  model_.Activate(created.front());
  return shared_->session->restore().Complete(seed);
}

bool BrowseWindow::LoadSaved(TabId id, SavedGesture gesture) {
  if (!window_ || !ready_ || model_.stopping() || !pages_.count(id) || !Get(-id)) return false;
  const SavedSelection selection{id, model_.active(), ShownSlot(), gesture, ledger_.Live(id),
      window_->IsActive(), window_->IsVisible() && views_.at(-id)->IsVisible(),
      restore_seed_ || close_gate_.pending() || menu_wanted_ || WithDownloads() || model_.Replacing(id)};
  const auto target = shared_->session->SelectSaved(selection, pages_.at(id));
  return target && Navigate(*target);
}

std::optional<std::string> BrowseWindow::SessionCommand(TabId slot, Dict request) {
  if (slot >= 0 || (Overlay(slot) && slot != kSession) || shared_->session->private_window())
    return std::nullopt;
  const bool prompt = slot == kSession;
  if (prompt ? !restore_seed_ : !pages_.count(-slot) || pages_.at(-slot).surface != S::Session)
    return std::nullopt;
  const auto cmd = request->GetString("cmd");
  if (cmd == "designGet") {
    bool unchanged;
    return shared_->session->Query(request, unchanged);
  }
  if (cmd == "settingsData") {
    auto out = CefDictionaryValue::Create();
    out->SetString("locale", shared_->session->locale());
    return Json(out);
  }
  const auto id = prompt ? restore_seed_ : -slot;
  if (cmd == "sessionInfo")
    return shared_->session->SessionInfo(id, prompt ? nullptr : &pages_.at(id));
  if (request->GetInt("ticket") != id || close_gate_.pending() || !window_->IsActive())
    return std::nullopt;
  if (prompt) {
    if ((cmd == "restoreSession" || cmd == "discardSession") && DecideRestore(cmd == "restoreSession"))
      return "{}";
  } else if (slot == ShownSlot() && !restore_seed_ && ledger_.Live(id) && !menu_wanted_ && !WithDownloads()) {
    if (cmd == "openSavedTab" && LoadSaved(id, SavedGesture::Button)) return "{}";
    if (cmd == "closeSavedTab" && CloseTab(id)) return "{}";
  }
  return std::nullopt;
}

CloseContents BrowseWindow::ClosingContents() const {
  CloseContents out;
  for (const auto& tab : model_.tabs()) out.tabs.push_back(tab.id);
  out.transfers = shared_->downloads->ActiveFor(out.tabs);
  if (close_gate_.last_tab()) out.FromTab(shared_->session->last_tab_close());
  return out;
}

bool BrowseWindow::CanClose(Window window) {
  if (model_.stopping()) return true;  // teardown of a failed or closing window
  if (!window_ || !window || !window_->IsSame(window)) return false;
  if (views_.count(kWelcome) || restore_seed_) return true;
  const auto action = close_gate_.Request(ClosingContents());
  if (action == CloseGate::Action::Allow) return true;
  // Do not construct or destroy a child view inside a window-manager
  // callback. Repeated close requests are not affirmative answers.
  if (action != CloseGate::Action::Wait) ScheduleConfirm();
  return false;
}

void BrowseWindow::ReviewClose() {
  if (!window_ || model_.stopping() || !close_gate_.pending()) return;
  if (close_gate_.Review(ClosingContents()) != CloseGate::Action::Wait)
    ScheduleConfirm();
}

void BrowseWindow::ScheduleConfirm() {
  if (close_gate_.pending()) {
    DiscardReview();
    DiscardBookmarkClear(true);
  }
  if (confirm_posted_ || !window_ || model_.stopping()) return;
  confirm_posted_ = Post([self = CefRefPtr<BrowseWindow>(this)] {
    self->confirm_posted_ = false;
    self->SyncConfirm();
  });
}

bool BrowseWindow::PositionConfirm() {
  if (!window_ || !confirm_ || !confirm_->IsValid()) return false;
  const auto area = window_->GetClientAreaBoundsInScreen();
  const auto bounds = scale_.Confirm(area.width, area.height, confirm_downloads_);
  if (bounds.IsEmpty()) return false;
  if (confirm_->GetBounds() != bounds) confirm_->SetBounds(bounds);
  return true;
}

void BrowseWindow::CancelConfirm() {
  close_gate_.Cancel();
  if (confirm_ && confirm_->IsValid()) confirm_->SetVisible(false);
  const bool restore = !disabled_views_.empty();
  for (auto slot : disabled_views_) {
    auto it = views_.find(slot);
    if (it != views_.end() && it->second->IsValid()) it->second->SetEnabled(true);
  }
  disabled_views_.clear();
  const auto active = ShownSlot();
  if (restore && Get(active)) views_.at(active)->RequestFocus();
}

void BrowseWindow::ConfirmUnavailable() {
  confirm_failed_ = true;
  confirm_ready_ = false;
  close_gate_.Cancel();
  ScheduleConfirm();
}

void BrowseWindow::SyncConfirm() {
  if (!window_ || model_.stopping()) return;
  if (confirm_failed_ || !close_gate_.pending()) {
    CancelConfirm();
    if (confirm_failed_) Send(kStrip, R"({"type":"closeUnavailable"})");
    return;
  }
  HideSuggestions(false);
  ShowMenu(false);
  ShowDownloads(false);
  find_.Close();
  if (!confirm_ && !Attach(kConfirm, S::CloseConfirm, Document(S::CloseConfirm))) {
    ConfirmUnavailable();
    return;
  }
  if (!confirm_ready_ || !Get(kConfirm)) return;
  if (!confirm_ || !confirm_->IsValid()) {
    ConfirmUnavailable();
    return;
  }
  if (const auto prompt = close_gate_.Present()) {
    // Keep an earlier question hidden until the correct counters have
    // actually reached the trusted document.
    confirm_->SetVisible(false);
    confirm_downloads_ = prompt->downloads > 0;
    auto data = CefDictionaryValue::Create();
    data->SetString("type", "confirmClose");
    data->SetInt("ticket", prompt->ticket);
    data->SetInt("count", prompt->count);
    data->SetInt("downloads", prompt->downloads);
    data->SetBool("lastTab", close_gate_.last_tab());
    Send(kConfirm, Json(data));
  }
  if (!close_gate_.visible()) return;
  if (!PositionConfirm()) {
    CancelConfirm();
    return;
  }
  for (const auto& [slot, view] : views_) {
    if (Overlay(slot) || !view->IsValid() || !view->IsEnabled()) continue;
    disabled_views_.insert(slot);
    view->SetEnabled(false);
  }
  confirm_->SetVisible(true);
  views_.at(kConfirm)->RequestFocus();
}

std::optional<std::string> BrowseWindow::ConfirmCommand(Dict request) {
  const auto cmd = request->GetString("cmd");
  if (cmd == "designGet" || cmd == "settingsData") {
    bool unchanged;
    return shared_->session->Query(request, unchanged);
  }
  if (!close_gate_.pending() || !confirm_ready_ || confirm_failed_ ||
      !confirm_ || !confirm_->IsValid()) return std::nullopt;
  ReviewClose();
  const int ticket = request->GetInt("ticket");
  if (cmd == "confirmPresented") {
    if (!close_gate_.Presented(ticket)) return std::nullopt;
    SyncConfirm();
    if (!close_gate_.visible()) return std::nullopt;
    return "{}";
  }
  const bool yes = cmd == "closeYes";
  if ((!yes && cmd != "closeNo") || !confirm_->IsVisible() ||
      (yes && !window_->IsActive()) || !close_gate_.Answer(ticket, yes, ClosingContents()))
    return std::nullopt;
  if (!yes) {
    CancelConfirm();
    return "{}";
  }
  // Acknowledge IPC first. CanClose compares the actual affected set again
  // and consumes this approval exactly once. A delayed task never closes
  // a window whose question has since been canceled or replaced.
  if (!Post([self = CefRefPtr<BrowseWindow>(this), ticket] {
        if (self->window_ && !self->model_.stopping() && self->close_gate_.approved(ticket))
          self->window_->Close();
      })) {
    CancelConfirm();
    return std::nullopt;
  }
  return "{}";
}

void BrowseWindow::Stop() {
  if (model_.stopping()) return;
  ResetChat();
  find_.Close();
  DiscardBookmarkClear(false);
  if (importing_) AbandonImport(importing_->source.tab);
  ready_ = popup_ready_ = card_ready_ = card_wanted_ = false;
  menu_ready_ = menu_wanted_ = false;
  close_gate_.Cancel();
  disabled_views_.clear();
  errors_ = PageErrors();
  cold_.clear();
  for (const auto& [id, page] : pages_) shared_->downloads->Detach(id);
  ledger_.Stop();
  model_.Shutdown();
}

void BrowseWindow::Fail(const char* reason) {
  if (model_.stopping()) return;
  std::cerr << "ROOTED Linux browsing session: " << reason << '\n';
  shared_->lifetime->Failed(window_id_);
  Stop();
  Post([self = CefRefPtr<BrowseWindow>(this)] {
    if (self->window_) self->window_->Close();
  });
}

void BrowseWindow::OnWindowDestroyed(Window) {
  Stop();
  window_ = nullptr;
  restore_bar_ = nullptr;
  content_ = nullptr;
  lane_ = nullptr;
  cold_overlay_ = nullptr;
  cold_cover_ = nullptr;
  dock_ = nullptr;
  popup_ = nullptr;
  card_ = nullptr;
  menu_ = nullptr;
  confirm_ = nullptr;
  strip_ = nullptr;
  auto releasing = std::move(views_);
  releasing.clear();
  MaybeQuit();
}

void BrowseWindow::MaybeQuit() {
  if (drained_ || window_ || !local_slots_.empty() || !ledger_.drained() || !model_.drained()) return;
  drained_ = true;
  shared_->windows.erase(this);
  if (shared_->lifetime->Drained(window_id_)) CefQuitMessageLoop();
}

bool BrowseWindow::Attach(TabId slot, S page, const std::string& url) {
  if (!window_ || model_.stopping() || views_.count(slot)) return false;
  if ((slot == kChat) != (page == S::Chat) ||
      (slot == kChat && (!ChatEnabled() || !dock_ || !chat_context_ || !chat_.open() ||
                        !ChatWidth()))) return false;
  if (page == S::Import && (slot >= 0 || Overlay(slot) || slot == kWelcome || slot == kError ||
      !shared_->session->local_profile() || shared_->session->private_window() ||
      !pages_.count(-slot) || pages_.at(-slot).surface != S::Import)) return false;
  if ((page == S::Session && (shared_->session->private_window() ||
          (slot == kSession ? !restore_seed_ : slot >= 0 || Overlay(slot) || !pages_.count(-slot) ||
           pages_.at(-slot).deferred_get.empty()))) || (slot == kSession && page != S::Session)) return false;
  if ((slot == kWelcome) != (page == S::Welcome) ||
      shared_->session->pending_welcome() != (slot == kWelcome) ||
      shared_->session->cancelled_welcome()) return false;
  const bool local = page != S::Web;
  if (local != (slot <= 0) ||
      (local ? url != Document(page, shared_->session->private_window()) :
               !url.empty() && !HttpURL(url))) return false;
  if (slot >= 0 ? !ledger_.Reserve(slot) : !local_slots_.insert(slot).second) return false;
  CefRefPtr<CefClient> client;
  if (local) client = new LocalClient(this, slot, page);
  else client = new WebClient(this, slot);
  CefRefPtr<BrowseView> delegate = new BrowseView(page);
  if (slot == kStrip) {
    strip_ = delegate;
    strip_->height = scale_.StripHeight(shared_->session->show_bar());
  }
  CefBrowserSettings settings;
  settings.background_color = BrowseFirstFrame(local, Overlay(slot), Canvas());
  if (page == S::Chat) {
    chat_view_ = delegate;
    chat_width_ = delegate->width = ChatWidth();
    settings.javascript_access_clipboard = STATE_DISABLED;
    settings.javascript_dom_paste = STATE_DISABLED;
    settings.local_storage = STATE_DISABLED;
    settings.webgl = STATE_DISABLED;
  }
  auto view = CefBrowserView::CreateBrowserView(
      client, url, settings, local ? OfflineViewInfo() : nullptr,
      page == S::Chat ? chat_context_ : local ? shared_->local : shared_->network, delegate);
  if (view) {
    // AddedToWidget may call OnAfterCreated synchronously.
    views_.emplace(slot, view);
    if (Overlay(slot)) {
      auto& overlay = slot == kPopup ? popup_ : slot == kCard ? card_ :
                      slot == kConfirm ? confirm_ : slot == kSession ? restore_bar_ : menu_;
      overlay = window_->AddOverlayView(view, CEF_DOCKING_MODE_CUSTOM, slot != kPopup);
      if (overlay && overlay->IsValid()) {
        if (slot == kSession) overlay->SetVisible(false);
        // Hidden initial bounds, replaced with a client-clamped rectangle before showing.
        overlay->SetBounds(CefRect(0, scale_.StripHeight(shared_->session->show_bar()),
                                   scale_.Dip(360), scale_.Dip(160)));
        return true;
      }
    } else if (slot == kChat) {
      dock_->AddChildView(view);
    } else if (slot == kStrip || slot == kWelcome) {
      window_->AddChildView(view);
    } else {
      // Refresh alone reveals content from the latest selection after attach.
      view->SetVisible(false);
      content_->AddChildView(view);
    }
    if (!Overlay(slot) && view->IsAttached()) {
      // A late network error can attach its own view behind the prompt.
      if (close_gate_.visible() && view->IsEnabled()) {
        disabled_views_.insert(slot);
        view->SetEnabled(false);
      }
      return true;
    }
    views_.erase(slot);
  }
  if (slot >= 0) ledger_.Release(slot);
  else local_slots_.erase(slot);
  return false;
}

void BrowseWindow::Created(TabId slot) {
  if (slot == kWelcome || slot == kChat) return;
  if (slot >= 0 && !ledger_.Created(slot)) return;
  if (slot > 0) Apply(model_.Created(slot));
  if (!model_.stopping() && !Overlay(slot)) {
    // Do not move focus off a newer selection when an asynchronous pair
    // arrives. Either the local or network view can finish attaching first.
    Post([self = CefRefPtr<BrowseWindow>(this), slot] {
      const auto id = self->model_.active();
      const bool home = id && (slot == id || slot == -id) && self->pages_.count(id) &&
                        !self->pages_.at(id).previous_get.empty();
      self->Refresh(home);
    });
  }
}

void BrowseWindow::Drop(TabId slot) {
  auto it = views_.find(slot);
  if (it == views_.end() || !content_) return;
  auto view = std::move(it->second);
  views_.erase(it);
  if (view->IsAttached()) content_->RemoveChildView(view);
}

void BrowseWindow::Retire(TabId id) {
  if (id <= 0 || model_.stopping() || !ledger_.Retire(id)) return;
  cold_.erase(id);
  if (clearing_ && clearing_->source.tab == id) DiscardBookmarkClear(false);
  AbandonImport(id);
  shared_->downloads->Detach(id);
  errors_.Forget(id);
  Post([self = CefRefPtr<BrowseWindow>(this), id] {
    if (self->model_.stopping()) return;
    self->Drop(-id);
    self->Drop(id);
  });
}

void BrowseWindow::Closed(TabId slot) {
  if (slot >= 0 ? !ledger_.Release(slot) : !local_slots_.erase(slot)) return;
  views_.erase(slot);
  if (clearing_ && (slot == clearing_->source.tab || slot == -clearing_->source.tab))
    DiscardBookmarkClear(false);
  if (slot > 0) {
    cold_.erase(slot);
    AbandonImport(slot);
    shared_->downloads->Detach(slot);
    errors_.Forget(slot);
    pages_.erase(slot);
    const auto out = model_.Closed(slot);
    if (!model_.stopping()) {
      const bool posted = Post([self = CefRefPtr<BrowseWindow>(this), slot, out] {
        if (self->model_.stopping()) return;
        self->Drop(-slot);
        if (out.create && self->ledger_.ContinuePostedOpen(self->model_, out.create))
          self->Apply(out);
        self->Refresh(false);
      });
      if (!posted && out.create) model_.Failed(out.create);
    }
  } else if (slot == kChat) {
    ResetChat();
    ChatState();
  } else if (slot == kSession) {
    restore_bar_ = nullptr;
    if (!model_.stopping()) DecideRestore(false);
  } else if (slot == kWelcome) {
    if (!model_.stopping() && shared_->session->pending_welcome()) Fail("welcome closed unexpectedly");
  } else if (slot == kConfirm) {
    confirm_ = nullptr;
    if (!model_.stopping()) ConfirmUnavailable();
  } else if (slot == kError) {
    if (!model_.stopping()) ErrorUnavailable();
  } else if (slot == kMenu) {
    ShowMenu(false);
    menu_ready_ = false;
    menu_ = nullptr;
  } else if (slot == kCard) {
    card_ready_ = card_wanted_ = false;
    card_ = nullptr;
  } else if ((slot == kStrip || slot == kPopup) && !model_.stopping()) {
    Fail("controls closed unexpectedly");
  }
  MaybeQuit();
}

Browser BrowseWindow::Get(TabId slot) const {
  auto it = views_.find(slot);
  if (!window_ || model_.stopping() || it == views_.end() || !it->second->IsValid() ||
      (slot >= 0 && !ledger_.Live(slot))) return nullptr;
  auto browser = it->second->GetBrowser();
  return browser && browser->IsValid() ? browser : nullptr;
}

bool BrowseWindow::Owns(TabId slot, Browser browser) const {
  const auto expected = Get(slot);
  return expected && browser && browser->IsSame(expected);
}

WebTab* BrowseWindow::Page(TabId id, Browser browser) {
  auto it = pages_.find(id);
  return it != pages_.end() && it->second.surface == S::Web && Owns(id, browser)
             ? &it->second : nullptr;
}

TabId BrowseWindow::ActiveSlot() const {
  const auto it = pages_.find(model_.active());
  if (it == pages_.end()) return kStrip;
  return it->second.surface == S::Web ? it->first : -it->first;
}

bool BrowseWindow::Apply(const Effects& out, const std::string& url) {
  for (auto id : out.defer_close) Retire(id);
  if (!out.create) return !out.exhausted;
  const auto id = out.create;
  if (Overlay(-id) || -id == kError || -id == kWelcome) { model_.Failed(id); return false; }
  auto& page = pages_[id];
  if (!url.empty()) page.surface = LocalDocument(url);
  const bool local = page.surface != S::Web;
  if (!local) {
    page.url = url;
    page.loading = true;
  }
  // A trusted document never shares a browser/renderer capability with a
  // web page. The empty network view starts without any destination.
  if ((local && !Attach(-id, page.surface, Document(page.surface))) ||
      !Attach(id, S::Web, local ? "" : url)) {
    Drop(-id);
    pages_.erase(id);
    model_.Failed(id);
    return false;
  }
  return true;
}

bool BrowseWindow::Open(const std::string& target, bool foreground, TabId opener, TabId after) {
  if (model_.stopping() || close_gate_.pending() ||
      model_.tabs().size() >= kTabLimit || !ledger_.CanCreate()) return false;
  const auto page = LocalDocument(target);
  if (page == S::Import && (!shared_->session->local_profile() || shared_->session->private_window() ||
      !window_ || !window_->IsActive() || !ready_ || restore_seed_ || menu_wanted_ || WithDownloads() ||
      !pages_.count(model_.active()) || pages_.at(model_.active()).surface != S::Settings ||
      ShownSlot() != -model_.active())) return false;
  if (page == S::Chrome || page == S::Suggestions || page == S::DownloadCard || page == S::MainMenu ||
      page == S::PageError || page == S::CloseConfirm || page == S::Welcome || page == S::Session ||
      (page == S::Web && !target.empty() && !HttpURL(target))) return false;
  std::string host;
  if (page == S::Shields && ActiveSlot() > 0 && pages_.count(model_.active())) {
    host = filter::FilterEngine::HostFromUrl(pages_.at(model_.active()).url);
    if (!BrowseShields::ValidHost(host)) host.clear();
  }
  const auto out = after ? model_.OpenAfter(after) : model_.Open(foreground, opener);
  const bool ok = out.create && Apply(out, target);
  if (ok && page == S::Shields && pages_.count(out.create))
    pages_.at(out.create).shields_host = std::move(host);
  Refresh(ok && foreground);
  return ok;
}

bool BrowseWindow::GoHome(TabId id) {
  if (!id || !ready_ || !window_->IsActive() || !model_.CanChangeOrder() ||
      !ledger_.Live(id) || !pages_.count(id)) return false;
  auto& page = pages_.at(id);
  if (page.surface == S::NewTab) {
    HideSuggestions(false);
    Refresh(true);  // preserve the pending one-step Back
    return true;
  }
  if (shared_->downloads->Busy(id)) {
    Send(kStrip, R"({"type":"keepDownload"})");
    return false;
  }
  const auto unavailable = [&] {
    Send(kStrip, R"({"type":"homeUnavailable"})");
    return false;
  };
  const auto browser = Get(id);
  if (!browser || browser->IsLoading() || ShownSlot() != id || !ledger_.CanCreate()) return unavailable();
  const auto frame = browser->GetMainFrame();
  const auto entry = browser->GetHost()->GetVisibleNavigationEntry();
  if (!frame || !frame->IsValid() || !entry || !entry->IsValid() ||
      !page.CanGoHome(frame->GetURL(), entry->GetURL(), entry->GetOriginalURL(),
                      entry->GetHttpStatusCode(), entry->HasPostData())) return unavailable();

  // Never navigate the web renderer to a privileged URL. Give this position
  // fresh views, leaving the current one intact if creation fails. No address
  // is loaded, added to closed tabs, or handed to the trusted start page.
  const auto out = model_.ReplaceActive(id);
  if (!out.create) return unavailable();
  auto& home = pages_[out.create];
  home.previous_get = page.url;
  home.back = true;
  if (!Apply(out)) {
    pages_.erase(out.create);
    return unavailable();
  }
  Refresh(model_.active() == out.create);
  return true;
}

bool BrowseWindow::OwnsCold(const ColdRecord& state, Browser browser, Frame frame) const {
  if (!browser || !frame || !frame->IsMain() || !frame->IsValid() ||
      state.key.browser != browser->GetIdentifier() || !Owns(state.key.tab, browser) ||
      frame->GetIdentifier().ToString() != state.key.frame) return false;
  const auto current = browser->GetMainFrame();
  return current && current->IsValid() && current->GetIdentifier() == frame->GetIdentifier();
}

void BrowseWindow::ArmCold(TabId id, Browser browser, Frame frame, const std::string& target) {
  if (error_disabled_ || cold_.count(id) ||
      cold_serial_ == std::numeric_limits<uint64_t>::max() || !frame->IsMain() || !Owns(id, browser) ||
      !PositionColdOverlay()) return;
  const auto previous = frame->GetURL();
  if (!previous.empty() && previous != "about:blank") return;
  ColdRecord state{};
  state.key = {id, browser->GetIdentifier(), frame->GetIdentifier().ToString(), ++cold_serial_};
  state.target = target;
  if (!state.gate.Arm(state.key, target, false, false)) return;

  // A visual watchdog, not a browsing timeout. A slow first Web response
  // is still allowed to finish under Chromium's ordinary network policy.
  const auto key = state.key;
  if (!CefPostDelayedTask(TID_UI, new Later([self = CefRefPtr<BrowseWindow>(this),
                                           id, browser_id = key.browser, generation = key.generation] {
        self->ExpireCold(id, browser_id, generation);
      }), 20000)) return;
  cold_.emplace(id, std::move(state));
}

bool BrowseWindow::AllowColdBrowse(TabId id, Browser browser, Frame frame, const std::string& url,
                                   bool direct, bool redirect) {
  auto it = cold_.find(id);
  if (it == cold_.end()) return true;
  if (!cold_overlay_ || !cold_overlay_->IsValid()) {
    CancelCold(id);
    return true;
  }
  auto& state = it->second;
  if (state.failed || !OwnsCold(state, browser, frame) || !direct) return false;
  if (!state.started) {
    if (redirect || url != state.target) return false;
    state.started = true;
    return true;
  }
  // With no load-callback request ID, a second independent request cannot
  // be authorised to overlap the first callback lineage.
  if (!redirect || !state.gate.Redirect(state.key, state.target, url)) return false;
  state.target = url;
  return true;
}

void BrowseWindow::RebindCold(TabId id, Browser browser, Frame prior, Frame fresh) {
  auto it = cold_.find(id);
  if (it == cold_.end() || !prior || !fresh || !fresh->IsMain() || !fresh->IsValid()) return;
  auto& state = it->second;
  if (!state.started || state.failed || !browser || state.key.browser != browser->GetIdentifier() ||
      !Owns(id, browser) || state.key.frame != prior->GetIdentifier().ToString()) return;
  auto main = browser->GetMainFrame();
  if (!main || main->GetIdentifier() != fresh->GetIdentifier()) return;
  auto next = fresh->GetIdentifier().ToString();
  if (state.gate.RebindMainFrame(state.key, next)) state.key.frame = std::move(next);
}

void BrowseWindow::CommitCold(TabId id, Browser browser, Frame frame) {
  auto it = cold_.find(id);
  if (it == cold_.end()) return;
  auto& state = it->second;
  if (!state.started || state.failed || !OwnsCold(state, browser, frame)) return;
  const auto url = HttpURL(frame->GetURL());
  if (!url || *url != state.target || !state.gate.Matches(state.key)) return;

  // Losing the overlay is a presentation failure, never a request failure.
  if (!cold_overlay_ || !cold_overlay_->IsValid() || (id == ShownSlot() && !ColdMaskVisible())) {
    CancelCold(id);
    return;
  }
  if (state.gate.Commit(state.key, *url, model_.active(), false) == ColdWebCommit::Ignored)
    return;
  // This is a main document commit, not a paint signal.
  cold_.erase(it);
  ShowColdCover(ShownSlot());
}

bool BrowseWindow::ColdCovered(TabId id) const {
  auto it = cold_.find(id);
  return it != cold_.end() && id == ShownSlot() &&
      (it->second.failed || it->second.gate.ShouldCover(it->second.key, id));
}

bool BrowseWindow::ColdMaskVisible() const {
  return cold_overlay_ && cold_overlay_->IsValid() && cold_overlay_->IsVisible();
}

bool BrowseWindow::PositionColdOverlay() {
  if (!window_ || !content_ || !content_->IsValid() || !cold_cover_ || !cold_cover_->IsValid() ||
      !cold_overlay_ || !cold_overlay_->IsValid() ||
      cold_overlay_->GetDockingMode() != CEF_DOCKING_MODE_CUSTOM) return false;
  const auto host = cold_overlay_->GetWindow();
  const auto panel = cold_overlay_->GetContentsView();
  if (!host || !host->IsSame(window_) || !panel || !panel->IsSame(cold_cover_)) return false;
  const auto area = window_->GetClientAreaBoundsInScreen();
  const auto pane = content_->GetBounds();
  CefPoint origin(0, 0);
  if (area.IsEmpty() || pane.IsEmpty() || !content_->ConvertPointToWindow(origin)) return false;
  // Convert the content origin, not its parent-relative bounds. Contents may
  // be nested within a dock. All these coordinates are window DIPs.
  const int left = std::max(origin.x, 0);
  const int top = std::max(origin.y, 0);
  const int right = static_cast<int>(std::min<int64_t>(area.width, int64_t{origin.x} + pane.width));
  const int bottom = static_cast<int>(std::min<int64_t>(area.height, int64_t{origin.y} + pane.height));
  if (right <= left || bottom <= top) return false;
  const CefRect clip(left, top, right - left, bottom - top);
  if (cold_overlay_->GetBounds() != clip) cold_overlay_->SetBounds(clip);
  return cold_overlay_->IsValid() && cold_overlay_->GetBounds() == clip;
}

bool BrowseWindow::ShowColdCover(TabId selected) {
  if (!cold_overlay_) return false;
  // If the optional protected error surface itself fails, fall back to
  // the existing stock CEF failure path rather than trapping the tab.
  const auto pending = cold_.find(ActiveSlot());
  if (pending != cold_.end() && pending->second.failed && (selected == kError || error_disabled_))
    cold_.erase(pending);
  bool cover = selected > 0 && ColdCovered(selected);
  if (cover && !PositionColdOverlay()) {
    // Invalid geometry must not freeze or alter the navigation.
    const auto it = cold_.find(selected);
    if (it != cold_.end()) {
      it->second.gate.Cancel(it->second.key);
      cold_.erase(it);
    }
    cover = false;
  }
  if (cold_overlay_->IsValid() && cover != ColdMaskVisible()) {
    if (cover) cold_cover_->SetBackgroundColor(Canvas());
    cold_overlay_->SetVisible(cover);
  }
  return cover && ColdMaskVisible();
}

void BrowseWindow::CancelCold(TabId id) {
  const auto it = cold_.find(id);
  if (it == cold_.end()) return;
  it->second.gate.Cancel(it->second.key);
  cold_.erase(it);
  ShowColdCover(ShownSlot());
}

void BrowseWindow::ColdBrowserError(TabId id, Browser browser, Frame frame,
                                    const std::string& failed_url, bool protected_card) {
  auto it = cold_.find(id);
  if (it == cold_.end() || it->second.failed || it->second.target != failed_url ||
      !OwnsCold(it->second, browser, frame)) return;
  if (protected_card) {
    it->second.failed = true;
    it->second.gate.Cancel(it->second.key);
  } else {
    // ERR_ABORTED can be normal cancellation or native download handoff;
    // leave the stock dispatch untouched, without inventing a retry.
    CancelCold(id);
  }
}

void BrowseWindow::ExpireCold(TabId id, int browser_id, uint64_t generation) {
  const auto it = cold_.find(id);
  if (it == cold_.end() || !it->second.key.SameNavigation(id, browser_id, generation)) return;
  CancelCold(id);  // exact visual teardown only; do not stop the Web request
}

bool BrowseWindow::Navigate(const std::string& target) {
  if (LocalDocument(target) != S::Web) return Open(target);
  const auto url = HttpURL(target);
  if (!url) return false;
  const auto id = model_.active();
  auto browser = Get(id);
  if (!browser || !id || model_.Replacing(id)) return false;
  auto frame = browser->GetMainFrame();
  if (!frame || !frame->IsValid()) return false;
  // A second explicit address supersedes the first page under ordinary CEF.
  // Never reuse its visual generation or delay a valid command.
  if (cold_.count(id)) CancelCold(id);
  errors_.LeaveFailure(id);
  pages_.at(id).direct_get = false;
  const bool leaving_local = pages_.at(id).surface != S::Web;
  if (leaving_local) {
    auto& page = pages_.at(id);
    if (page.surface == S::NewTab) ArmCold(id, browser, frame, *url);
    if (clearing_ && clearing_->source.tab == id) DiscardBookmarkClear(false);
    AbandonImport(id);
    page.ForgetReturn();
    page.ForgetDeferred();
    page.surface = S::Web;
    page.url = *url;
    page.loading = true;
    // Keep the sender alive until its in-flight IPC acknowledgement returns.
    Post([self = CefRefPtr<BrowseWindow>(this), id] { self->Drop(-id); });
  }
  // For existing web documents the committed address stays in the strip
  // until OnAddressChange. A blocked load must not relabel the old document.
  HideSuggestions(false);
  find_.Close();
  if (leaving_local) ShowColdCover(ShownSlot());
  frame->LoadURL(*url);
  Refresh(true);
  return true;
}

void BrowseWindow::Follow(TabId id, Browser browser, const CefString& address, bool foreground) {
  auto url = HttpURL(address);
  if (!url || id != ShownSlot() || !Page(id, browser)) return;
  Post([self = CefRefPtr<BrowseWindow>(this), id, url = *url, foreground] {
    if (self->ShownSlot() == id && self->ledger_.Live(id)) self->Open(url, foreground, id);
  });
}

void BrowseWindow::Send(TabId slot, const std::string& json) {
  S page;
  if (slot == kStrip) page = S::Chrome;
  else if (slot == kPopup) page = S::Suggestions;
  else if (slot == kCard) page = S::DownloadCard;
  else if (slot == kMenu) page = S::MainMenu;
  else if (slot == kError) page = S::PageError;
  else if (slot == kConfirm) page = S::CloseConfirm;
  else if (slot < 0 && pages_.count(-slot) && pages_.at(-slot).surface == S::Downloads)
    page = S::Downloads;
  else if (slot < 0 && pages_.count(-slot) && pages_.at(-slot).surface == S::Import &&
           (json == R"({"type":"bookmarkImportChanged"})" ||
            json == R"({"type":"bookmarkImportInvalid"})"))
    page = S::Import;  // hints only, never relay profile data or a chooser path
  else return;  // a positive web view is never an event recipient
  const auto browser = Get(slot);
  const auto frame = browser ? browser->GetMainFrame() : nullptr;
  const auto url = Document(page, shared_->session->private_window());
  if (frame && frame->IsValid() && frame->IsMain() && frame->GetURL() == url)
    frame->ExecuteJavaScript(EventScript(json), url, 0);
}

void BrowseWindow::ApplyUiZoom(TabId slot, Browser browser) {
  // A positive slot is a web browser even before its first navigation.
  // Never apply site shortcuts to chrome or the interface setting to sites.
  if (slot > 0 || !Owns(slot, browser) || browser->IsPopup()) return;
  const auto host = browser->GetHost();
  const auto zoom = scale_.ZoomLevel();
  if (host && std::abs(host->GetZoomLevel() - zoom) > 0.001) host->SetZoomLevel(zoom);
}

void BrowseWindow::SyncSettings(TabId slot) {
  if (slot > 0 || !window_ || model_.stopping()) return;
  if (slot == kChat) { SyncChat(); return; }
  // Only this bounded preferences event reaches inactive local documents.
  // No web browser, even an empty one paired to a local tab, is a recipient.
  S page;
  if (slot == kStrip) page = S::Chrome;
  else if (slot == kPopup) page = S::Suggestions;
  else if (slot == kCard) page = S::DownloadCard;
  else if (slot == kMenu) page = S::MainMenu;
  else if (slot == kError) page = S::PageError;
  else if (slot == kConfirm) page = S::CloseConfirm;
  else if (pages_.count(-slot)) page = pages_.at(-slot).surface;
  else return;
  if (page == S::Web) return;
  const auto browser = Get(slot);
  const auto frame = browser ? browser->GetMainFrame() : nullptr;
  const auto url = Document(page, shared_->session->private_window());
  if (frame && frame->IsValid() && frame->IsMain() && frame->GetURL() == url) {
    ApplyUiZoom(slot, browser);
    frame->ExecuteJavaScript(EventScript(shared_->session->Settings(true)), url, 0);
    if (slot == kStrip) ChatState();
  }
}

void BrowseWindow::NotifyLibrary(LibraryChange change, TabId origin) {
  const auto& source = *shared_->session;
  for (auto* window : shared_->windows) {
    const auto& target = *window->shared_->session;
    if (!window->window_ || window->model_.stopping() ||
        !source.MayNotify(target, S::Chrome, change)) continue;
    if (change == LibraryChange::Bookmarks && window->clearing_ &&
        !target.PendingBookmarkClear(window->clearing_, Clock::now()))
      window->DiscardBookmarkClear(true);
    if (change == LibraryChange::Bookmarks && window->importing_ &&
        !target.ImportPending(*window->importing_)) {
      const auto id = window->importing_->source.tab;
      window->AbandonImport(id);
      window->Send(-id, R"({"type":"bookmarkImportInvalid"})");
    }
    // A removed suggestion must not survive via the popup's click grace.
    window->HideSuggestions(false);
    if (window->ready_) window->Send(kStrip, kLibraryChanged);
    for (auto& [id, page] : window->pages_) {
      // The initiating data page already refreshes on its IPC reply.
      if (window == this && origin == -id) continue;
      if (change == LibraryChange::History && page.surface == S::Session &&
          !target.DeferredAvailable(page) && page.ForgetDeferred()) {
        window->Publish();
        window->SyncSettings(-id);
      }
      if (source.MayNotify(target, page.surface, change)) page.library_dirty = true;
    }
    window->SyncLibrary(window->ActiveSlot());
  }
}

void BrowseWindow::SyncLibrary(TabId slot) {
  // Do not generalize Send() into a route for arbitrary data or authorize
  // hidden tabs to query. Multiple changes coalesce until activation.
  if (slot >= 0 || Overlay(slot) || slot != ActiveSlot() || !window_ || model_.stopping()) return;
  auto& page = pages_.at(-slot);
  if (!page.library_dirty || (page.surface != S::History && page.surface != S::Bookmarks &&
                              page.surface != S::NewTab)) return;
  const auto browser = Get(slot);
  const auto frame = browser ? browser->GetMainFrame() : nullptr;
  const auto url = Document(page.surface, shared_->session->private_window());
  if (!frame || !frame->IsValid() || !frame->IsMain() || frame->GetURL() != url) return;
  page.library_dirty = false;
  frame->ExecuteJavaScript(EventScript(kLibraryChanged), url, 0);
}

void BrowseWindow::Publish() {
  ReviewClose();
  if (publish_pending_ || !ready_ || model_.stopping()) return;
  // Coalesce the address, title and loading callbacks into one fresh event.
  publish_pending_ = Post([self = CefRefPtr<BrowseWindow>(this)] {
    self->publish_pending_ = false;
    if (self->ready_ && !self->model_.stopping())
      self->Send(kStrip, self->shared_->session->Snapshot(self->model_, self->pages_,
                 self->ledger_.CanCreate()));
  });
}

void BrowseWindow::Changed(bool settings) {
  for (auto* window : shared_->windows) {
    if (window->model_.stopping() || !window->window_) continue;
    if (settings) {
      window->DiscardReview();
      window->PaintBackdrop();
      const bool ru = shared_->session->locale() == "ru-RU";
      window->find_.SetLocale(ru);
      window->find_.SetAppearance(shared_->session->theme(), shared_->session->accent());
      if (window->ready_ && shared_->session->private_window())
        window->window_->SetTitle(ru ? "ROOTED Browser | Linux | Приватно" :
                                       "ROOTED Browser | Linux | Private");
      const UiScale next(shared_->session->ui_scale());
      if (next.percent() != window->scale_.percent()) {
        window->scale_ = next;
        window->find_.SetScale(next);
      }
      if (window->lane_ && !window->LayoutChrome()) {
        window->Fail("cannot arrange browser controls");
        continue;
      }
      for (const auto& entry : window->views_)
        if (entry.first <= 0) window->SyncSettings(entry.first);
      window->LayoutOverlays();
    }
    window->Publish();
  }
}

void BrowseWindow::RefreshError() {
  // Never attach controls from a navigation callback, or bind a delayed
  // callback to its old tab. Refresh re-reads current tab, owner and state.
  if (window_ && !model_.stopping())
    Post([self = CefRefPtr<BrowseWindow>(this)] { self->Refresh(false); });
}

void BrowseWindow::ErrorUnavailable() {
  // Keep the stock CEF surface when this optional local view is unavailable.
  error_disabled_ = true;
  error_ready_ = false;
  errors_.Dismiss();
  RefreshError();
}

bool BrowseWindow::RetryError(TabId id, int ticket) {
  if (!window_ || !window_->IsActive() || !ready_ || !error_ready_ || id != ActiveSlot() ||
      !Get(kError) || !views_.at(kError)->IsVisible() || menu_wanted_ || WithDownloads())
    return false;
  const auto browser = Get(id);
  if (!browser || browser->IsLoading() || !Page(id, browser)) return false;
  const auto url = errors_.Take(id, ticket);
  if (!url) return false;
  // New GET via the ordinary URL gate. Never Reload a previous document,
  // resubmit form data or give the card a network-capable browser.
  if (Navigate(*url)) return true;
  Refresh(false);
  return false;
}

void BrowseWindow::Refresh(bool focus) {
  if (!window_ || model_.stopping()) return;
  const auto selected = ActiveSlot();
  if (!error_disabled_ && errors_.Failed(selected) && !views_.count(kError)) {
    if (!Attach(kError, S::PageError, Document(S::PageError))) error_disabled_ = true;
  }
  if (error_ready_ && !error_disabled_ && Get(kError)) {
    const auto browser = Get(selected);
    const bool usable = browser && !browser->IsLoading() && Page(selected, browser);
    if (auto event = errors_.Select(usable ? selected : 0)) Send(kError, *event);
  }
  const auto active = ShownSlot();
  if (focus_error_ != selected || !errors_.Failed(selected)) focus_error_ = 0;
  if (active == kError && active != displayed_ && window_->IsActive() &&
      !menu_wanted_ && !WithDownloads() && views_.count(kStrip) &&
      (focus_error_ == selected || !views_.at(kStrip)->HasFocus()))
    focus = true;
  if (active == kError) focus_error_ = 0;
  const bool showing_import = active != displayed_ && active < 0 && pages_.count(-active) &&
                              pages_.at(-active).surface == S::Import;
  if (active != displayed_) {
    DiscardReview();
    if (clearing_ && active != -clearing_->source.tab) DiscardBookmarkClear(true);
    if (importing_ && active != -importing_->source.tab) AbandonImport(importing_->source.tab);
    if (displayed_ > 0) shared_->downloads->Leave(displayed_);
    ShowMenu(false);
    ShowDownloads(false);
    find_.Close();
    HideSuggestions(false);
    displayed_ = active;
    if (active < 0 && pages_.count(-active) && pages_.at(-active).surface == S::Downloads)
      Send(active, R"({"type":"download"})");
  }
  // Visibility may dispatch focus callbacks. Keep presentation after the
  // existing review/menu cleanup, but before layout and any request for focus.
  const bool cover = ShowColdCover(active);
  const bool shown = PresentBrowseSlot(
      views_, active, ledger_.Live(model_.active()) && !!Get(active),
      [](TabId slot) { return !Overlay(slot) && slot != kStrip && slot != kChat && slot != kWelcome; });
  window_->Layout();
  if (showing_import) Send(active, R"({"type":"bookmarkImportChanged"})");
  SyncLibrary(active);
  if (restore_seed_) ShowRestore();
  if (focus && shown && !restore_seed_ && !close_gate_.pending() && ShownSlot() == active && Get(active)) {
    if (cover) views_.at(kStrip)->RequestFocus();
    else views_.at(active)->RequestFocus();
  }
  Publish();
}

void BrowseWindow::Location() {
  focus_error_ = 0;
  if (!ready_ || !Get(kStrip)) return;
  ShowMenu(false);
  ShowDownloads(false);
  views_.at(kStrip)->RequestFocus();
  Send(kStrip, R"({"type":"focusOmnibox"})");
}

void BrowseWindow::CloseSoleWindow(TabId id) {
  // A deferred "close immediately" must never target a newer tab, apply
  // a stale preference, or skip a transfer that started during the post.
  if (!window_ || !ready_ || close_gate_.pending() || !model_.CanChangeOrder() ||
      model_.active() != id || !ledger_.Live(id) ||
      shared_->session->last_tab_close() != LastTab::CloseWindow) return;
  auto now = ClosingContents();
  now.FromTab(LastTab::CloseWindow);
  if (LastDecision(id, now) == LastAction::Refuse) return;
  const auto action = close_gate_.Request(std::move(now));
  if (action == CloseGate::Action::Allow) window_->Close();  // also runs CanClose
  else if (action == CloseGate::Action::Show) ScheduleConfirm();
}

bool BrowseWindow::TabCommand(const CefString& raw, Dict d, TabDispatch source) {
  if (!d) return false;
  const auto closing = d->GetString("cmd") == "closeTab" ? d->GetInt("id") : 0;
  // Ctrl+W/Ctrl+F4, strip button/middle click and the tab menu all enter
  // here. Bulk operations, a site's window.close() and --tabs never select
  // the window-closing policy.
  if (closing && shared_->downloads->KeepSourceOnClose(closing, model_.tabs().size())) {
    if (!ready_ || close_gate_.pending() || !ledger_.Live(closing)) return false;
    // Do not let DispatchTab retire the source (or add it to closed_).
    // A bulk close still processes the unrelated tabs in its snapshot.
    Send(kStrip, R"({"type":"keepDownload"})");
    return true;
  }
  if (closing && model_.tabs().size() == 1) {
    if (source != TabDispatch::Direct || !ready_ || close_gate_.pending() ||
        !model_.CanChangeOrder() || model_.active() != closing || !ledger_.Live(closing))
      return false;
    auto now = ClosingContents();
    now.FromTab(shared_->session->last_tab_close());
    switch (LastDecision(closing, now)) {
      case LastAction::Refuse: return false;
      case LastAction::WaitForTransfer:
        Send(kStrip, R"({"type":"keepDownload"})");
        return true;  // keep the actual source, not a blank replacement
      case LastAction::Ask:
        if (close_gate_.Request(std::move(now)) != CloseGate::Action::Show) return false;
        ScheduleConfirm();
        return true;
      case LastAction::Close:
        return Post([self = CefRefPtr<BrowseWindow>(this), closing] {
          self->CloseSoleWindow(closing);
        });
      case LastAction::Replace: break;  // reserve a new tab before retiring the old
    }
  }
  auto reply = DispatchTab(model_, raw, ledger_.CanCreate());
  if (!reply) return false;
  if (reply->ready) {
    ready_ = true;
    shared_->lifetime->Ready(window_id_);
    ChatState();
    Send(kStrip, "{\"type\":\"downloadSummary\",\"active\":" +
                 std::to_string(shared_->downloads->Active()) + "}");
    if (shared_->session->private_window())
      window_->SetTitle(shared_->session->locale() == "ru-RU" ?
          "ROOTED Browser | Linux | Приватно" : "ROOTED Browser | Linux | Private");
    else
      window_->SetTitle("ROOTED Browser | Linux");
  }
  std::string saved;
  if (closing && pages_.count(closing)) {
    const auto& tab = pages_.at(closing);
    if (tab.surface != S::Session && tab.surface != S::Import)
      saved = tab.surface == S::Web ? tab.url : Document(tab.surface);
  }
  const bool ok = Apply(reply->effects);
  if (ok && !saved.empty()) {
    if (closed_.size() == 20) closed_.erase(closed_.begin());
    closed_.push_back(saved);
  }
  if (source == TabDispatch::Direct) {
    Refresh(ok && reply->focus);
    if (ok && reply->focus && d->GetString("cmd") == "activateTab")
      LoadSaved(d->GetInt("id"), SavedGesture::Click);
  }
  return ok;
}

bool BrowseWindow::CloseTab(TabId id, TabDispatch source) {
  if (!id) return false;
  const std::string raw = R"({"cmd":"closeTab","id":)" + std::to_string(id) + "}";
  return TabCommand(raw, BrowseCommand(S::Chrome, raw), source);
}

bool BrowseWindow::ToggleAudio(TabId id) {
  const auto browser = Get(id);
  auto* tab = Page(id, browser);
  if (!tab) return false;
  tab->muted = !browser->GetHost()->IsAudioMuted();
  browser->GetHost()->SetAudioMuted(tab->muted);
  Publish();
  return true;
}

void BrowseWindow::RunTabAction(const TabSelection& selection, TabAction action) {
  if (restore_seed_ || close_gate_.pending()) return;
  if (!window_ || !ready_ || !selection.Matches(model_)) return;
  const auto id = selection.target;
  const auto it = pages_.find(id);
  if (it == pages_.end()) return;
  const auto& page = it->second;
  const bool web = page.surface == S::Web;
  const auto browser = Get(web ? id : -id);
  if (!browser) return;
  switch (action) {
    case TabAction::NewRight:
      Open("", true, 0, id);
      break;
    case TabAction::Duplicate: {
      if (page.surface == S::Session || page.surface == S::Import) break;
      // New navigation to the same address, not a copy of page form data,
      // the POST body, browser history, or a renderer's JS state.
      const std::string url = web ? page.url : Document(page.surface);
      if (!web || HttpURL(url)) Open(url, true, 0, id);
      break;
    }
    case TabAction::Reload:
      if (errors_.Failed(id) && !error_disabled_) RetryError(id, errors_.TicketFor(id));
      else browser->Reload();
      break;
    case TabAction::Mute: ToggleAudio(id); break;
    case TabAction::Close: CloseTab(id); break;
    case TabAction::CloseOthers:
    case TabAction::CloseRight: {
      const auto closing = selection.ToClose(action);
      const bool others = action == TabAction::CloseOthers;
      if (others) model_.Activate(id);
      const auto before = model_.active();
      for (const auto tab : closing) {
        if (!CloseTab(tab, TabDispatch::Bulk)) break;
      }
      Refresh(others || before != model_.active());
      break;
    }
    case TabAction::Reopen: Action(Key::ReopenTab); break;
  }
}

bool BrowseWindow::Shortcut(TabId slot, Browser browser, const CefKeyEvent& event) {
  if (restore_seed_) {
    if (!Owns(slot, browser)) return true;
    const auto key = BrowseShortcut(event);
    if (event.type == KEYEVENT_RAWKEYDOWN && event.windows_key_code == 0x1b) {
      DecideRestore(false);
      return true;
    }
    if (key == Key::CloseWindow || key == Key::CloseTab) {
      Post([self = CefRefPtr<BrowseWindow>(this)] {
        if (self->window_ && self->restore_seed_) self->window_->Close();
      });
      return true;
    }
    return slot != kSession || key != Key::Pass;
  }
  if (slot == kSession) return true;
  if (slot == kWelcome) {
    if (!Owns(slot, browser) || !shared_->session->pending_welcome()) return true;
    const auto action = BrowseShortcut(event);
    if ((event.type == KEYEVENT_RAWKEYDOWN && event.windows_key_code == 0x1b) ||
        action == Key::CloseTab || action == Key::CloseWindow) {
      if (window_->IsActive()) {
        shared_->session->CancelWelcome();
        Post([self = CefRefPtr<BrowseWindow>(this)] { self->FinishWelcome(); });
      }
      return true;
    }
    return action != Key::Pass;
  }
  if (close_gate_.pending()) {
    if (!Owns(slot, browser)) return true;
    if (event.type == KEYEVENT_RAWKEYDOWN && event.windows_key_code == 0x1b) {
      CancelConfirm();
      return true;
    }
    // Only the trusted card receives Tab/Enter/Space. Ctrl+Shift+W and
    // other application accelerators cannot accept or bypass the question.
    return slot != kConfirm || BrowseShortcut(event) != Key::Pass;
  }
  if (slot == kConfirm) return true;
  if (slot == kChat) {
    if (!chat_.open() || !chat_ready_ || !Owns(slot, browser)) return true;
    // Leave text editing, IME, Enter, Escape and arrows in this document.
    // Never redirect a chat keystroke to an action on the underlying page.
    const auto action = BrowseShortcut(event, ChatEnabled());
    if (action == Key::Chat || action == Key::CloseWindow || action == Key::Location ||
        action == Key::NewWindow || action == Key::NewPrivateWindow) {
      Action(action, event.windows_key_code);
      return true;
    }
    return action == Key::Consume;
  }
  if (!ready_ || !Owns(slot, browser) ||
      (slot != kStrip && slot != ShownSlot() && !(slot == kCard && WithDownloads()) &&
       !(slot == kMenu && WithMenu()))) return false;
  if (event.type == KEYEVENT_RAWKEYDOWN && event.windows_key_code == 0x1b &&
      !(event.modifiers & (EVENTFLAG_SHIFT_DOWN | EVENTFLAG_CONTROL_DOWN | EVENTFLAG_ALT_DOWN |
                           EVENTFLAG_ALTGR_DOWN | EVENTFLAG_COMMAND_DOWN))) {
    if (menu_wanted_) return ShowMenu(false, true);
    if (WithDownloads()) {
      ShowDownloads(false);
      Refresh(true);
      return true;
    }
    if (window_->IsFullscreen()) {
      window_->SetFullscreen(false);
      return true;
    }
    if (browser->GetHost()->IsFullscreen()) {
      browser->GetHost()->ExitFullscreen(false);
      return true;
    }
    if (find_.visible()) {
      find_.Close();
      return true;
    }
    // Chromium's native <dialog> cancel event must reach the shared
    // History and Settings confirmations, not be swallowed as StopLoad.
    if ((clearing_ && slot == -clearing_->source.tab) ||
        (slot < 0 && !Overlay(slot) && pages_.count(-slot) && pages_.at(-slot).surface == S::History))
      return false;
    // The system chooser owns its Escape. On the review page let the
    // trusted controller discard a preview rather than stop an idle view.
    if (importing_ && slot == -importing_->source.tab) return false;
  }
  if (slot == kStrip && event.type == KEYEVENT_RAWKEYDOWN) focus_error_ = 0;
  auto key = BrowseShortcut(event, ChatEnabled());
  // The trusted strip's Escape belongs to the omnibox before any page stop.
  // Its explicit Stop command still follows the normal CEF cancellation path.
  if (key == Key::Pass || (key == Key::Stop && slot == kStrip)) return false;
  if (menu_wanted_ && key != Key::MainMenu && key != Key::Consume) DismissMenuFor(key);
  if (key == Key::NextTab || key == Key::PreviousTab)
    return Cycle(slot == kStrip ? 0 : model_.active(), event);
  Action(key, event.windows_key_code);
  return true;
}

bool BrowseWindow::Cycle(TabId source, const CefKeyEvent& event) {
  if (!window_ || model_.stopping() || restore_seed_ || close_gate_.pending()) return false;
  const auto result = CycleShortcut(model_, ledger_, source, ready_, true, event);
  if (result == TabCycle::Switched) {
    // A cold failed tab temporarily lends focus to the strip while the
    // error document acknowledges its fresh ticket. Restore it on receipt.
    focus_error_ = errors_.Failed(ActiveSlot()) ? ActiveSlot() : 0;
    Refresh(true);  // retires native Find and focuses the selected content
    LoadSaved(model_.active(), SavedGesture::Shortcut);
  }
  return result != TabCycle::Pass;
}

bool BrowseWindow::OpenWindow(bool isolated, TabId source, std::string target) {
  if (!window_ || model_.stopping() || restore_seed_ || close_gate_.pending()) return false;
  // A link is copied, never opened through its originating browser or frame.
  // HTTP(S) only; no opener, referrer, private data, router or profile transfer.
  if (!target.empty() && (!isolated || source <= 0 || source != ShownSlot() ||
                          HttpURL(target) != target)) return false;
  isolated = isolated || shared_->session->private_window();
  return Post([self = CefRefPtr<BrowseWindow>(this), isolated, source, target = std::move(target)]() mutable {
    if (!self->window_ || self->model_.stopping() || self->restore_seed_ || self->close_gate_.pending() ||
        (source && (source != self->ShownSlot() || !self->ledger_.Live(source) ||
                    !self->window_->IsActive()))) return;
    auto next = isolated ? self->shared_->NewPrivate() : self->shared_;
    if (!next || !CefWindow::CreateTopLevelWindow(
                     new BrowseWindow(next, {}, ChatMode::Off, std::move(target)))) {
      self->Send(kStrip, R"({"type":"windowFailed"})");
      std::cerr << "Could not create a separate ROOTED window\n";
    }
  });
}

bool BrowseWindow::Action(Key key, int code) {
  if (!window_ || model_.stopping() || restore_seed_ || close_gate_.pending()) return false;
  const auto id = model_.active();
  const auto slot = ActiveSlot();
  auto browser = Get(slot);
  switch (key) {
    case Key::MainMenu: return ShowMenu(!menu_wanted_, true);
    case Key::Chat: return ToggleChat();
    case Key::Find:
      if (!slot || !browser) return false;
      HideSuggestions(false);
      find_.Open(Get(ShownSlot()));
      return true;
    case Key::Fullscreen:
      HideSuggestions(false);
      window_->SetFullscreen(!window_->IsFullscreen());
      return true;
    case Key::Home: return GoHome(id);
    case Key::Location: Location(); return true;
    case Key::NewTab: return Open("");
    case Key::NewWindow: return OpenWindow(false);
    case Key::NewPrivateWindow: return OpenWindow(true);
    case Key::CloseWindow:
      return Post([self = CefRefPtr<BrowseWindow>(this)] {
        if (self->window_) self->window_->Close();
      });
    case Key::CloseTab: return CloseTab(id);
    case Key::ReopenTab: {
      if (closed_.empty()) return false;
      const auto target = closed_.back();
      if (!Open(target)) return false;
      closed_.pop_back();
      return true;
    }
    case Key::SelectTab: {
      const auto& tabs = model_.tabs();
      if (tabs.empty()) return false;
      const size_t index = code == '9' ? tabs.size() - 1 : static_cast<size_t>(code - '1');
      if (index >= tabs.size() || !ledger_.Live(tabs[index].id)) return false;
      model_.Activate(tabs[index].id);
      Refresh(true);
      LoadSaved(model_.active(), SavedGesture::Shortcut);
      return true;
    }
    case Key::ToggleBar:
      shared_->session->ToggleBar();
      Changed(true);
      return true;
    case Key::Design:
    case Key::Settings:
    case Key::Downloads: {
      const auto target = key == Key::Design ? S::Design :
                          key == Key::Settings ? S::Settings : S::Downloads;
      ShowDownloads(false);
      for (const auto& tab : model_.tabs()) {
        if (pages_.count(tab.id) && pages_.at(tab.id).surface == target && ledger_.Live(tab.id)) {
          model_.Activate(tab.id);
          Refresh(true);
          return true;
        }
      }
      return Open(Document(target));
    }
    case Key::History: return Open(Document(S::History));
    case Key::Bookmarks: return Open(Document(S::Bookmarks));
    case Key::Bookmark: {
      if (slot <= 0) return false;
      const auto& page = pages_.at(slot);
      auto request = CefDictionaryValue::Create();
      request->SetString("cmd", "bookmarkToggle");
      request->SetString("url", page.url);
      request->SetString("title", page.title);
      bool changed;
      const auto result = shared_->session->Query(request, changed);
      if (result && changed) {
        NotifyLibrary(LibraryChange::Bookmarks);
        Changed();
      }
      return result.has_value();
    }
    default: break;
  }
  if (!browser || !slot) return false;
  switch (key) {
    case Key::Back:
      if (id && slot == -id && window_->IsActive() && ledger_.Live(id)) {
        const auto url = pages_.at(id).TakeReturn();
        if (url && Navigate(*url)) return true;
        Publish();
        return false;
      }
      if (slot <= 0 || model_.Replacing(id) || !browser->CanGoBack()) return false;
      pages_.at(id).direct_get = false;
      errors_.LeaveFailure(slot);
      browser->GoBack();
      break;
    case Key::Forward:
      if (slot <= 0 || model_.Replacing(id) || !browser->CanGoForward()) return false;
      pages_.at(id).direct_get = false;
      errors_.LeaveFailure(slot);
      browser->GoForward();
      break;
    case Key::Reload:
      if (model_.Replacing(id)) return false;
      if (slot > 0) pages_.at(id).direct_get = false;
      if (errors_.Failed(slot) && !error_disabled_) return RetryError(slot, errors_.TicketFor(slot));
      browser->Reload();
      break;
    case Key::Stop:
      // Stop is cancellation, not a network error or a Retry receipt.
      CancelCold(id);
      if (Owns(slot, browser)) browser->StopLoad();
      break;
    case Key::ZoomIn:
    case Key::ZoomOut:
    case Key::ZoomReset: {
      if (slot <= 0) return false;
      auto host = browser->GetHost();
      const double zoom = key == Key::ZoomReset ? 0.0 :
          std::clamp(host->GetZoomLevel() + (key == Key::ZoomIn ? 0.5 : -0.5), -5.0, 5.0);
      host->SetZoomLevel(zoom);
      const int percent = static_cast<int>(std::lround(std::pow(1.2, zoom) * 100));
      Send(kStrip, "{\"type\":\"zoom\",\"percent\":" + std::to_string(percent) + "}");
      break;
    }
    default: return false;
  }
  Refresh(true);
  return true;
}

void BrowseWindow::DismissMenuFor(Key action) {
  ShowMenu(false);
  // New windows are posted asynchronously. Give the opener's visible page
  // keyboard focus now, not the hidden menu, while the opener is still active.
  // Never refocus a window from a delayed child-close callback.
  if (action == Key::NewWindow || action == Key::NewPrivateWindow) Refresh(true);
}

bool BrowseWindow::ShowMenu(bool visible, bool return_focus) {
  if (visible) DiscardReview();
  if (!visible) {
    if (!menu_wanted_) return true;
    menu_wanted_ = false;
    if (menu_ && menu_->IsValid()) menu_->SetVisible(false);
    if (ready_ && Get(kStrip)) {
      if (return_focus) views_.at(kStrip)->RequestFocus();
      Send(kStrip, return_focus ? R"({"type":"menuState","show":false,"focus":true})"
                                : R"({"type":"menuState","show":false})");
    }
    return true;
  }
  if (!ready_ || !window_ || model_.stopping() || close_gate_.pending() ||
      !window_->IsActive()) return false;
  HideSuggestions(false);
  ShowDownloads(false);
  find_.Close();
  if (!menu_ && !Attach(kMenu, S::MainMenu, Document(S::MainMenu))) return false;
  if (!menu_ || !menu_->IsValid()) return false;
  if (!PositionMenu()) {
    ShowMenu(false);
    return false;
  }
  menu_wanted_ = true;
  Send(kStrip, R"({"type":"menuState","show":true})");
  menu_->SetVisible(menu_ready_);
  // The button may be pressed again or the window may lose focus before
  // popupReady. A late ready event must never reopen a dismissed panel.
  if (!menu_ready_) return true;
  if (!Get(kMenu)) {
    ShowMenu(false);
    return false;
  }
  const bool room = ledger_.CanCreate() && model_.tabs().size() < kTabLimit;
  bool downloads_open = false, settings_open = false, design_open = false;
  for (const auto& tab : model_.tabs()) {
    if (!pages_.count(tab.id) || !ledger_.Live(tab.id)) continue;
    if (pages_.at(tab.id).surface == S::Downloads) downloads_open = true;
    if (pages_.at(tab.id).surface == S::Design) design_open = true;
    if (pages_.at(tab.id).surface == S::Settings) settings_open = true;
  }
  auto event = CefDictionaryValue::Create();
  event->SetString("type", "panelMotion");
  event->SetBool("show", true);
  event->SetBool("canCreate", room);
  event->SetBool("downloadsOpen", downloads_open);
  event->SetBool("settingsOpen", settings_open);
  event->SetBool("designOpen", design_open);
  event->SetBool("privateWindow", shared_->session->private_window());
  views_.at(kMenu)->RequestFocus();
  Send(kMenu, Json(event));
  return true;
}

bool BrowseWindow::LayoutChrome() {
  const auto it = views_.find(kStrip);
  if (!window_ || !lane_ || !strip_ || it == views_.end()) return false;
  const auto dock = shared_->session->chrome_dock();
  const bool side = VerticalDock(dock);
  const auto chrome = it->second;
  const int width = side ? scale_.SideStripWidth(window_->GetClientAreaBoundsInScreen().width) : 0;
  const int height = scale_.StripHeight(shared_->session->show_bar());
  const bool placement_changed = laid_out_dock_ != dock;
  if (!placement_changed && strip_->width == width && strip_->height == height) return true;
  if (placement_changed) {
    // Never detach or recreate a live BrowserView: tabs keep renderer,
    // input, back/forward history and network state while chrome moves.
    CefBoxLayoutSettings settings;
    settings.horizontal = side;
    settings.cross_axis_alignment = CEF_AXIS_ALIGNMENT_STRETCH;
    const auto layout = window_->SetToBoxLayout(settings);
    if (!layout) return false;
    window_->ReorderChildView(chrome, TrailingDock(dock) ? -1 : 0);
    layout->SetFlexForView(chrome, 0);
    layout->SetFlexForView(lane_, 1);
    laid_out_dock_ = dock;
    HideSuggestions(false);
    ShowMenu(false);
    ShowDownloads(false);
  }
  strip_->width = width;
  strip_->height = height;
  chrome->InvalidateLayout();
  window_->Layout();
  return true;
}

void BrowseWindow::ScheduleSideStripResize() {
  // The delegate may be inside the box layout. Resize the existing child on
  // the next UI tick, using current bounds rather than the old resize event.
  if (!window_ || !strip_ || !lane_ || model_.stopping() || side_resize_posted_ ||
      !laid_out_dock_ || !VerticalDock(*laid_out_dock_) ||
      strip_->width == scale_.SideStripWidth(window_->GetClientAreaBoundsInScreen().width)) return;
  side_resize_posted_ = Post([self = CefRefPtr<BrowseWindow>(this)] {
    self->side_resize_posted_ = false;
    if (self->window_ && !self->model_.stopping() && !self->LayoutChrome())
      self->Fail("cannot resize browser controls");
  });
}

CefRect BrowseWindow::ChromeBounds() const {
  const auto view = views_.find(kStrip);
  return view == views_.end() ? CefRect{} : view->second->GetBounds();
}

void BrowseWindow::LayoutOverlays() {
  if (cold_overlay_ && ColdMaskVisible()) ShowColdCover(ShownSlot());
  LayoutChat();
  if (restore_seed_ && restore_bar_ && restore_bar_->IsValid() && restore_bar_->IsVisible() &&
      !PositionRestore()) DecideRestore(false);
  if (close_gate_.visible() && !PositionConfirm()) {
    close_gate_.Cancel();
    ScheduleConfirm();
  }
  if (menu_wanted_ && !PositionMenu()) ShowMenu(false);
  if (card_wanted_ && !PositionDownloads()) ShowDownloads(false);
  if (suggestions_ && !PositionSuggestions()) {
    HideSuggestions(false);
    Send(kStrip, R"({"type":"omniboxDismiss"})");
  }
}

bool BrowseWindow::PositionMenu() {
  if (!window_ || !menu_ || !menu_->IsValid()) return false;
  const auto area = window_->GetClientAreaBoundsInScreen();
  const auto dock = shared_->session->chrome_dock();
  const auto bounds = dock == ChromeDock::Top ? scale_.Menu(area.width, area.height) :
      scale_.DockPopup(dock, ChromeBounds(), area.width, area.height, 322, 422);
  if (bounds.IsEmpty()) return false;
  menu_->SetBounds(bounds);
  return true;
}

bool BrowseWindow::ShowDownloads(bool visible) {
  if (visible) DiscardReview();
  if (visible && close_gate_.pending()) return false;
  if (!visible) {
    card_wanted_ = false;
    if (WithDownloads()) card_->SetVisible(false);
    return true;
  }
  if (!ready_ || !window_ || model_.stopping()) return false;
  HideSuggestions(false);
  ShowMenu(false);
  if (!card_ && !Attach(kCard, S::DownloadCard, Document(S::DownloadCard))) return false;
  if (!card_ || !card_->IsValid()) return false;
  if (!PositionDownloads()) {
    ShowDownloads(false);
    return false;
  }
  card_wanted_ = true;
  card_->SetVisible(card_ready_);
  return true;
}

bool BrowseWindow::PositionDownloads() {
  if (!window_ || !card_ || !card_->IsValid()) return false;
  const auto area = window_->GetClientAreaBoundsInScreen();
  const auto dock = shared_->session->chrome_dock();
  const auto bounds = dock == ChromeDock::Top
      ? scale_.Downloads(area.width, area.height, shared_->session->show_bar())
      : scale_.DockPopup(dock, ChromeBounds(), area.width, area.height, 406, 450);
  if (bounds.IsEmpty()) return false;
  card_->SetBounds(bounds);
  return true;
}

void BrowseWindow::HideSuggestions(bool grace) {
  if (suggestions_ && grace) {
    dismissed_ = suggestions_;
    dismissed_at_ = Clock::now();
  } else if (!grace) {
    dismissed_ = nullptr;
    suggestion_owner_ = 0;
  }
  if (!suggestions_) return;
  suggestions_ = nullptr;
  popup_height_ = 0;
  if (popup_ && popup_->IsValid()) popup_->SetVisible(false);
  if (popup_ready_) Send(kPopup, R"({"type":"omniboxHidden"})");
}

bool BrowseWindow::PositionSuggestions() {
  if (!suggestions_ || !window_ || !popup_ || !popup_->IsValid()) return false;
  const auto size = window_->GetClientAreaBoundsInScreen();
  const auto number = [&](const char* name) {
    return suggestions_->GetType(name) == VTYPE_INT ? suggestions_->GetInt(name)
                                                     : suggestions_->GetDouble(name);
  };
  const auto count = static_cast<int>(suggestions_->GetList("rows")->GetSize());
  const auto bounds = scale_.DockSuggestions(
      shared_->session->chrome_dock(), ChromeBounds(), size.width, size.height,
      number("x"), number("top"), number("bottom"), number("width"), count, popup_height_);
  if (bounds.IsEmpty()) return false;
  popup_->SetBounds(bounds);
  return true;
}

std::optional<std::string> BrowseWindow::Suggestions(Dict d) {
  const auto cmd = d->GetString("cmd");
  if (cmd == "omniboxHide") {
    HideSuggestions(!d->GetBool("immediate"));
    return "{}";
  }
  if (cmd == "omniboxReady") {
    popup_ready_ = true;
    LayoutOverlays();
    if (suggestions_) {
      Send(kPopup, Json(suggestions_->Copy(false)));
      popup_->SetVisible(true);
    }
    return "{}";
  }
  if (cmd == "omniboxPresent") {
    if (menu_wanted_) return R"({"shown":false})";
    ShowDownloads(false);
    if (!ready_ || !Get(kStrip) || !views_.at(kStrip)->HasFocus() || !window_->IsActive() ||
        !popup_ || !popup_->IsValid() || !model_.active()) return R"({"shown":false})";
    if (!suggestions_ || suggestions_->GetInt("model") != d->GetInt("model")) popup_height_ = 0;
    dismissed_ = nullptr;
    suggestion_owner_ = model_.active();
    suggestions_ = d->Copy(false);
    suggestions_->SetString("type", "omniboxModel");
    if (!PositionSuggestions()) {
      HideSuggestions(false);
      return R"({"shown":false})";
    }
    if (popup_ready_) {
      Send(kPopup, Json(suggestions_->Copy(false)));
      popup_->SetVisible(true);
    }
    return R"({"shown":true})";
  }
  const int wanted = d->GetInt("model");
  const bool live = suggestions_ && wanted == suggestions_->GetInt("model");
  if (cmd == "omniboxMeasure") {
    if (live) {
      popup_height_ = std::clamp(d->GetInt("height"), 1, 392);
      LayoutOverlays();
    }
    return "{}";
  }
  // Like Windows, a pointer press may land just after blur. Only the same
  // tab, model and a valid index can use this single-consumption grace slot.
  const bool grace = cmd == "omniboxChoose" && !live && dismissed_ &&
                     dismissed_->GetInt("model") == wanted &&
                     Clock::now() - dismissed_at_ <= std::chrono::milliseconds(700);
  auto model = live ? suggestions_ : (grace ? dismissed_ : nullptr);
  if (!model || !window_->IsActive() || suggestion_owner_ != model_.active() ||
      static_cast<size_t>(d->GetInt("index")) >= model->GetList("rows")->GetSize())
    return std::nullopt;
  if (grace) dismissed_ = nullptr;
  auto event = CefDictionaryValue::Create();
  event->SetString("type", cmd);
  event->SetInt("model", wanted);
  event->SetInt("index", d->GetInt("index"));
  event->SetBool("newTab", d->GetBool("newTab"));
  Send(kStrip, Json(event));
  return "{}";
}

std::optional<std::string> BrowseWindow::Query(TabId slot, S page, Browser browser, Frame frame,
                                               bool persistent, const CefString& raw) {
  if (!CefCurrentlyOn(TID_UI) || !window_ || model_.stopping() || !browser || !frame ||
      !frame->IsValid() || !frame->GetBrowser() || !frame->GetBrowser()->IsSame(browser))
    return std::nullopt;
  auto main = browser->GetMainFrame();
  const bool current = main && main->IsValid() && frame->IsMain() &&
                       frame->GetIdentifier() == main->GetIdentifier() && frame->GetURL() == main->GetURL();
  if (!CanQuery(page, Owns(slot, browser), current, persistent, frame->GetURL(), raw.length(),
                shared_->session->private_window(), shared_->session->local_profile()))
    return std::nullopt;
  if (slot == kWelcome || page == S::Welcome) {
    if (slot != kWelcome || page != S::Welcome) return std::nullopt;
    auto response = shared_->session->WelcomeQuery(raw, window_->IsActive());
    if (response && !shared_->session->pending_welcome()) {
      // Return the IPC acknowledgement before tearing down its sender.
      Post([self = CefRefPtr<BrowseWindow>(this)] { self->FinishWelcome(); });
    }
    return response;
  }
  const auto request = BrowseCommand(page, raw, shared_->session->local_profile() &&
                                                !shared_->session->private_window(),
                                      slot == kStrip && ChatEnabled());
  if (!request) return std::nullopt;
  const auto cmd = request->GetString("cmd").ToString();
  if (page == S::Session) return SessionCommand(slot, request);
  if (restore_seed_ && cmd != "ready" && cmd != "settingsData" && cmd != "designGet" &&
      cmd != "newtabData" && cmd != "omniboxReady" && cmd != "omniboxSources" &&
      cmd != "omniboxHide" && cmd != "sidebarState") return std::nullopt;
  if (slot == kConfirm && page == S::CloseConfirm) return ConfirmCommand(request);
  if (close_gate_.pending() && cmd != "ready" && cmd != "settingsData" &&
      cmd != "designGet" && cmd != "popupReady" && cmd != "omniboxReady" &&
      cmd != "omniboxHide" && cmd != "historyList" && cmd != "bookmarksList" &&
      cmd != "downloadsList" && cmd != "newtabData" && cmd != "sidebarState" &&
      cmd != "errorPresented") return std::nullopt;
  if (slot == kError && page == S::PageError) {
    if (cmd == "designGet" || cmd == "settingsData") {
      bool unchanged;
      return shared_->session->Query(request, unchanged);
    }
    if (!ready_ || !error_ready_ || error_disabled_) return std::nullopt;
    const auto active = ActiveSlot();
    const int ticket = request->GetInt("ticket");
    if (cmd == "errorPresented" && errors_.Acknowledge(active, ticket)) {
      Refresh(false);
      return "{}";
    }
    if (cmd == "errorRetry" && RetryError(active, ticket)) return "{}";
    return std::nullopt;
  }
  if (slot != kStrip && !Overlay(slot) && slot != ActiveSlot()) {
    // A tab can go into the background while its first read or an update
    // is in flight. Refuse it now; retry only after the tab is selected.
    if (slot < 0 && (cmd == "historyList" || cmd == "bookmarksList" || cmd == "newtabData")) {
      auto it = pages_.find(-slot);
      if (it != pages_.end() && it->second.surface == page) it->second.library_dirty = true;
    }
    return std::nullopt;
  }
  if ((cmd == "tabDockSet" || cmd == "designRecipeApply") &&
      (!ready_ || !window_->IsActive() || slot != ShownSlot()))
    return std::nullopt;
  if (slot == kStrip && page == S::Chrome && cmd == "shieldsBadge") {
    if (ActiveSlot() <= 0 || !pages_.count(model_.active()) ||
        pages_.at(model_.active()).url != request->GetString("url").ToString()) return std::nullopt;
    return shared_->session->shields()->Badge(pages_.at(model_.active()).url);
  }
  if (slot == kStrip && page == S::Chrome && cmd == "shieldsToggle") {
    if (!ready_ || !window_->IsActive() || !Open(Document(S::Shields))) return std::nullopt;
    return "{}";
  }
  if (page == S::Shields && cmd.rfind("shields", 0) == 0) {
    if (slot >= 0 || !pages_.count(-slot) || pages_.at(-slot).surface != S::Shields)
      return std::nullopt;
    const auto shields = shared_->session->shields();
    const auto& host = pages_.at(-slot).shields_host;
    const auto site = host.empty() ? std::string() : "https://" + host;
    if (cmd != "shieldsState") {
      if (!ready_ || !window_->IsActive() || slot != ShownSlot()) return std::nullopt;
      const auto requested = request->GetString("url").ToString();
      if (cmd == "shieldsResetSite") {
        // May remove an existing exception listed in the panel. Never use
        // this URL for navigation, or to create a new site override.
        if (requested.rfind("https://", 0) || !shields->ResetSite(requested.substr(8)))
          return std::nullopt;
      } else if (cmd == "shieldsResetCounters") {
        shields->ResetCounters();
      } else if (cmd == "shieldsSet") {
        const bool per_site = request->GetString("scope") == "site";
        if (requested != site || (per_site && host.empty()) ||
            !shields->Set(per_site ? host : "", request->GetString("key"), request->GetBool("value")))
          return std::nullopt;
      } else return std::nullopt;
      for (auto* window : shared_->windows) window->Send(kStrip, R"({"type":"shieldsChanged"})");
    }
    return shields->Panel(site);
  }
  if (page == S::Settings && cmd.rfind("bookmarksClear", 0) == 0) {
    if (slot >= 0 || Overlay(slot)) return std::nullopt;
    return ClearCommand({-slot, frame->GetIdentifier().ToString()}, request);
  }
  if (page == S::Import && cmd.rfind("import", 0) == 0) {
    if (slot >= 0 || Overlay(slot)) return std::nullopt;
    return ImportCommand({-slot, frame->GetIdentifier().ToString()}, request);
  }
  if (slot == kMenu && page == S::MainMenu) {
    if (cmd == "popupReady") {
      if (!menu_ready_) {
        menu_ready_ = true;
        if (menu_wanted_ && !ShowMenu(true)) ShowMenu(false);
      }
      return "{}";
    }
    if (cmd == "menuClose") {
      ShowMenu(false, true);
      return "{}";
    }
    if (const auto key = MenuShortcut(request)) {
      if (!ready_ || !WithMenu() || !window_->IsActive()) return std::nullopt;
      DismissMenuFor(*key);  // consume the open panel before dispatch
      if (!Action(*key)) {
        Refresh(true);
        return std::nullopt;
      }
      return "{}";
    }
    // Only the same read-only locale/design data as the other local UIs.
    if (cmd != "designGet" && cmd != "settingsData") return std::nullopt;
  }
  if (cmd == "popupReady" && page == S::DownloadCard) {
    card_ready_ = true;
    if (card_wanted_) ShowDownloads(true);
    return "{}";
  }
  if (cmd == "downloadsClose" && page == S::DownloadCard) {
    ShowDownloads(false);
    return "{}";
  }
  if ((page == S::Downloads || page == S::DownloadCard) && cmd.rfind("download", 0) == 0) {
    if (page == S::DownloadCard && !WithDownloads() && cmd != "downloadsList") return std::nullopt;
    return shared_->downloads->Query(request);
  }
  if (cmd == "bookmarkToggle" && page == S::Chrome &&
      (ActiveSlot() <= 0 || pages_.at(model_.active()).url != request->GetString("url").ToString()))
    return std::nullopt;
  bool changed;
  const bool start = cmd == "newtabData" && slot < 0 && page == S::NewTab && pages_.count(-slot);
  auto result = shared_->session->Query(request, changed, start ? pages_.at(-slot).previous_get : "");
  if (result) {
    if (changed) {
      if (cmd == "historyClear" || cmd == "historyRemove") {
        for (auto* window : shared_->windows) {
          auto& recent = window->closed_;
          const auto removed = cmd == "historyClear" ? std::string() : request->GetString("url").ToString();
          for (auto& [id, tab] : window->pages_) {
            if (tab.ForgetReturn(removed)) window->Publish();
          }
          if (cmd == "historyClear") recent.clear();
          else recent.erase(std::remove(recent.begin(), recent.end(), request->GetString("url").ToString()),
                            recent.end());
        }
        NotifyLibrary(LibraryChange::History, slot);
      } else if (cmd == "bookmarkToggle" || cmd == "bookmarkRemove" || cmd == "bookmarkAdd") {
        NotifyLibrary(LibraryChange::Bookmarks, slot);
        Changed();  // visible star and bookmarks bar in every ordinary window
      } else if (cmd == "setSetting" || cmd == "appearanceSet" ||
                 cmd == "tabDockSet" || cmd == "designRecipeApply") {
        Changed(true);
      }
    }
    return result;
  }
  if (cmd == "ready") return TabCommand(raw, request) ? std::optional<std::string>("{}") : std::nullopt;
  if (cmd == "omniboxReady") return Suggestions(request);
  if (!ready_) return std::nullopt;
  bool ok = false;
  if (cmd == "navigate" || cmd == "newTab") {
    const auto input = request->GetString("url").ToString();
    if (page == S::Settings && cmd == "navigate" && input == "rooted://import")
      ok = Open(Document(S::Import));
    else if (input.empty() && cmd == "newTab") ok = Open("");
    else if (const auto target = BrowseTarget(input, shared_->session->engine(),
              request->HasKey("engine") ? request->GetString("engine").ToString() : "")) {
      if (*target == Document(S::Downloads)) ok = Action(Key::Downloads);
      else if (*target == Document(S::Design)) ok = Action(Key::Design);
      else if (*target == Document(S::Settings)) ok = Action(Key::Settings);
      else ok = cmd == "newTab" ? Open(*target) : Navigate(*target);
    }
  } else if (cmd == "activateTab" || cmd == "closeTab") {
    ok = TabCommand(raw, request);
  } else if (cmd == "tabContextTarget" && slot == kStrip) {
    ok = tab_context_.Point(model_, request->GetInt("id"), Clock::now());
  } else if (cmd == "reorderTabs" && slot == kStrip) {
    const auto ids = request->GetList("order");
    std::vector<TabId> order;
    for (size_t i = 0; i < ids->GetSize(); ++i) order.push_back(ids->GetInt(i));
    ok = model_.Reorder(order);
    Publish();  // also reconcile a stale optimistic UI after close/create
  } else if (cmd == "tabAudioToggle") ok = ToggleAudio(request->GetInt("id"));
  else if (cmd == "back" && slot == kStrip && request->GetInt("id") == model_.active() &&
           window_->IsActive()) ok = Action(Key::Back);
  else if (cmd == "forward") ok = Action(Key::Forward);
  else if (cmd == "reload") ok = Action(Key::Reload);
  else if (cmd == "stop") ok = Action(Key::Stop);
  else if (cmd == "menuToggle" && slot == kStrip) ok = ShowMenu(!menu_wanted_, true);
  else if (cmd == "menuClose" && slot == kStrip) ok = ShowMenu(false);
  else if (cmd == "aiToggle" && slot == kStrip && page == S::Chrome) ok = ToggleChat();
  else if (cmd == "downloadsToggle") ok = ShowDownloads(!card_wanted_);
  else if (cmd == "newWindow") ok = Action(Key::NewWindow);
  else if (cmd == "newPrivateWindow") ok = Action(Key::NewPrivateWindow);
  else if (cmd == "omniboxPresent" || cmd == "omniboxHide" || cmd == "omniboxMeasure" ||
           cmd == "omniboxChoose" || cmd == "omniboxHover") return Suggestions(request);
  return ok ? std::optional<std::string>("{}") : std::nullopt;
}

}  // namespace

void OpenBrowseWindow(std::shared_ptr<BrowseSession> session, Files files, bool& opened,
                      Files chat_files, ChatMode mode, std::string external_url,
                      const std::string& site_root) {
  if (session->keep_site_data() == site_root.empty()) {
    std::cerr << "Inconsistent site storage selection\n";
    CefQuitMessageLoop();
    return;
  }
  if (!external_url.empty() &&
      (session->local_profile() || session->private_window() || session->pending_welcome() ||
       mode != ChatMode::Off || HttpURL(external_url) != external_url)) {
    std::cerr << "Invalid or incompatible external URL launch\n";
    CefQuitMessageLoop();
    return;
  }
  auto shared = std::make_shared<Workspace>(std::move(session),
      std::make_shared<const Files>(std::move(files)), std::make_shared<WindowLifetime>(opened), site_root);
  if (!shared->network || !shared->local || !shared->local->GetCachePath().empty() ||
      shared->network->IsSharingWith(shared->local)) {
    std::cerr << "Cannot create isolated browsing contexts\n";
    CefPostTask(TID_UI, new Later([] { CefQuitMessageLoop(); }));
    return;
  }
  auto open = [shared, chat = std::move(chat_files), mode, url = std::move(external_url)]() mutable {
    if (!CefWindow::CreateTopLevelWindow(new BrowseWindow(shared, std::move(chat), mode, std::move(url)))) {
      std::cerr << "Cannot create isolated browsing window\n";
      CefQuitMessageLoop();
    }
  };
  if (site_root.empty()) {
    open();
  } else if (!shared->network->GetCookieManager(new StorageReady(std::move(open)))) {
    std::cerr << "Persistent site storage unavailable\n";
    CefPostTask(TID_UI, new Later([] { CefQuitMessageLoop(); }));
  }
}

}  // namespace rooted::linux_pilot
