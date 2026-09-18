#pragma once

#include <windows.h>
#include <functional>
#include <string>

#include "include/cef_browser.h"
#include "include/cef_frame.h"
#include "include/cef_process_message.h"
#include "include/cef_request.h"
#include "include/cef_v8.h"
#include "include/wrapper/cef_message_router.h"

// Browser-process, CEF UI thread. Dispatch BEFORE generic command/API routing.
// The caller supplies the real chrome identity and a live active-user-tab
// resolver (never AI, modules, hidden browsers, or a renderer-supplied ID).
// get_active must remain safe during a nested native confirmation message loop;
// it is called synchronously and is NOT retained after this call.
// All recognized password* commands are consumed, including denied requests.
//
// Manager page (active trusted main frame only): passwordSites/passwordUnlockSite,
// then passwordReveal/passwordCopy/passwordRemove with a short-lived device-auth
// session and record revision. Manual passwordAdd/passwordEdit are disabled.
// Native chrome main frame: passwordMatches returns metadata, origin, targetFrame;
// passwordFill accepts id/revision and optional targetFrame. The target is an
// exact live HTTP(S) frame of the active user browser, never an arbitrary browser.
// gesture:true is not authorization: fill requires native user confirmation;
// manager account access requires Windows device authentication.
bool RootedPasswordManagerQuery(
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    CefRefPtr<CefDictionaryValue> request,
    CefRefPtr<CefMessageRouterBrowserSide::Callback> callback,
    HWND owner, bool source_is_chrome,
    const std::function<CefRefPtr<CefBrowser>()>& get_active);

// Content client's OnProcessMessageReceived, BEFORE any generic IPC dispatch.
// Pass an owner-bound live active-user-browser resolver, safe across modal loops.
// These private messages must never be callable through cefQuery, AI tools,
// modules, or automation. Only PID_RENDERER replies to pending random tokens.
bool RootedPasswordManagerBrowserMessage(
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    CefProcessId source, CefRefPtr<CefProcessMessage> message,
    HWND owner, const std::function<CefRefPtr<CefBrowser>()>& get_active);

// Renderer handler: call BEFORE the renderer message router. The prepare/commit
// handshake binds fill to one V8 context, exact frame, origin and full URL.
// No secret is inserted into JavaScript source, exposed to cefQuery, or sent to
// another frame. This hook is REQUIRED: without it fill fails closed by timeout.
bool RootedPasswordManagerRendererMessage(
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    CefProcessId source, CefRefPtr<CefProcessMessage> message);

// Renderer OnContextCreated, before page scripts: install a private, per-frame
// HTTP/HTTPS submit listener. It exposes neither cefQuery nor a global callback.
// Save offers require explicit consent and never prove login success. Only a
// native-validated same-origin POST/redirect chain retains a native candidate;
// no credential is delivered to the destination renderer.
void RootedPasswordManagerContextCreated(CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame, CefRefPtr<CefV8Context> context);
// Renderer OnContextReleased: release any prepared document references.
void RootedPasswordManagerContextReleased(CefRefPtr<CefV8Context> context);
// Refresh the existing document-start closure after native URL/load updates.
// No late injection into page-modifiable JavaScript globals.
void RootedPasswordManagerRefreshRegistration(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame);
// Native OnAddressChange also observes same-document History API transitions.
void RootedPasswordManagerAddressChanged(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, const std::string& url);
// Native callbacks: cancellation remains the default for unrelated navigation.
void RootedPasswordManagerBeforeBrowse(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request, bool redirect, HWND owner, CefRefPtr<CefBrowser> active);
void RootedPasswordManagerLoadFinished(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    int status, const std::function<CefRefPtr<CefBrowser>()>& get_active);
void RootedPasswordManagerLoadingStopped(CefRefPtr<CefBrowser> browser,
    const std::function<CefRefPtr<CefBrowser>()>& get_active);
void RootedPasswordManagerLoadFailed(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, const std::string& url, bool aborted);
// Browser close/tab switch: immediately wipe pending save and fill.
void RootedPasswordManagerCancelForBrowser(int browser_id);

// User-selected native context-menu fallback; uses the same private field checks.
void RootedPasswordManagerRequestSuggestion(HWND owner, CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefBrowser> active, CefRefPtr<CefFrame> requested_frame = nullptr);
