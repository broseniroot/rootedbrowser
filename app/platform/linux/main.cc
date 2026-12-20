// The default, setup, smoke and --tabs modes serve bundled pages only.
// --browse is a separate client and session, never an offline-client option.
#include <algorithm>
#include <cstdio>
#include <vector>
#include <cstdlib>
#include <sys/socket.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <utility>
#include <string>
#include <unistd.h>

#include "../../src/version.h"
#include "browse_profile.h"
#include "browse_window.h"
#include "browser_scratch.h"
#include "offline_view.h"
#include "pilot_route.h"
#include "profile_store.h"
#include "window_layout.h"
#include "tab_page.h"
#include "tab_window.h"
#include "include/cef_version_info.h"
#include "include/cef_app.h"
#include "include/cef_client.h"
#include "include/cef_path_util.h"
#include "include/cef_scheme.h"
#include "include/views/cef_browser_view.h"
#include "include/views/cef_browser_view_delegate.h"
#include "include/views/cef_window.h"
#include "include/views/cef_window_delegate.h"
#include "include/wrapper/cef_byte_read_handler.h"
#include "include/wrapper/cef_message_router.h"
#include "include/wrapper/cef_stream_resource_handler.h"

namespace {
using rooted::linux_pilot::ChatMode;
using rooted::linux_pilot::PilotPage;
using rooted::linux_pilot::PilotRoute;
constexpr auto kHome = rooted::linux_pilot::SetupSession::kHome;
constexpr char kCsp[] =
    "default-src 'none'; script-src 'self' 'unsafe-inline'; "
    "style-src 'self' 'unsafe-inline'; img-src 'self' data:; "
    "base-uri 'none'; form-action 'none'; frame-ancestors 'none'";

std::string ReadUi(const char* resource) {
  // Callers use fixed packaged filenames, never a value from a URL.
  std::error_code error;
  const auto exe = std::filesystem::read_symlink("/proc/self/exe", error);
  if (error) return {};
  std::ifstream input(exe.parent_path() / "ui" / resource,
                      std::ios::binary | std::ios::ate);
  const auto length = input.tellg();
  if (length <= 0 || length > 4 * 1024 * 1024) return {};
  std::string bytes(static_cast<size_t>(length), '\0');
  if (!input.seekg(0).read(bytes.data(), length)) return {};
  return bytes;
}

using Browser = CefRefPtr<CefBrowser>;
using Frame = CefRefPtr<CefFrame>;
using Router = CefMessageRouterBrowserSide;
using Renderer = CefMessageRouterRendererSide;

// The offline smoke test only passes after a real
// renderer's DOM interaction and an IPC round trip; opening a window is not enough.
std::string smoke_script;
bool passed = false;
bool opened = false;
constexpr char kTest[] = R"js(
(async (locale, dpr) => {
  try {
    const b = document.querySelector('#focusToggle');
    const q = document.querySelector('#q');
    if (!window.RootedUI.native || !q || !b || typeof rootedGreeting !== 'function')
      throw Error('assets');
    const en = locale === 'en-US';
    const root = document.documentElement;
    const initial = en ? 'Show only search' : 'Оставить только поиск';
    if (root.lang !== locale || root.dataset.locale !== locale ||
        RootedI18n.locale !== locale || b.title !== initial ||
        q.placeholder !== (en ? 'Search or enter a web address' : 'Поиск или адрес сайта') ||
        rootedGreeting(new Date(2026,0,1,9), '') !== (en ? 'Good morning' : 'Доброе утро'))
      throw Error('language');
    const data = JSON.parse(await RootedUI.query({cmd: 'newtabData'}));
    if (!Array.isArray(data.top) || data.top.length || !document.querySelector('#previewBadge').hidden)
      throw Error('session');
    let denied = false;
    try { await RootedUI.query({cmd: 'navigate', url: 'about:blank'}); }
    catch (e) { denied = e.message === 'Not available in the offline Linux pilot'; }
    if (!denied) throw Error('navigation gate');
    if (b.getAttribute('aria-pressed') !== 'false') throw Error('initial state');
    b.click();
    if (b.getAttribute('aria-pressed') !== 'true' ||
        b.title !== (en ? 'Show sites and statistics' : 'Показать сайты и статистику'))
      throw Error('focus');
    b.click();
    if (b.getAttribute('aria-pressed') !== 'false' || b.title !== initial) throw Error('reset');
    await new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    if (dpr && Math.abs(devicePixelRatio - dpr) > 0.02) throw Error('scale');
    if (root.scrollWidth > innerWidth + 1 || !q.getClientRects().length) throw Error('layout');
    document.title = 'ROOTED_SMOKE_PASS';
  } catch (_) { document.title = 'ROOTED_SMOKE_FAIL'; }
})
)js";

