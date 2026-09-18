#pragma once

#include <string>

#include "include/cef_request.h"
#include "include/cef_values.h"
#include "include/wrapper/cef_message_router.h"

void RootedModulesInitialize(const std::wstring& profile_dir);
void RootedModulesStartHost();
void RootedModulesRestartHost();
void RootedModulesShutdown();

std::string RootedModulesListJson(bool include_code = false);

bool RootedModulesAuthorize(const std::string& module_id,
                            const std::string& method,
                            std::string* reason = nullptr);
int RootedModulesAttachedTab(const std::string& module_id);
void RootedModulesSetAttachedTab(const std::string& module_id, int tab_id);

// Called by Shields only after the native filter verdict is allow.
bool RootedModulesIntercept(CefRefPtr<CefRequest> request);

void RootedModulesHostState(const std::string& module_id,
                            const std::string& state,
                            const std::string& detail);

// Internal authenticated module-host RPC extension dispatcher.
bool RootedModulesRpc(const std::string& module_id,
                      const std::string& method,
                      CefRefPtr<CefDictionaryValue> params,
                      std::string* result_json,
                      int* error_code,
                      std::string* error_message);

bool RootedModulesUiQuery(
    CefRefPtr<CefDictionaryValue> request,
    CefRefPtr<CefMessageRouterBrowserSide::Callback> callback);

std::string RootedSkillsListJson();

// AI module tools. Create/write always require explicit native confirmation
// and commit through a validated staging directory as disabled + untrusted.
bool RootedModulesAiTool(const std::string& operation,
                         CefRefPtr<CefDictionaryValue> args,
                         std::string* result_json,
                         int* error_code,
                         std::string* error_message);
