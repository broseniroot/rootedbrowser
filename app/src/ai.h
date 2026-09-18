#pragma once
#include <string>
#include <functional>
#include "include/cef_browser.h"
#include "include/wrapper/cef_message_router.h"
class RootedShell;
using AiCallback = CefMessageRouterBrowserSide::Callback;
bool RootedTrustedPage(const std::string& url);
void FetchRootedFavicon(RootedShell*, int64_t, CefRefPtr<CefBrowser>, const std::string&);
void AiDispatch(RootedShell*, CefRefPtr<CefDictionaryValue>, CefRefPtr<AiCallback>);
void AiDispatchAutomation(RootedShell*, CefRefPtr<CefDictionaryValue>,
                          CefRefPtr<AiCallback>);
void AiCancel(RootedShell*);
void AiShutdown();
bool HandleAIChats(CefRefPtr<CefDictionaryValue>,CefRefPtr<AiCallback>,RootedShell*);
void CancelChatSearch(RootedShell*);

// Release per-tab DevTools subscriptions before browser destruction.
void AiTabClosing(int browserId);

void AiBeginShutdown();

void AiWindowOpened();

// Workers are reaped on the UI thread; shutdown still joins all live work.
void AiRunWorker(std::function<void()> work);
bool HandleAIUsage(CefRefPtr<CefDictionaryValue>,CefRefPtr<AiCallback>);

// Module API: ai.model.list without secrets (ids, provider, kind).
std::string RootedAiModelsJson();