class Client final : public CefClient,
                     public CefLifeSpanHandler,
                     public CefRequestHandler,
                     public CefResourceRequestHandler,
                     public CefContextMenuHandler,
                     public CefLoadHandler,
                     public CefDisplayHandler,
                     public Router::Handler {
 public:
  Client(const std::string& directory, std::unique_ptr<PilotRoute> route)
      : directory_(directory), route_(std::move(route)) {
    router_ = Router::Create(CefMessageRouterConfig());
    router_->AddHandler(this, false);
  }

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }

  void OnBeforeContextMenu(Browser, Frame, CefRefPtr<CefContextMenuParams>,
                           CefRefPtr<CefMenuModel> menu) override {
    menu->Clear();
  }

  bool OnBeforePopup(Browser, Frame, int, const CefString&, const CefString&,
                     CefLifeSpanHandler::WindowOpenDisposition, bool, const CefPopupFeatures&,
                     CefWindowInfo&, CefRefPtr<CefClient>&, CefBrowserSettings&,
                     CefRefPtr<CefDictionaryValue>&, bool*) override {
    return true;
  }

  bool OnBeforeBrowse(Browser browser, Frame frame, CefRefPtr<CefRequest> req,
                      bool, bool redirect) override {
    if (!frame->IsMain() || redirect || req->GetURL() != route_->Current()->url() ||
        req->GetMethod() != "GET") {
      return true;
    }
    router_->OnBeforeBrowse(browser, frame);
    return false;
  }

  CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(
      Browser, Frame, CefRefPtr<CefRequest>, bool, bool,
      const CefString&, bool& disable_default_handling) override {
    // Returning nullptr from GetResourceHandler must cancel, never fall back
    // to Chromium's network loader.
    disable_default_handling = true;
    return this;
  }

  CefRefPtr<CefResourceHandler> GetResourceHandler(
      Browser, Frame, CefRefPtr<CefRequest> req) override {
    if (req->GetMethod() != "GET") return nullptr;
    const auto page = route_->Current();
    CefRefPtr<CefStreamReader> stream;
    const char* mime = nullptr;
    switch (page->Resolve(req->GetURL())) {
      case PilotPage::Resource::kDocument:
        mime = "text/html";
        stream = CefStreamReader::CreateForHandler(new CefByteReadHandler(
            reinterpret_cast<const unsigned char*>(page->html.data()), page->html.size(), page));
        break;
      case PilotPage::Resource::kGreeting:
        mime = "text/javascript";
        stream = CefStreamReader::CreateForFile(directory_ + "/greeting.js");
        break;
      case PilotPage::Resource::kFont:
        mime = "font/woff2";
        stream = CefStreamReader::CreateForFile(directory_ + "/inter-rooted.woff2");
        break;
      case PilotPage::Resource::kDenied:
        return nullptr;
    }
    if (!stream) return nullptr;
    const auto policy = std::string(kCsp) + (page->wizard ? "; font-src 'self'" : "");
    return new CefStreamResourceHandler(
        200, "OK", mime,
        {{"Content-Security-Policy", policy}, {"X-Content-Type-Options", "nosniff"}},
        stream);
  }

  bool OnProcessMessageReceived(Browser browser, Frame frame, CefProcessId source,
                                CefRefPtr<CefProcessMessage> message) override {
    return router_->OnProcessMessageReceived(browser, frame, source, message);
  }

  bool OnQuery(Browser, Frame frame, int64_t, const CefString& request,
               bool persistent, CefRefPtr<Router::Callback> callback) override {
    if (frame) {
      const auto response = route_->Query(frame->GetURL(), frame->IsMain(), persistent, request);
      if (response) {
        callback->Success(*response);
        return true;
      }
    }
    callback->Failure(403, "Not available in the offline Linux pilot");
    return true;
  }

  void OnLoadEnd(Browser, Frame frame, int http_status) override {
    if (!smoke_script.empty() && frame->IsMain() && frame->GetURL() == kHome && http_status == 200) {
      frame->ExecuteJavaScript(smoke_script, kHome, 0);
    }
  }

  void OnTitleChange(Browser browser, const CefString& title) override {
    if (!smoke_script.empty() && (title == "ROOTED_SMOKE_PASS" || title == "ROOTED_SMOKE_FAIL")) {
      passed = title == "ROOTED_SMOKE_PASS";
      std::cout << title.ToString() << std::endl;
      browser->GetHost()->CloseBrowser(true);
    }
  }

  void OnRenderProcessTerminated(Browser browser, TerminationStatus, int,
                                 const CefString&) override {
    router_->OnRenderProcessTerminated(browser);
    passed = false;
    browser->GetHost()->CloseBrowser(true);
  }

  void OnBeforeClose(Browser browser) override {
    router_->OnBeforeClose(browser);
    router_->RemoveHandler(this);
    CefQuitMessageLoop();
  }

 private:
  const std::string directory_;
  const std::unique_ptr<PilotRoute> route_;
  CefRefPtr<Router> router_;
  IMPLEMENT_REFCOUNTING(Client);
};

