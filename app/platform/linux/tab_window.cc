// Opt-in local tabs only. The window and view registry belong to the UI
// thread. Resource callbacks on IO receive only immutable document bytes.
#include "tab_window.h"

#include <functional>
#include <iostream>
#include <map>
#include <utility>

#include "offline_view.h"
#include "tab_cycle.h"
#include "tab_ledger.h"

#include "include/cef_app.h"
#include "include/cef_client.h"
#include "include/cef_task.h"
#include "window_layout.h"
#include "include/views/cef_box_layout.h"
#include "include/views/cef_browser_view.h"
#include "include/views/cef_browser_view_delegate.h"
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

class Later final : public CefTask {
 public:
  explicit Later(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }
 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(Later);
};

class TabView final : public CefBrowserViewDelegate {
 public:
  explicit TabView(bool strip) : strip_(strip) {}
  cef_runtime_style_t GetBrowserRuntimeStyle() override { return CEF_RUNTIME_STYLE_ALLOY; }
  CefSize GetPreferredSize(CefRefPtr<CefView>) override {
    return strip_ ? CefSize(640, kStripHeight) : CefSize(640, 360);
  }
 private:
  const bool strip_;
  IMPLEMENT_REFCOUNTING(TabView);
};

class TabWindow final : public CefWindowDelegate {
 public:
  TabWindow(std::string directory, std::string locale, std::string strip,
            std::string script, std::unique_ptr<PilotRoute> route, bool& opened)
      : directory_(std::move(directory)), locale_(std::move(locale)), strip_(std::move(strip)),
        script_(std::move(script)), route_(std::move(route)), opened_(opened) {}

  cef_runtime_style_t GetWindowRuntimeStyle() override { return CEF_RUNTIME_STYLE_ALLOY; }
  CefSize GetMinimumSize(CefRefPtr<CefView> view) override { return PilotWindowMinimum(view); }
  bool GetLinuxWindowProperties(Window, CefLinuxWindowProperties& props) override {
    constexpr char name[] = "org.rooted.LinuxPilot";
    CefString(&props.wayland_app_id) = name;
    CefString(&props.wm_class_class) = name;
    CefString(&props.wm_class_name) = name;
    return true;
  }
  void OnWindowCreated(Window window) override {
    window_ = window;
    window->SetTitle("ROOTED Linux pilot | Local tabs");
    CefBoxLayoutSettings settings;
    settings.horizontal = false;
    settings.cross_axis_alignment = CEF_AXIS_ALIGNMENT_STRETCH;
    layout_ = window->SetToBoxLayout(settings);
    if (!layout_ || !Add(0) || !Apply(model_.Open()) || !Apply(model_.Open(false))) {
      Fail("cannot create initial tab views");
      return;
    }
    CenterPilotWindow(window);
    window->Show();
    opened_ = true;
    Refresh(true);
  }
  void OnWindowClosing(Window) override {
    // The trusted local documents have no beforeunload flow. The window
    // hierarchy tears down its children; don't also ask each to close it.
    Stop();
  }
  void OnWindowDestroyed(Window) override {
    Stop();
    window_ = nullptr;
    layout_ = nullptr;
    auto releasing = std::move(views_);
    releasing.clear();
    MaybeQuit();
  }

  void Fail(const char* message) {
    if (model_.stopping()) return;
    std::cerr << "Linux local tabs: " << message << std::endl;
    opened_ = false;
    Stop();
    Post([self = CefRefPtr<TabWindow>(this)] {
      if (self->window_) self->window_->Close();
    });
  }
  void Created(TabId id) {
    if (!ledger_.Created(id) || !id) return;
    Apply(model_.Created(id));
    // Never mutate the view hierarchy inside a creation callback.
    if (!attaching_ && !model_.stopping())
      Post([self = CefRefPtr<TabWindow>(this)] { self->Refresh(false); });
  }
  void Closing(TabId id) {
    if (!id || model_.stopping() || !ledger_.Retire(id)) return;
    Post([self = CefRefPtr<TabWindow>(this), id] {
      if (!self->window_ || self->model_.stopping()) return;
      auto it = self->views_.find(id);
      if (it == self->views_.end()) return;
      // Closing the browser by default closes the entire Alloy window.
      // Detach only this BrowserView and release the last view reference.
      // Its slot remains occupied until CefLifeSpanHandler::OnBeforeClose.
      auto view = std::move(it->second);
      self->views_.erase(it);
      if (view->IsAttached()) self->window_->RemoveChildView(view);
    });
  }
  void Closed(TabId id) {
    if (!ledger_.Release(id)) return;
    views_.erase(id);
    if (id) {
      const auto out = model_.Closed(id);
      if (!model_.stopping()) {
        const bool queued = Post([self = CefRefPtr<TabWindow>(this), out] {
          if (out.create && self->ledger_.ContinuePostedOpen(self->model_, out.create))
            self->Apply(out);
          self->Refresh(false);
          self->MaybeQuit();
        });
        if (!queued && out.create) model_.Failed(out.create);
      }
    } else if (!model_.stopping()) {
      Fail("strip closed unexpectedly");
    }
    MaybeQuit();
  }
  void Navigating(TabId id) {
    if (!id) ready_ = false;
  }

