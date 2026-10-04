#pragma once
#include "process_lifecycle.h"
#include "automation.h"

#include <windows.h>
#include "ai.h"
#include "password_manager.h"

#include "include/cef_app.h"
#include "include/wrapper/cef_message_router.h"
#if defined(ROOTED_HAS_CODEC_HOST)
#include "codec_bridge.h"
#include "codec_renderer.h"
#endif

// Application-level CEF callbacks. rooted.exe doubles as the browser process
// and every subprocess (renderer/GPU/network/...), dispatched by --type=.
class RootedApp : public CefApp,
                  public CefBrowserProcessHandler,
                  public CefRenderProcessHandler {
 public:
  RootedApp() = default;
  void OnBeforeChildProcessLaunch(CefRefPtr<CefCommandLine> command) override {
    RootedPrepareChildCommand(command);
#if defined(ROOTED_HAS_CODEC_HOST)
    RootedCodecPrepareChildCommand(command);  // renderer only: sites + caps
#endif
  }

  CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override {
    return this;
  }
  CefRefPtr<CefRenderProcessHandler> GetRenderProcessHandler() override {
    return this;
  }

  // Runs in every process; registering the same scheme everywhere keeps the
  // browser and render sides consistent.
  void OnRegisterCustomSchemes(CefRawPtr<CefSchemeRegistrar> registrar) override {
    registrar->AddCustomScheme("rooted",
                               CEF_SCHEME_OPTION_STANDARD |
                                   CEF_SCHEME_OPTION_SECURE |
                                   CEF_SCHEME_OPTION_CORS_ENABLED);
  }

  // Browser process:
  void OnBeforeCommandLineProcessing(
      const CefString& process_type,
      CefRefPtr<CefCommandLine> command_line) override {
    if (process_type.empty()) {
      command_line->AppendSwitch("no-first-run");
      command_line->AppendSwitch("no-default-browser-check");
      // ROOTED has several trusted rooted://app Browser instances (chrome,
      // New Tab, AI and on-demand popup surfaces). CEF otherwise tends to give
      // each Browser its own renderer even though they share one trusted site.
      // Reuse per-site renderers and cap runaway renderer growth without using
      // single-process/in-process GPU modes or disabling site isolation.
      command_line->AppendSwitch("process-per-site");
      command_line->AppendSwitchWithValue("renderer-process-limit", "12");
      // Services ROOTED does not expose. Keep networking, GPU, audio, workers,
      // downloads, extensions of the web platform and all page functionality.
      command_line->AppendSwitch("disable-crash-reporter");
      command_line->AppendSwitch("disable-component-update");
      command_line->AppendSwitch("disable-domain-reliability");
      // Chromium silently auto-reloads failed navigations (DNS probes
      // included) and every retry re-commits its own error document. ROOTED
      // shows its own error surface with a Retry button, so that loop only
      // fought the overlay and let the built-in page flash through.
      command_line->AppendSwitch("disable-auto-reload");
      // Chromium has its own HTTPS-First / HTTPS-Upgrades layer on top of our
      // Navigate() logic. Disable it: a typed bare host must start as HTTP and
      // only become HTTPS when the server redirects (or the user clicks our
      // red open-lock icon). Do not make the browser HTTPS-only.
      command_line->AppendSwitchWithValue(
          "disable-features",
          "HttpsUpgrades,HttpsFirstBalancedModeAutoEnable,HttpFirstModeV2,OptimizationHints,MediaRouter,GlobalMediaControls,Translate");
      // CDP is opt-in and loopback-only. The occupied-port probe and final
      // switch must happen before CefInitialize starts Chromium services.
      RootedAutomationConfigureCommandLine(command_line);
      // NOTE: session-crashed-bubble switches disabled during crash hunting —
      // they hook lifecycle observers in chrome runtime.
    }
  }

  void OnContextInitialized() override;

  // Render process: enables window.cefQuery() in the rooted://app UI.
  void OnWebKitInitialized() override {
    CefMessageRouterConfig config;
    render_router_ = CefMessageRouterRendererSide::Create(config);
  }

  // These two register window.cefQuery/cefQueryCancel in every new V8 context.
  void OnContextCreated(CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefFrame> frame,
                        CefRefPtr<CefV8Context> context) override {
    RootedPasswordManagerContextCreated(browser, frame, context);
    // window.cefQuery must exist in EVERY context: renderer-side scripts we
    // inject (media reporter) run on ordinary web pages too, and a missing
    // binding raised "Uncaught ReferenceError: cefQuery is not defined" on
    // every non-rooted tab. Authorization stays where it belongs: the
    // browser-side gate in UiCommandHandler::OnQuery only accepts commands
    // from RootedTrustedPage() frames (media reports excepted).
    render_router_->OnContextCreated(browser, frame, context);
#if defined(ROOTED_HAS_CODEC_HOST)
    // Before any page script: installs the MSE shim on configured sites only.
    RootedCodecContextCreated(browser, frame, context);
#endif
  }

  void OnContextReleased(CefRefPtr<CefBrowser> browser,
                         CefRefPtr<CefFrame> frame,
                         CefRefPtr<CefV8Context> context) override {
    RootedPasswordManagerContextReleased(context);
#if defined(ROOTED_HAS_CODEC_HOST)
    RootedCodecContextReleased(context);
#endif
    render_router_->OnContextReleased(browser, frame, context);
  }

  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                CefProcessId source_process,
                                CefRefPtr<CefProcessMessage> message) override {
#if defined(ROOTED_HAS_CODEC_HOST)
    if (RootedCodecRendererMessage(browser, frame, source_process, message)) return true;
#endif
    if (RootedPasswordManagerRendererMessage(browser, frame, source_process, message)) return true;
    return render_router_->OnProcessMessageReceived(browser, frame,
                                                    source_process, message);
  }

 private:
  CefRefPtr<CefMessageRouterRendererSide> render_router_;

  IMPLEMENT_REFCOUNTING(RootedApp);
  DISALLOW_COPY_AND_ASSIGN(RootedApp);
};