class ViewDelegate final : public CefBrowserViewDelegate {
 public:
  cef_runtime_style_t GetBrowserRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }
 private:
  IMPLEMENT_REFCOUNTING(ViewDelegate);
};

class WindowDelegate final : public CefWindowDelegate {
 public:
  WindowDelegate(CefRefPtr<CefBrowserView> view, bool setup) : view_(view), setup_(setup) {}
  cef_runtime_style_t GetWindowRuntimeStyle() override { return CEF_RUNTIME_STYLE_ALLOY; }
  bool GetLinuxWindowProperties(CefRefPtr<CefWindow>,
                                CefLinuxWindowProperties& props) override {
    constexpr char id[] = "org.rooted.LinuxPilot";
    CefString(&props.wayland_app_id) = id;
    CefString(&props.wm_class_class) = id;
    CefString(&props.wm_class_name) = id;
    return true;
  }
  void OnWindowCreated(CefRefPtr<CefWindow> window) override {
    opened = true;
    window->SetTitle(setup_ ? "ROOTED Linux pilot | Offline" : "ROOTED Linux pilot | Offline New Tab");
    window->AddChildView(view_);
    rooted::linux_pilot::CenterPilotWindow(window);
    window->Show();
    view_->RequestFocus();
  }
  bool CanClose(CefRefPtr<CefWindow>) override {
    auto browser = view_->GetBrowser();
    return !browser || browser->GetHost()->TryCloseBrowser();
  }
  void OnWindowDestroyed(CefRefPtr<CefWindow>) override { view_ = nullptr; }

 private:
  CefRefPtr<CefBrowserView> view_;
  const bool setup_;
  IMPLEMENT_REFCOUNTING(WindowDelegate);
};