  std::optional<std::string> Query(TabId id, Browser browser, Frame frame, bool persistent,
                                   const CefString& request) {
    if (!CefCurrentlyOn(TID_UI) || !browser || !frame || !frame->IsValid()) return std::nullopt;
    auto main = browser->GetMainFrame();
    if (!main || !main->IsValid() || !frame->GetBrowser()) return std::nullopt;
    const bool current = frame->IsMain() && main->GetIdentifier() == frame->GetIdentifier() &&
                         main->GetURL() == frame->GetURL();
    if (!ledger_.Accept(id, Owns(id, browser) && frame->GetBrowser()->IsSame(browser),
                        current, frame->GetURL().ToString(), persistent, request.length()))
      return std::nullopt;
    if (id) return route_->Query(frame->GetURL(), true, false, request);
    if (request == R"({"cmd":"settingsData"})")
      return std::string("{\"locale\":\"") + locale_ + "\"}";
    if (request == R"({"cmd":"designGet"})")
      return R"({"api":"rooted.design/v1","revision":1,"layout":{"tabsPosition":"top"}})";
    return Command(request) ? std::optional<std::string>("{}") : std::nullopt;
  }

  bool Shortcut(TabId id, Browser browser, const CefKeyEvent& event) {
    if (event.windows_key_code == kTabKeyCode) {
      const auto cycle = CycleShortcut(model_, ledger_, id, ready_, Owns(id, browser), event);
      if (cycle == TabCycle::Switched) Refresh(true);
      return cycle != TabCycle::Pass;
    }
    // app.js already owns Ctrl+T/W in the strip. Only an active content view
    // can ask the host to handle a physical Ctrl+T or Ctrl+W.
    if (!id || !ready_ || model_.active() != id || !Owns(id, browser) || !ledger_.Live(id) ||
        event.type != KEYEVENT_RAWKEYDOWN || !(event.modifiers & EVENTFLAG_CONTROL_DOWN) ||
        (event.modifiers & (EVENTFLAG_SHIFT_DOWN | EVENTFLAG_ALT_DOWN |
                            EVENTFLAG_COMMAND_DOWN | EVENTFLAG_ALTGR_DOWN)) ||
        (event.windows_key_code != 'W' && event.windows_key_code != 'T')) return false;
    if (!(event.modifiers & EVENTFLAG_IS_REPEAT)) {
      if (event.windows_key_code == 'T') Command(R"({"cmd":"newTab","url":""})");
      else Command("{\"cmd\":\"closeTab\",\"id\":" + std::to_string(id) + "}");
    }
    return true;
  }

 private:
  bool Add(TabId id);
  bool Owns(TabId id, Browser browser) const {
    auto it = views_.find(id);
    if (it == views_.end() || !it->second->IsValid()) return false;
    const auto expected = it->second->GetBrowser();
    return expected && browser->IsSame(expected);
  }
  bool Post(std::function<void()> fn) {
    if (CefPostTask(TID_UI, new Later(std::move(fn)))) return true;
    std::cerr << "Linux local tabs: UI thread rejected a task\n";
    opened_ = false;
    return false;
  }
  void Stop() {
    ledger_.Stop();
    model_.Shutdown();
    ready_ = false;
  }
  void MaybeQuit() {
    if (!quit_ && !window_ && model_.drained() && ledger_.drained()) {
      quit_ = true;
      CefQuitMessageLoop();
    }
  }
  bool Command(const CefString& request) {
    if (!ready_ && request != R"({"cmd":"ready"})") return false;
    const auto reply = DispatchTab(model_, request, ledger_.CanCreate());
    if (reply && reply->ready) ready_ = true;
    const bool ok = reply && Apply(reply->effects);
    Refresh(ok && reply->focus);
    return ok;
  }
  bool Apply(const Effects& out) {
    for (TabId id : out.defer_close) Closing(id);
    if (out.create && !Add(out.create)) {
      model_.Failed(out.create);
      std::cerr << "Linux local tabs: view creation failed for " << out.create << '\n';
      return false;
    }
    return !out.exhausted;
  }
  void Refresh(bool focus) {
    if (!window_ || model_.stopping()) return;
    for (const auto& [id, view] : views_) {
      if (!id) continue;
      const bool visible = id == model_.active() && ledger_.Live(id);
      if (view->IsVisible() != visible) view->SetVisible(visible);
    }
    window_->Layout();
    if (const auto id = ledger_.Focus(model_.active(), focus)) views_.at(id)->RequestFocus();
    if (!ready_ || !ledger_.Live(0)) return;
    auto browser = views_.at(0)->GetBrowser();
    auto frame = browser ? browser->GetMainFrame() : nullptr;
    if (!frame || !frame->IsValid() || frame->GetURL() != kStripUrl) return;
    // Only constants and native integers occur in TabsJson. No page strings.
    frame->ExecuteJavaScript(
        "(()=>{const s=" + TabsJson(model_, locale_) +
        ";window.dispatchEvent(new CustomEvent('rooted-native',{detail:s}));"
        "window.__rootedEvent&&window.__rootedEvent(s);})();", kStripUrl, 0);
  }

