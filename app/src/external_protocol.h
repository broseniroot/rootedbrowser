#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include "include/cef_browser.h"
#include "include/cef_resource_request_handler.h"

// Never executes executable paths or registry command lines. CEF's direct OS
// fallback is always denied, including requests that cannot be attributed.
bool RootedIsExternalProtocol(const std::string& url);

// UI only. Register AFTER RootedShell::RegisterShell; forget at the start of
// CloseAll and before unregistering/destroying the HWND. No implicit registration.
void RootedExternalProtocolRegisterWindow(HWND owner);
void RootedExternalProtocolForgetWindow(HWND owner);

// UI only. Call BEFORE navigation (including same-URL reloads and subframes),
// active-tab changes, close/park/rebind/transfer, and renderer termination.
// Invalidates queued/open confirmations but preserves the modal lock/cooldown.
void RootedExternalProtocolInvalidate(HWND owner);

// UI navigation/popup or explicitly trusted native user-command entry ONLY.
// Pass CEF's actual user_gesture; never infer it from focus, transition type,
// request initiator, a recent unrelated click, or is_redirect. No default grant.
// Gestureless redirects fail closed. IO callers are rejected without CEF reads.
// Captures the exact source on UI, then defers the modal using owned snapshots.
void RootedRequestExternalProtocol(HWND owner, int64_t tab_id,
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    const std::string& url, bool user_gesture);

// IO safe; navigation only and DENY ONLY. Do not read RootedShell or mutable
// ContentClient owner/tab fields on IO. No gesture can be minted by this hook.
CefRefPtr<CefResourceRequestHandler> RootedExternalProtocolHandler(
    CefRefPtr<CefRequest> request, bool is_navigation);
