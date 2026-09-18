#pragma once

#include <string>

class RootedShell;

#include "include/cef_command_line.h"
#include "include/cef_values.h"
#include "include/wrapper/cef_message_router.h"

// Phase 6 loopback Automation API. The public listener is permission-gated by
// the user setting; the trusted module host uses the same listener with a
// per-launch nonce that never enters module JavaScript.
void RootedAutomationConfigureCommandLine(
    CefRefPtr<CefCommandLine> command_line);
bool RootedAutomationInitialize();
void RootedAutomationShutdown();

int RootedAutomationPort();
int RootedAutomationCdpPort();
bool RootedAutomationExternalEnabled();
bool RootedAutomationExternalV2Enabled();
int RootedAutomationClientCount();
std::string RootedAutomationTokenForHost();
std::string RootedAutomationModuleNonce();
std::wstring RootedAutomationProfileDir();

// Browser-owned settings and generated API catalog exposed only to trusted
// rooted:// pages through the existing message router.
bool RootedAutomationUiQuery(
    RootedShell* shell,
    CefRefPtr<CefDictionaryValue> request,
    CefRefPtr<CefMessageRouterBrowserSide::Callback> callback);
std::string RootedAutomationSettingsJson(bool include_token);
std::string RootedAutomationCatalogJson();

// Push events are safe from CEF UI/IO threads. Payload must be a JSON object;
// invalid input is replaced with an empty object and never reaches clients.
void RootedAutomationEmit(const std::string& name,
                          const std::string& payload_json);

// Relaunches the browser after a CDP setting change. Called only from the
// explicit button on rooted://automation.
bool RootedAutomationRestart(std::string* error);

void RootedAutomationRequestHostShutdown();