class App final : public CefApp, public CefBrowserProcessHandler,
                  public CefRenderProcessHandler {
 public:
  std::string backend;
  std::string external_url;
  std::string site_root;
  rooted::linux_pilot::Files browse_files, chat_files;
  ChatMode chat_mode = ChatMode::Off;
  std::shared_ptr<rooted::linux_pilot::BrowseSession> browse_session;
  std::unique_ptr<PilotRoute> route;
  std::string strip;
  std::string strip_locale;
  std::string local_script;
  CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override { return this; }
  CefRefPtr<CefRenderProcessHandler> GetRenderProcessHandler() override { return this; }
  void OnRegisterCustomSchemes(CefRawPtr<CefSchemeRegistrar> r) override {
    r->AddCustomScheme("rooted", CEF_SCHEME_OPTION_STANDARD | CEF_SCHEME_OPTION_SECURE);
  }
  void OnBeforeCommandLineProcessing(const CefString& type,
                                     CefRefPtr<CefCommandLine> cmd) override {
    if (type.empty()) {
      cmd->AppendSwitchWithValue("ozone-platform", backend);
      cmd->AppendSwitch("disable-background-networking");
    }
  }
  void OnContextInitialized() override {
    if (!browse_files.empty()) {
      rooted::linux_pilot::OpenBrowseWindow(
          browse_session, std::move(browse_files), opened, std::move(chat_files), chat_mode,
          std::move(external_url), site_root);
      return;
    }
    CefString path;
    if (!CefGetPath(PK_DIR_EXE, path)) {
      CefQuitMessageLoop();
      return;
    }
    if (!strip.empty()) {
      rooted::linux_pilot::OpenTabWindow(path.ToString() + "/ui", std::move(strip_locale),
          std::move(strip), std::move(local_script), std::move(route), opened);
      return;
    }
    const auto first = route->Current();
    auto view = CefBrowserView::CreateBrowserView(
        new Client(path.ToString() + "/ui", std::move(route)), first->url(), CefBrowserSettings(),
        rooted::linux_pilot::OfflineViewInfo(), nullptr, new ViewDelegate());
    CefWindow::CreateTopLevelWindow(new WindowDelegate(view, first->wizard));
  }
  void OnWebKitInitialized() override {
    renderer_ = Renderer::Create(CefMessageRouterConfig());
  }
  // CEF may create the new browser before destroying an older instance
  // with the same numeric ID. Match actual browser objects, not integer IDs.
  void OnBrowserCreated(Browser browser, CefRefPtr<CefDictionaryValue> info) override {
    if (rooted::linux_pilot::HasOfflineViewInfo(info)) local_.push_back(browser);
  }
  void OnBrowserDestroyed(Browser browser) override {
    local_.erase(std::remove_if(local_.begin(), local_.end(),
        [&](const Browser& b) { return b->IsSame(browser); }), local_.end());
  }
  void OnContextCreated(Browser browser, Frame frame,
                        CefRefPtr<CefV8Context> context) override {
    if (Bundled(browser, frame)) renderer_->OnContextCreated(browser, frame, context);
  }
  void OnContextReleased(Browser browser, Frame frame,
                         CefRefPtr<CefV8Context> context) override {
    if (Bundled(browser, frame)) renderer_->OnContextReleased(browser, frame, context);
  }
  bool OnProcessMessageReceived(Browser browser, Frame frame, CefProcessId source,
                                CefRefPtr<CefProcessMessage> message) override {
    return Bundled(browser, frame) && renderer_->OnProcessMessageReceived(browser, frame, source, message);
  }
 private:
  bool Bundled(Browser browser, Frame frame) const {
    return browser && frame && frame->IsMain() &&
           std::any_of(local_.begin(), local_.end(),
                       [&](const Browser& b) { return b->IsSame(browser); });
  }
  std::vector<Browser> local_;
  CefRefPtr<Renderer> renderer_;
  IMPLEMENT_REFCOUNTING(App);
};
}  // namespace

