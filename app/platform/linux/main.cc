// ROOTED Linux pilot. Only serve the bundled New Tab and its own resources.
// No Windows dispatch table, profile migration or general-purpose navigation.
#include <cstdio>
#include <cstdlib>
#include <sys/socket.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <utility>
#include <string>
#include <unistd.h>

#include "../../src/version.h"
#include "include/cef_version_info.h"
#include "include/cef_app.h"
#include "include/cef_client.h"
#include "include/cef_parser.h"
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
constexpr char kHome[] = "rooted://app/newtab.html";
constexpr char kGreeting[] = "rooted://app/greeting.js";
constexpr char kCsp[] =
    "default-src 'none'; script-src 'self' 'unsafe-inline'; "
    "style-src 'self' 'unsafe-inline'; img-src 'self' data:; "
    "base-uri 'none'; form-action 'none'; frame-ancestors 'none'";


// The common bootstrap reads data-locale before the first paint. Keep the
// generated file byte-for-byte unchanged on disk and never read a user profile.
std::string NewTab(const std::string& locale) {
  if (locale != "en-US" && locale != "ru-RU") return {};
  std::error_code error;
  const auto exe = std::filesystem::read_symlink("/proc/self/exe", error);
  if (error) return {};
  std::ifstream input(exe.parent_path() / "ui/newtab.html",
                      std::ios::binary | std::ios::ate);
  const auto length = input.tellg();
  if (length <= 0 || length > 4 * 1024 * 1024) return {};
  std::string html(static_cast<size_t>(length), '\0');
  if (!input.seekg(0).read(html.data(), length)) return {};
  const auto start = html.find("<html ");
  if (start == std::string::npos) return {};
  const auto end = html.find('>', start);
  const auto attr = html.find(" lang=\"", start);
  if (end == std::string::npos || attr >= end ||
      html.find(" data-locale=", start) < end) return {};
  const auto close = html.find('"', attr + 7);
  if (close >= end) return {};
  html.replace(attr + 7, close - attr - 7, locale + "\" data-locale=\"" + locale);
  return html;
}

using Browser = CefRefPtr<CefBrowser>;
using Frame = CefRefPtr<CefFrame>;
using Router = CefMessageRouterBrowserSide;
using Renderer = CefMessageRouterRendererSide;