  const std::string directory_;
  const std::string locale_;
  const std::string strip_;
  const std::string script_;
  const std::unique_ptr<PilotRoute> route_;
  bool& opened_;
  bool ready_ = false;
  bool quit_ = false;
  bool attaching_ = false;
  TabIds ids_;
  TabModel model_{ids_};
  TabLedger ledger_;
  Window window_;
  CefRefPtr<CefBoxLayout> layout_;
  std::map<TabId, View> views_;
  IMPLEMENT_REFCOUNTING(TabWindow);
};

class TabClient final : public CefClient,
                        public CefLifeSpanHandler,
                        public CefRequestHandler,
                        public CefResourceRequestHandler,
                        public CefContextMenuHandler,
                        public CefLoadHandler,
                        public CefKeyboardHandler,
                        public CefFocusHandler,
                        public Router::Handler {
 public:
  TabClient(CefRefPtr<TabWindow> owner, TabId id, const std::string& directory,
            const std::string& html, const std::string& script)
      : owner_(owner), id_(id), directory_(directory), html_(html), script_(script),
        router_(Router::Create(CefMessageRouterConfig())) {
    router_->AddHandler(this, false);
  }
  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
  CefRefPtr<CefKeyboardHandler> GetKeyboardHandler() override { return this; }
  CefRefPtr<CefFocusHandler> GetFocusHandler() override { return this; }

  void OnAfterCreated(Browser) override { owner_->Created(id_); }
  void OnBeforeClose(Browser browser) override {
    router_->OnBeforeClose(browser);
    router_->RemoveHandler(this);
    owner_->Closed(id_);
  }
  bool DoClose(Browser) override {
    if (!id_) return false;
    owner_->Closing(id_);
    return true;  // close this child only, never the containing window.
  }
  bool OnSetFocus(Browser, FocusSource source) override {
    return source == FOCUS_SOURCE_NAVIGATION;
  }
  bool OnPreKeyEvent(Browser browser, const CefKeyEvent& event, CefEventHandle, bool*) override {
    return owner_->Shortcut(id_, browser, event);
  }
  void OnBeforeContextMenu(Browser, Frame, CefRefPtr<CefContextMenuParams>,
                           CefRefPtr<CefMenuModel> menu) override { menu->Clear(); }
  bool OnBeforePopup(Browser, Frame, int, const CefString&, const CefString&,
                     CefLifeSpanHandler::WindowOpenDisposition, bool, const CefPopupFeatures&,
                     CefWindowInfo&, CefRefPtr<CefClient>&, CefBrowserSettings&,
                     CefRefPtr<CefDictionaryValue>&, bool*) override { return true; }
  bool OnOpenURLFromTab(Browser, Frame, const CefString&,
                        CefRequestHandler::WindowOpenDisposition, bool) override { return true; }

  bool OnBeforeBrowse(Browser browser, Frame frame, CefRefPtr<CefRequest> req,
                      bool, bool redirect) override {
    if (!frame || !frame->IsMain() || redirect || req->GetURL() != Url() ||
        req->GetMethod() != "GET") return true;
    owner_->Navigating(id_);
    router_->OnBeforeBrowse(browser, frame);
    return false;
  }
  CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(
      Browser, Frame, CefRefPtr<CefRequest>, bool, bool,
      const CefString&, bool& disable_default_handling) override {
    disable_default_handling = true;
    return this;
  }
  CefRefPtr<CefResourceHandler> GetResourceHandler(
      Browser, Frame, CefRefPtr<CefRequest> req) override {
    if (req->GetMethod() != "GET") return nullptr;
    const auto url = req->GetURL();
    CefRefPtr<CefStreamReader> stream;
    const char* mime = nullptr;
    if (url == Url() && req->GetResourceType() == RT_MAIN_FRAME) {
      mime = "text/html";
      stream = CefStreamReader::CreateForHandler(new CefByteReadHandler(
          reinterpret_cast<const unsigned char*>(html_.data()), html_.size(), this));
    } else if (id_ && url == "rooted://app/local-page.js" && req->GetResourceType() == RT_SCRIPT) {
      // Serve only the exact bytes validated at startup, never a subsequent
      // disk replacement. The strip has no route to this resource.
      mime = "text/javascript";
      stream = CefStreamReader::CreateForHandler(new CefByteReadHandler(
          reinterpret_cast<const unsigned char*>(script_.data()), script_.size(), this));
    } else if (id_ && url == "rooted://app/greeting.js") {
      mime = "text/javascript";
      stream = CefStreamReader::CreateForFile(directory_ + "/greeting.js");
    } else if (!id_) {
      const auto* asset = FindStripAsset(url.ToString());
      if (!asset) return nullptr;
      mime = asset->mime;
      stream = CefStreamReader::CreateForFile(directory_ + "/" + asset->file);
    }
    if (!stream) return nullptr;
    const std::string csp =
        "default-src 'none'; script-src 'self' 'unsafe-inline'; "
        "style-src 'self' 'unsafe-inline'; img-src 'self' data:; worker-src 'none'; "
        "base-uri 'none'; form-action 'none'; frame-ancestors 'none'";
    return new CefStreamResourceHandler(
        200, "OK", mime, {{"Content-Security-Policy", id_ ? csp : csp + "; font-src 'self'"},
                          {"X-Content-Type-Options", "nosniff"}}, stream);
  }

  bool OnProcessMessageReceived(Browser browser, Frame frame, CefProcessId source,
                                CefRefPtr<CefProcessMessage> message) override {
    return router_->OnProcessMessageReceived(browser, frame, source, message);
  }
  bool OnQuery(Browser browser, Frame frame, int64_t, const CefString& request,
               bool persistent, CefRefPtr<Router::Callback> cb) override {
    auto answer = owner_->Query(id_, browser, frame, persistent, request);
    if (answer) cb->Success(*answer);
    else cb->Failure(403, "Not available in the offline Linux pilot");
    return true;
  }
  void OnLoadError(Browser, Frame frame, ErrorCode code,
                   const CefString&, const CefString&) override {
    if (frame && frame->IsMain() && code != ERR_ABORTED) owner_->Fail("local document failed");
  }
  void OnRenderProcessTerminated(Browser browser, TerminationStatus, int,
                                 const CefString&) override {
    router_->OnRenderProcessTerminated(browser);
    owner_->Fail("renderer terminated");  // no automatic crash/reload loop
  }
 private:
  const char* Url() const { return id_ ? SetupSession::kHome : kStripUrl; }

  CefRefPtr<TabWindow> owner_;
  const TabId id_;
  const std::string directory_;
  const std::string html_;
  const std::string script_;
  CefRefPtr<Router> router_;
  IMPLEMENT_REFCOUNTING(TabClient);
};

