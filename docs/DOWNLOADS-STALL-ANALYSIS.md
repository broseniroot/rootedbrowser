# Download stalls and recovery

The 8.9.9.4 investigation identified four separate problems. Callbacks depended on the source tab, an interruption was treated as final, relaunch could reach an exiting browser and download state belonged to individual windows. The following behavior describes the 8.9.9.5 changes.

## Ownership and progress

All windows obtain a process-wide registry from DownloadClient::Get(). Closing the visible source tab retains the underlying browser while an active or retryable download needs it. An interrupted download can keep that browser alive until retry, removal or exit.

OnDownloadUpdated records the last time bytes arrived. After 30 seconds without progress the UI offers retry or cancel. Pause and resume use the same registry. A network change can resume progress automatically. Distinguish a silent transfer from an explicit interruption.

## Recovery

Keep the item ID, callback and interruption reason. Network, server, expired URL, disk space, access, file, blocked, shutdown and crash cases require different handling. Try Resume first. If interruption persists for six seconds, or the failure requires a fresh server request, restart with GetOriginalUrl through CefBrowserHost::StartDownload. Preserve the row and destination. Fetching the original URL again allows a service to provide a fresh signed link.

Restart in the original browser context. A normal download can fall back to an active web tab. A private download that lost its original context must not restart in a regular profile. Match the replacement by original URL and test concurrent downloads from the same address.

## Removal and shutdown

RemoveDownloadRow and ClearDownloadRows consult the live registry. Historical rows without live items can be removed. Automation uses the same policy. Persist regular URLs in downloads.json and keep private URLs in memory only.

When closing the final window, warn about unfinished transfers even with a single tab. ShutdownDownloads records cancellation before the exit deadline. A second launch waits up to 30 seconds for an exiting instance. Previous progress or paused rows become interrupted with reason restart. A cross-session retry starts a new transfer.

Run `python app/tests/downloads_stall_offline.py` and `node app/tests/downloads_browser.mjs`. Verify actual transfers separately on Windows, including tab closure, network changes, expired links, retry after restart and the last-window confirmation.

## Historical record

This English edition condenses the engineering notes. The [original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/DOWNLOADS-STALL-ANALYSIS.md) includes the earlier proposals, implementation details and revision history.