// This is a single-window process. The smoke test only passes after a real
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
  Client(const std::string& directory, std::string html)
      : directory_(directory), html_(std::move(html)) {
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
    if (!frame->IsMain() || redirect || req->GetURL() != kHome ||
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
    const bool page = req->GetURL() == kHome;
    if (!page && req->GetURL() != kGreeting) return nullptr;
    // The byte reader retains the client until its immutable HTML is consumed.
    auto stream = page
        ? CefStreamReader::CreateForHandler(new CefByteReadHandler(
              reinterpret_cast<const unsigned char*>(html_.data()), html_.size(), this))
        : CefStreamReader::CreateForFile(directory_ + "/greeting.js");
    if (!stream) return nullptr;
    return new CefStreamResourceHandler(
        200, "OK", page ? "text/html" : "text/javascript",
        {{"Content-Security-Policy", kCsp}, {"X-Content-Type-Options", "nosniff"}},
        stream);
  }

  bool OnProcessMessageReceived(Browser browser, Frame frame, CefProcessId source,
                                CefRefPtr<CefProcessMessage> message) override {
    return router_->OnProcessMessageReceived(browser, frame, source, message);
  }

  bool OnQuery(Browser, Frame frame, int64_t, const CefString& request,
               bool persistent, CefRefPtr<Router::Callback> callback) override {
    if (frame && frame->IsMain() && frame->GetURL() == kHome &&
        !persistent && request.length() <= 1024) {
      auto value = CefParseJSON(request, JSON_PARSER_RFC);
      if (value && value->GetType() == VTYPE_DICTIONARY &&
          value->GetDictionary()->GetString("cmd") == "newtabData") {
        // This session has no browsing history or statistics providers.
        callback->Success(R"({"top":[],"stats":{}})");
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
  const std::string html_;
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
  explicit WindowDelegate(CefRefPtr<CefBrowserView> view) : view_(view) {}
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
    window->SetTitle("ROOTED Linux pilot | Offline New Tab");
    window->AddChildView(view_);
    window->CenterWindow(CefSize(1080, 740));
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
  IMPLEMENT_REFCOUNTING(WindowDelegate);
};

class App final : public CefApp, public CefBrowserProcessHandler,
                  public CefRenderProcessHandler {
 public:
  std::string backend;
  std::string html;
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
    CefString path;
    if (!CefGetPath(PK_DIR_EXE, path)) {
      CefQuitMessageLoop();
      return;
    }
    auto view = CefBrowserView::CreateBrowserView(
        new Client(path.ToString() + "/ui", std::move(html)), kHome, CefBrowserSettings(),
        nullptr, nullptr, new ViewDelegate());
    CefWindow::CreateTopLevelWindow(new WindowDelegate(view));
  }
  void OnWebKitInitialized() override {
    renderer_ = Renderer::Create(CefMessageRouterConfig());
  }
  void OnContextCreated(Browser browser, Frame frame,
                        CefRefPtr<CefV8Context> context) override {
    renderer_->OnContextCreated(browser, frame, context);
  }
  void OnContextReleased(Browser browser, Frame frame,
                         CefRefPtr<CefV8Context> context) override {
    renderer_->OnContextReleased(browser, frame, context);
  }
  bool OnProcessMessageReceived(Browser browser, Frame frame, CefProcessId source,
                                CefRefPtr<CefProcessMessage> message) override {
    return renderer_->OnProcessMessageReceived(browser, frame, source, message);
  }
 private:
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
  bool smoke = false;
  std::string expected_dpr = "0";
  const char* wayland = std::getenv("WAYLAND_DISPLAY");
  app->backend = wayland && *wayland ? "wayland" : "x11";
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--smoke-test") smoke = true;
    else if (arg == "--expect-dpr=1" || arg == "--expect-dpr=1.5" || arg == "--expect-dpr=2")
      expected_dpr = arg.substr(13);
    else if (arg == "--print-newtab") print_page = true;
    else if (arg == "--locale=en-US" || arg == "--locale=ru-RU") locale = arg.substr(9);
    else if (arg == "--ozone-platform=x11") app->backend = "x11";
    else if (arg == "--ozone-platform=wayland") app->backend = "wayland";
    else {
      std::cerr << "Usage: rooted-linux-pilot --version | [--locale=en-US|ru-RU] "
                   "[--ozone-platform=x11|wayland] [--print-newtab | --smoke-test [--expect-dpr=1|1.5|2]]\n";
      return 2;
    }
  }
  if ((print_page && smoke) || (expected_dpr != "0" && !smoke)) return 2;
  if (smoke) {
    // Both strings come from exact allow-lists above. Measure, never force, desktop scale.
    smoke_script = std::string(kTest) + "('" + locale + "'," + expected_dpr + ");";
  }
  app->html = NewTab(locale);
  if (app->html.empty()) {
    std::cerr << "Missing or invalid packaged New Tab\n";
    return 1;
  }
  if (print_page) {
    std::cout << app->html;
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
  char profile[] = "/tmp/rooted-linux-pilot-XXXXXX";
  if (!mkdtemp(profile)) {
    std::perror("Cannot create isolated profile");
    return 1;
  }
  CefSettings settings;
  settings.command_line_args_disabled = true;
  settings.no_sandbox = false;
  CefString(&settings.root_cache_path) = profile;
  CefString(&settings.log_file) = std::string(profile) + "/cef.log";
  // On Linux CEF uses process-local LANGUAGE instead of CefSettings.locale.
  if (setenv("LANGUAGE", locale == "ru-RU" ? "ru_RU" : "en_US", 1) != 0) {
    std::perror("Cannot select CEF language");
    std::error_code error;
    std::filesystem::remove_all(profile, error);
    return 1;
  }
  std::cerr << "ROOTED Linux offline pilot: " << app->backend << " " << locale << std::endl;
  if (CefInitialize(args, settings, app, nullptr)) {
    CefRunMessageLoop();
    CefShutdown();
    code = !opened || (smoke && !passed) ? 1 : 0;
  } else {
    code = CefGetExitCode();
    if (!code) code = 1;
  }
  std::error_code error;
  std::filesystem::remove_all(profile, error);
  if (error) std::cerr << "Cannot remove temporary profile: " << error.message() << '\n';
  return code;
}