bool TabWindow::Add(TabId id) {
  if (!window_ || !ledger_.Reserve(id)) return false;
  auto client = new TabClient(this, id, directory_, id ? route_->Current()->html : strip_, script_);
  auto view = CefBrowserView::CreateBrowserView(
      client, id ? SetupSession::kHome : kStripUrl, CefBrowserSettings(),
      OfflineViewInfo(), nullptr, new TabView(!id));
  if (!view) {
    ledger_.Release(id);
    return false;
  }
  // Register before adding to the hierarchy: in CEF 144 AddedToWidget
  // can call OnAfterCreated synchronously.
  views_.emplace(id, view);
  view->SetVisible(!id || model_.active() == id);
  attaching_ = true;
  window_->AddChildView(view);
  attaching_ = false;
  if (!view->IsAttached()) {
    views_.erase(id);
    ledger_.Release(id);
    return false;
  }
  layout_->SetFlexForView(view, id ? 1 : 0);
  return true;
}
}  // namespace

void OpenTabWindow(std::string directory, std::string locale, std::string strip,
                   std::string script, std::unique_ptr<PilotRoute> route, bool& opened) {
  if (!CefWindow::CreateTopLevelWindow(new TabWindow(
          std::move(directory), std::move(locale), std::move(strip), std::move(script),
          std::move(route), opened))) {
    std::cerr << "Cannot create local tabs window\n";
    CefQuitMessageLoop();
  }
}
}  // namespace rooted::linux_pilot
