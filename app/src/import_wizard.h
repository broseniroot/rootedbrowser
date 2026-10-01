#pragma once
#include <windows.h>
#include <functional>
#include <memory>
#include <string>
#include "include/cef_values.h"

struct RootedImportOperation;
using RootedImportHandle = std::shared_ptr<RootedImportOperation>;
using RootedImportCompletion = std::function<void(const std::string& report_json)>;

// Start/report on TID_UI. Completion is asynchronous, exactly once on TID_UI
// while the CEF event loop is alive, including cancellation and partial failure.
// Scan and run perform source reads/decryption on TID_FILE_USER_BLOCKING.
// Run copies profile/type selections before returning; scan IDs are generation-bound.
// A null handle means wrong start thread or empty completion; no callback is queued.
// Round 8: PNG data URI of the shell icon for a file type (by extension, so it
// also works for deleted downloads; real file for .exe/.ico/.lnk). TID_UI.
std::string RootedFileIconDataUri(const std::wstring& path);
RootedImportHandle RootedImportScanJson(RootedImportCompletion completion);
RootedImportHandle RootedImportRun(CefRefPtr<CefDictionaryValue> request,
                                  RootedImportCompletion completion);
// Thread-safe, cooperative, no rollback. In-flight SetCookie callbacks are drained
// and FlushStore completes before the final report. Retain handles until completion.
void RootedImportCancel(const RootedImportHandle& run);
// TID_UI only; contains counters/status/errors, never cookie/password contents.
std::string RootedImportReport(const RootedImportHandle& run);

// Shell integration (trusted app-page queries only):
// importScan -> RootedImportScanJson(completion); importRun -> RootedImportRun(dict, completion).
// Retain query handles by (browser_id, query_id), return true from OnQuery immediately,
// and call Success(report_json) ONLY from completion. Notify bookmarks there, even
// after partial cancellation. OnQueryCanceled/browser teardown: cancel the matching
// handle and suppress delivery to the dead query. Completion removes the query entry.
// Also retain the browser's latest importRun handle AFTER completion for status
// recovery following a JS timeout. Never replace an unfinished current run.
// importCancel -> cancel that browser's run; Success("{\"cancelRequested\":true}").
// importStatus -> Success(RootedImportReport(that browser's latest run)).
// Reject cancel/status with no owned handle; neither command starts an import.
// Cancellation acknowledgement is NOT completion. Do not capture raw shell pointers;
// use a lifetime/query guard. Cancel/drain outstanding handles before CefShutdown.
// Native file picker only is modal. A query/lifetime guard is rechecked after
// Show; bounded HTML reading/parsing runs on the worker and uses the same
// cancellation, status and completion contract as profile imports.
RootedImportHandle RootedImportBookmarksHtml(HWND owner, RootedImportCompletion completion,
                                           std::function<bool()> still_current);

// Native file picker + worker parsing/decryption, same cancellation/flush contract.
// cookies: encrypted browser-API export (including source v20 records).
// passwords: the source browser's user-exported CSV. Explicit consent required.
RootedImportHandle RootedImportExternalFile(HWND owner, CefRefPtr<CefDictionaryValue> request,
    RootedImportCompletion completion, std::function<bool()> still_current);
