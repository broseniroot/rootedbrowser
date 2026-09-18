#pragma once
// ROOTED Ф4 — CEF glue for the filter core (src/filter/).
//
// Threading: the engine and the settings live behind one shared_mutex.
// Matching happens on the CEF IO thread (OnBeforeResourceLoad), settings and
// list reloads on the UI thread, so every access below takes the lock.
#include <string>

#include "ai.h"  // AiCallback

#include "include/cef_browser.h"
#include "include/cef_frame.h"
#include "include/cef_request.h"
#include "include/cef_resource_request_handler.h"
#include "include/cef_values.h"

class RootedShell;

// Loads settings + filter lists. Call once on the UI thread after
// RootedStorage::SetDataDir().
void RootedShieldsInit();

// ContentClient::GetResourceRequestHandler hook. Returns nullptr when shields
// are off for this site, which keeps CEF's default handling.
CefRefPtr<CefResourceRequestHandler> RootedShieldsHandler(
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request,
    bool is_navigation,
    bool is_download,
    RootedShell* shell,
    int64_t tab_id);

// Injects the cosmetic stylesheet for the frame's host. Call from OnLoadEnd.
void RootedShieldsInjectCosmetics(CefRefPtr<CefFrame> frame);

// If |failed_url| is an https URL we upgraded ourselves, remember the failure
// and reload the original http URL. Returns true when the retry was started.
bool RootedShieldsHandleLoadError(CefRefPtr<CefFrame> frame,
                                  const std::string& failed_url);

// window.cefQuery() commands: shieldsState, shieldsBadge, shieldsSet,
// shieldsResetSite, shieldsResetCounters, shieldsReloadLists.
// |read_only| rejects mutations (the AI panel may read, never write).
bool RootedShieldsQuery(RootedShell* shell,
                        CefRefPtr<CefDictionaryValue> dict,
                        CefRefPtr<AiCallback> callback,
                        bool read_only);

// Panel payload for rooted://shields.
std::string RootedShieldsStateJson(const std::string& page_url);

// Lifetime blocked count (ads + trackers + telemetry), persisted in
// shields.cfg. Safe to call before RootedShieldsInit() — returns 0.
uint64_t RootedShieldsLifetimeBlocked();
