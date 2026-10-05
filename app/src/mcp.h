#pragma once
// BUGS-r8955 §17: MCP servers for the AI chat only (not Automation API, not
// modules). Native owns processes/HTTP sessions and the DPAPI-encrypted
// config; secrets never reach the page or the model.
#include <string>
#include "include/cef_values.h"
#include "include/wrapper/cef_message_router.h"

// Handles every "mcp*" command. |from_ai| marks the native AI panel
// (ai.html); |from_settings| the settings page. Returns false if |cmd| is not
// an MCP command.
bool RootedMcpQuery(const std::string& cmd, CefRefPtr<CefDictionaryValue> d,
                    CefRefPtr<CefMessageRouterBrowserSide::Callback> cb,
                    bool from_ai, bool from_settings);
// Kills every MCP child process and wakes waiting requests (before AiShutdown).
void RootedMcpShutdown();
// Lists an archive with the system tar.exe (no extraction). |error| may be
// set with a true return when tar reports a non-zero exit code.
bool RootedArchiveListing(const std::wstring& archive, std::string* listing,
                          std::string* error);
// Replaces invalid UTF-8 / control bytes so a JSON reply stays valid.
std::string RootedCleanUtf8(const std::string& text);
