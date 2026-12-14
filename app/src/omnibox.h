#pragma once
#include "shell.h"
// Chrome-only IPC and one reusable, focusless CEF suggestion surface per window.
bool RootedOmniboxQuery(RootedShell*,CefRefPtr<CefBrowser>,CefRefPtr<CefFrame>,CefRefPtr<CefDictionaryValue>,CefRefPtr<CefMessageRouterBrowserSide::Callback>);
void RootedOmniboxHide(RootedShell*,bool immediate=true);
void RootedOmniboxLayout(RootedShell*);
void RootedOmniboxTick(RootedShell*);
void RootedOmniboxShutdown(RootedShell*);
void RootedOmniboxSettingsChanged(RootedShell*,const std::string& event);
// «Фон в области вкладок»: active page kind for the suggestion card (sent only on change).
void RootedOmniboxPageKind(RootedShell*,const std::string& kind);