int main(int argc, char** argv) {
  CefMainArgs args(argc, argv);
  CefRefPtr<App> app = new App();
  int code = CefExecuteProcess(args, app, nullptr);
  if (code >= 0) return code;
  const int expected[] = {
      CEF_VERSION_MAJOR, CEF_VERSION_MINOR, CEF_VERSION_PATCH, CEF_COMMIT_NUMBER,
      CHROME_VERSION_MAJOR, CHROME_VERSION_MINOR, CHROME_VERSION_BUILD, CHROME_VERSION_PATCH};
  for (int i = 0; i < 8; ++i) {
    if (cef_version_info(i) != expected[i]) {
      std::cerr << "Wrong libcef.so: expected " CEF_VERSION "\n";
      return 1;
    }
  }
  if (argc == 2 && std::string(argv[1]) == "--version") {
    std::cout << "ROOTED Linux pilot " ROOTED_VERSION_STRING " | CEF " CEF_VERSION "\n";
    return 0;
  }
  std::string locale = "en-US";
  bool print_page = false;
  bool print_setup = false;
  bool setup = false;
  bool tabs = false;
  bool browse = false;
  auto& chat_mode = app->chat_mode;
  bool local_profile = false;
  bool keep_site_data = false;
  bool explicit_welcome = false;
  bool remember_tabs = false;
  bool explicit_locale = false;
  bool smoke = false;
  std::string expected_dpr = "0";
  const char* wayland = std::getenv("WAYLAND_DISPLAY");
  app->backend = wayland && *wayland ? "wayland" : "x11";
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--") {
      // The desktop's %u is exactly one argument, never another switch. An
      // icon launch has no URL. Only explicit temporary Browse can use it.
      if (!browse || argc - i > 2) return 2;
      if (i + 1 < argc) {
        const auto url = rooted::linux_pilot::HttpURL(argv[i + 1]);
        if (!url) {
          std::cerr << "Expected one HTTP(S) URL after -- in temporary Browse mode\n";
          return 2;
        }
        app->external_url = *url;
      }
      break;
    }
    if (arg == "--smoke-test") smoke = true;
    else if (arg == "--expect-dpr=1" || arg == "--expect-dpr=1.5" || arg == "--expect-dpr=2")
      expected_dpr = arg.substr(13);
    else if (arg == "--print-newtab") print_page = true;
    else if (arg == "--print-setup") print_setup = true;
    else if (arg == "--setup") setup = true;
    else if (arg == "--tabs") tabs = true;
    else if (arg == "--browse") browse = true;
    else if (arg == "--chat-fixture" && chat_mode == ChatMode::Off) chat_mode = ChatMode::Echo;
    else if (arg == "--manual-chat" && chat_mode == ChatMode::Off) chat_mode = ChatMode::Manual;
    else if (arg == "--local-profile") local_profile = true;
    else if (arg == "--keep-site-data" && !keep_site_data) keep_site_data = true;
    else if (arg == "--welcome") explicit_welcome = true;
    else if (arg == "--remember-tabs") remember_tabs = true;
    else if (arg == "--locale=en-US" || arg == "--locale=ru-RU") {
      locale = arg.substr(9);
      explicit_locale = true;
    }
    else if (arg == "--ozone-platform=x11") app->backend = "x11";
    else if (arg == "--ozone-platform=wayland") app->backend = "wayland";
    else {
      std::cerr << "Usage: rooted-linux-pilot --version | [--locale=en-US|ru-RU] "
                   "[--ozone-platform=x11|wayland] [--print-newtab | --tabs | --browse [--local-profile [--keep-site-data]] [--welcome | --remember-tabs] | --browse --chat-fixture | --browse --manual-chat | --setup | --print-setup | "
                   "--smoke-test [--expect-dpr=1|1.5|2]]\n"
                   "Open a link in a temporary window: rooted-linux-pilot --browse -- HTTP(S)_URL\n";
      return 2;
    }
  }
  if (print_page + print_setup + setup + smoke + tabs + browse > 1 ||
      (chat_mode != ChatMode::Off && (!browse || local_profile || explicit_welcome || remember_tabs)) ||
      (keep_site_data && !local_profile) ||
      (remember_tabs && (!local_profile || explicit_welcome)) ||
      (!app->external_url.empty() && (local_profile || explicit_welcome || remember_tabs ||
                                     chat_mode != ChatMode::Off)) ||
      ((local_profile || explicit_welcome) && !browse) || (expected_dpr != "0" && !smoke)) return 2;
  if (smoke) {
    // Both strings come from exact allow-lists above. Measure, never force, desktop scale.
    smoke_script = std::string(kTest) + "('" + locale + "'," + expected_dpr + ");";
  }
  rooted::linux_pilot::Files raw_files;
  if (browse) {
    for (const auto& file : rooted::linux_pilot::BrowseFiles())
      app->browse_files.emplace(file, ReadUi(file.c_str()));
    // Validate before opening any profile. Keep unmodified bytes for a saved
    // locale, so we never bind a template twice or reopen it from disk.
    if (local_profile && !explicit_locale) raw_files = app->browse_files;
    if (!rooted::linux_pilot::PrepareBrowseFiles(app->browse_files, locale)) {
      std::cerr << "Linux browsing unavailable: missing or incompatible UI assets\n";
      return 4;
    }
    if (chat_mode != ChatMode::Off) {
      for (const auto& file : rooted::linux_pilot::ChatFiles())
        app->chat_files.emplace(file, ReadUi(file.c_str()));
      const bool manual = chat_mode == ChatMode::Manual;
      if (!rooted::linux_pilot::PrepareChatFiles(app->chat_files, app->browse_files, manual)) {
        std::cerr << (manual ? "Manual chat" : "Local chat fixture")
                  << " unavailable: missing or incompatible UI assets\n";
        return 4;
      }
    }
    app->browse_session = std::make_shared<rooted::linux_pilot::BrowseSession>(locale);
  }
  std::string tab_content;
  if (tabs) {
    app->local_script = ReadUi("local-page.js");
    if (!rooted::linux_pilot::SupportsLocalPage(app->local_script)) {
      std::cerr << "Linux tabs unavailable: missing or incompatible local-page.js\n";
      return 4;
    }
    tab_content = rooted::linux_pilot::MakeTabContent(ReadUi("newtab.html"), locale);
    if (tab_content.empty()) {
      std::cerr << "Linux tabs unavailable: incompatible newtab.html content template\n";
      return 4;
    }
    app->strip = rooted::linux_pilot::MakeStrip(ReadUi("index.html"), locale);
    if (app->strip.empty()) {
      std::cerr << "Linux tabs unavailable: missing or incompatible index.html strip template\n";
      return 4;
    }
    for (const char* file : {"app.css", "local-tabs.css", "app.js", "local-tabs.js", "greeting.js"}) {
      if (ReadUi(file).empty()) {
        std::cerr << "Missing or invalid local tabs resource: " << file << '\n';
        return 4;
      }
    }
    if (ReadUi("inter-rooted.woff2").compare(0, 4, "wOF2") != 0) {
      std::cerr << "Missing or invalid local tabs font\n";
      return 4;
    }
    app->strip_locale = locale;
  }
  const bool wizard = setup || print_setup;
  std::string welcome;
  if (wizard) {
    welcome = ReadUi("welcome.html");
    if (!PilotRoute::SupportsSetup(welcome)) {
      std::cerr << "Linux setup unavailable: the bundled wizard does not declare session-only-v1\n";
      return 4;
    }
    if (ReadUi("inter-rooted.woff2").compare(0, 4, "wOF2") != 0) {
      std::cerr << "Missing or invalid bundled setup font\n";
      return 1;
    }
  }
  if (!browse)
    app->route = PilotRoute::Open(wizard, locale,
        tabs ? std::move(tab_content) : ReadUi("newtab.html"), std::move(welcome));
  if (!browse && !app->route) {
    std::cerr << "Missing or invalid bundled page\n";
    return 1;
  }
  if (print_page || print_setup) {
    std::cout << app->route->Current()->html;
    return std::cout ? 0 : 1;
  }
  // Fail early with an actionable diagnostic in a restricted/headless session
  // instead of letting CEF abort in process_singleton_posix.
  const int ipc = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (ipc < 0) {
    std::perror("ROOTED Linux pilot requires local UNIX sockets");
    return 3;
  }
  close(ipc);
  const char* display = app->backend == "wayland" ? wayland : std::getenv("DISPLAY");
  if (!display || !*display) {
    std::cerr << "Missing desktop session: " << app->backend << '\n';
    return 3;
  }
  std::unique_ptr<rooted::linux_pilot::ProfileStore> store;
  if (local_profile) {
    std::string error, json;
    store = rooted::linux_pilot::ProfileStore::Open(error);
    if (!store || !store->Read(json, error)) {
      std::cerr << "Cannot open local browser profile: " << error << '\n';
      return 5;
    }
    if (!app->browse_session->LoadProfile(json, explicit_locale, keep_site_data)) {
      std::cerr << "Invalid or unsupported browser profile; existing file left unchanged\n";
      return 5;
    }
    // A missing sidecar is an ordinary upgrade. An unreadable or newer one
    // must not disable the user's bookmarks or allow an implicit overwrite.
    std::string appearance;
    if (!store->ReadAppearance(appearance, error) ||
        !app->browse_session->LoadAppearance(appearance)) {
      std::cerr << "Saved appearance unavailable; using session-only colours, file left unchanged\n";
    }
    std::string prefs;
    if (!store->ReadUiPrefs(prefs, error) || !app->browse_session->LoadUiPrefs(prefs)) {
      std::cerr << "Saved UI preferences unavailable; using session-only scale and last-tab setting, "
                   "file left unchanged\n";
    }
    std::string shields;
    if (!store->ReadShields(shields, error) || !app->browse_session->shields()->Load(shields))
      std::cerr << "Saved Shields unavailable; using session defaults, file left unchanged\n";
    std::string chrome_dock;
    if (!store->ReadChromeDock(chrome_dock, error) ||
        !app->browse_session->LoadChromeDock(chrome_dock)) {
      std::cerr << "Saved tab position unavailable; using a session-only position, file left unchanged\n";
    }
    if (remember_tabs) {
      std::string tabs;
      if (!store->ReadSession(tabs, error) || !app->browse_session->LoadSession(tabs))
        std::cerr << "Saved tabs unavailable; leaving the session file unchanged\n";
      else
        std::cerr << "Remember tabs enabled: eligible addresses are saved in plain text\n";
    }
    if (locale != app->browse_session->locale()) {
      locale = app->browse_session->locale();
      if (!rooted::linux_pilot::PrepareBrowseFiles(raw_files, locale)) return 4;
      app->browse_files = std::move(raw_files);
    }
    raw_files.clear();
    std::cerr << "Local profile enabled: settings, history and bookmarks"
              << (app->browse_session->local_appearance() ? ", theme and accent" : "")
              << (app->browse_session->local_ui_prefs() ? ", UI scale and last-tab setting" : "") << '\n';
  }
  // Offer only on a verified empty store, or when explicitly requested.
  // A missing main file alone does not prove that this is a new profile.
  if (browse)
    app->browse_session->BeginWelcome(explicit_welcome, store && store->Fresh(), explicit_locale);
  // Keep the short socket directory and diagnostic log temporary in every mode.
  // Only the opted-in web context may write site data across launches.
  if (keep_site_data) {
    std::string error;
    if (!store->PrepareSiteData(app->site_root, error) ||
        CefString(app->site_root).ToString() != app->site_root) {
      std::cerr << "Cannot prepare persistent site data: " << error << '\n';
      return 5;
    }
    std::cerr << "Site storage enabled for ordinary web tabs only\n";
  }
  rooted::linux_pilot::BrowserScratch profile;
  if (!profile.Create()) {
    std::cerr << "Cannot prepare private CEF storage. Check /tmp and use a short TMPDIR.\n";
    return 1;
  }
  CefSettings settings;
  settings.command_line_args_disabled = true;
  settings.no_sandbox = false;
  CefString(&settings.root_cache_path) = keep_site_data ? app->site_root : profile.path();
  // The explicit external-chat mode does not keep a CEF file log either.
  if (chat_mode == ChatMode::Manual) settings.log_severity = LOGSEVERITY_DISABLE;
  else CefString(&settings.log_file) = std::string(profile.path()) + "/cef.log";
  // On Linux CEF uses process-local LANGUAGE instead of CefSettings.locale.
  if (setenv("LANGUAGE", locale == "ru-RU" ? "ru_RU" : "en_US", 1) != 0) {
    std::perror("Cannot select CEF language");
    return 1;
  }
  std::cerr << (browse ? "ROOTED Linux browsing session: " : "ROOTED Linux offline pilot: ")
            << app->backend << " " << locale << std::endl;
  if (CefInitialize(args, settings, app, nullptr)) {
    CefRunMessageLoop();
    const bool cancelled = browse && app->browse_session->cancelled_welcome();
    code = (!opened && !cancelled) || (smoke && !passed) ? 1 : 0;
    // The CEF JSON APIs are only used while CEF is still available. Commit
    // after orderly shutdown, and never overwrite state on an init/UI error.
    std::optional<rooted::linux_pilot::PendingProfile> pending;
    if (store && !code && opened && !cancelled && !app->browse_session->pending_welcome())
      pending.emplace(*app->browse_session);
    CefShutdown();
    if (pending && !pending->Commit(*store, std::cerr)) code = 5;
  } else {
    code = CefGetExitCode();
    if (!code) code = 1;
  }
  return code;
}
