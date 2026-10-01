#pragma once
// Module API extensions (§9): page activity observation, response
// substitution, blocker overrides, popup interception, cookie watches and
// remote notifications. Rules are owned by a module and die with it.
#include <cstdint>
#include <string>
#include "include/cef_browser.h"
#include "include/cef_frame.h"
#include "include/cef_request.h"
#include "include/cef_resource_handler.h"
#include "include/cef_response.h"
#include "include/cef_values.h"
#include "include/wrapper/cef_message_router.h"

class RootedShell;

bool RootedModuleExtRpc(const std::string& module_id, const std::string& method,
                        CefRefPtr<CefDictionaryValue> params, std::string* result,
                        std::string* error);
// Drops every rule of a module; an empty id drops all rules.
void RootedModuleExtRemove(const std::string& module_id);

// {status,statusText,contentType,headers,body|bodyBase64}
bool RootedModuleExtValidResponse(CefRefPtr<CefDictionaryValue> spec, std::string* error);
CefRefPtr<CefResourceHandler> RootedModuleExtResponseHandler(CefRefPtr<CefDictionaryValue> spec);

enum RootedShieldsVerdict { kShieldsNone = 0, kShieldsAllow = 1, kShieldsBlock = 2, kShieldsRespond = 3 };
// blocked_phase=false evaluates when:"always" rules before list matching;
// true evaluates when:"blocked" rules after Shields decided to block.
int RootedModuleExtShieldsDecision(const std::string& url, const std::string& page_host,
                                   const std::string& category, bool blocked_phase,
                                   CefRefPtr<CefDictionaryValue>* response);

// "" (default handling), "block", "tab", "background" or "current". *url may be rewritten.
std::string RootedModuleExtPopupDecision(int64_t opener_tab, const std::string& opener_url,
                                         std::string* url, int disposition, bool user_gesture);

void RootedModuleExtInjectObservers(CefRefPtr<CefFrame> frame);
bool RootedModuleExtPageEvent(RootedShell* shell, CefRefPtr<CefBrowser> browser,
                              CefRefPtr<CefDictionaryValue> request,
                              CefRefPtr<CefMessageRouterBrowserSide::Callback> callback);
bool RootedModuleExtWantsResources();
void RootedModuleExtResource(int64_t tab_id, const std::string& document_url,
                             CefRefPtr<CefRequest> request, CefRefPtr<CefResponse> response,
                             int status, int64_t bytes);
