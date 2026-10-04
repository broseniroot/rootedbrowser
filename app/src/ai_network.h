#pragma once
// AI network recorder (docs/PROJECT-STATUS.md §0, 8.9.9.0).
// Per-tab DevTools observer that writes a recording folder per chat:
//   <DataDir>/ai-network/<chatId>/rec-YYYYMMDD-HHMMSS-t<tab>-<n>/
//     index.json, requests.jsonl (one aggregated request per line),
//     raw.jsonl (verbatim CDP events), ws.jsonl (WebSocket/SSE),
//     bodies\<n>.req.txt / <n>.res.txt / <n>.res.bin, har.json (export).
// File names are generated here only; the agent reads by record id + one of
// those names (no paths, no "..") and can never create or modify files.
// All functions run on the CEF UI thread unless noted.
#include <string>
#include "ai.h"

class RootedShell;

// op is one of the net* AI tools (dispatched explicitly from ai.cc Tool()).
void RootedNetTool(RootedShell* shell, const std::string& chatId,
                   const std::string& taskKey, const std::string& op,
                   CefRefPtr<CefDictionaryValue> args, int tabId,
                   CefRefPtr<AiCallback> callback);
// A watch hit for the panel: {type:"aiNetEvent",chatId,watchId,seq,hit}.
// Task-lifetime watches end with their task (panel sends aiNetTaskEnd).
void RootedNetTaskEnded(const std::string& chatId, const std::string& taskKey);
void RootedNetCancelWaits(const std::string& chatId);
void RootedNetTabClosing(int browserId);
// Any thread: stops the chat's recorders on the UI thread, then deletes its folder.
void RootedNetDeleteChat(const std::string& chatId);
void RootedNetShutdown();
// Shared explicit DevTools message id (ai.cc Cdp + recorder), UI thread.
int RootedDevToolsNextId();
