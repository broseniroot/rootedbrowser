#pragma once
#include <string>
class RootedShell;
#include "include/cef_frame.h"
#include "include/cef_request.h"
#include "include/cef_values.h"
#include "include/cef_browser.h"
#include "include/cef_request.h"
#include "include/wrapper/cef_message_router.h"

void RootedModuleV2Initialize();
void RootedModuleV2Shutdown();
void RootedModuleV2Remove(const std::string& module_id,const std::string& reason);
bool RootedModuleV2Rpc(const std::string& module_id,const std::string& method,CefRefPtr<CefDictionaryValue> params,std::string* result,std::string* error);
bool RootedModuleV2ExternalRpc(const std::string& method,CefRefPtr<CefDictionaryValue> params,std::string* result,std::string* error);
void RootedModuleV2InjectFrame(CefRefPtr<CefFrame> frame);
void RootedModuleV2Emit(const std::string& event,CefRefPtr<CefDictionaryValue> payload);
std::string RootedModuleV2OverridesJson(const std::string& module_id="");
int RootedModuleV2OverrideCount(const std::string& module_id="");
void RootedModuleV2RevertAll();
// Ephemeral overlays only; never merged into or persisted with design.json.
std::string RootedModuleV2DesignJson();

bool RootedModuleV2MediaReport(RootedShell*,CefRefPtr<CefBrowser>,CefRefPtr<CefDictionaryValue>,CefRefPtr<CefMessageRouterBrowserSide::Callback>);
// respond receives the first matching action:"respond" spec (served by GetResourceHandler).
bool RootedModuleV2BeforeRequest(CefRefPtr<CefRequest>,std::string*,bool*,CefRefPtr<CefDictionaryValue>* respond=nullptr);

// Read-only DOM outline of an internal page, pushed by common.js so modules
// and tools can inspect (never script) the surface they decorate.
void RootedModuleV2StoreSnapshot(const std::string& page,const std::string& snapshot);
// Re-evaluates system.watch subscriptions and emits system.changed.
void RootedModuleV2SystemChanged();

