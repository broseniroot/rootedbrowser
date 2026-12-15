#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "browse_policy.h"
#include "download_path.h"
#include "include/cef_browser.h"
#include "include/cef_download_handler.h"

namespace rooted::linux_pilot {

// UI-thread only. One collection per Workspace, never global. A private window
// has its own instance. No download list, URL or path is part of ProfileStore.
class BrowseDownloads final : public std::enable_shared_from_this<BrowseDownloads> {
 public:
  using Clock = std::chrono::steady_clock;
  using Dialog = CefRefPtr<CefRunFileDialogCallback>;
  using Item = CefRefPtr<CefDownloadItem>;
  using Control = CefRefPtr<CefDownloadItemCallback>;
  using Decision = CefRefPtr<CefBeforeDownloadCallback>;
  using Choose = std::function<void(const std::string&, Dialog)>;
  using Notify = std::function<void(TabId, const std::string&, bool)>;
  explicit BrowseDownloads(Notify notify);
  ~BrowseDownloads();
  BrowseDownloads(const BrowseDownloads&) = delete;
  BrowseDownloads& operator=(const BrowseDownloads&) = delete;

  // Called only on CEF's CanDownload path for a live foreground web view.
  // A one-use, short-lived grant is not itself permission to write a file.
  bool Offer(TabId source, const std::string& url, const std::string& method,
             Clock::time_point now = Clock::now());
  bool Before(TabId source, Item item, const CefString& suggested, Decision decision,
              const Choose& choose, Clock::time_point now = Clock::now());
  void Updated(TabId source, Item item, Control control);
  bool Choosing(TabId source) const;
  // Do not replace a source between CanDownload and the destination picker.
  bool Busy(TabId source, Clock::time_point now = Clock::now()) const;
  // Retiring a CEF source cancels its transfers. With other tabs present
  // keep it visible in the strip; the last tab has a separate close policy.
  // A grant alone cannot pin a tab before any actual download exists.
  bool KeepSourceOnClose(TabId source, size_t tab_count) const {
    return source > 0 && tab_count > 1 && !ActiveFor({source}).empty();
  }
  void Leave(TabId source);   // switched away before a picker returned
  void Detach(TabId source);  // source tab closed
  std::optional<std::string> Query(Dict command);
  size_t Active() const;
  // Native close checks need the identities that would be interrupted
  // by this window's Detach calls, not a workspace-wide transfer total.
  std::vector<int> ActiveFor(const std::vector<TabId>& sources) const;

 private:
  struct Permit {
    TabId source;
    std::string url;
    Clock::time_point until;
    std::optional<std::uint32_t> native;
    Control early;
  };
  struct Entry {
    int id = 0;
    TabId source = 0;
    std::uint32_t native = 0;
    std::string name;
    std::string state = "start";
    std::string reason;
    std::int64_t received = 0;
    std::int64_t total = 0;
    std::int64_t speed = 0;
    std::int64_t at = 0;
    int percent = -1;
    bool cancelling = false;
    bool terminal = false;
    Decision decision;
    Control control;
    std::unique_ptr<DownloadTarget> target;
  };
  bool Matches(TabId source, Item item) const;
  void Selected(int id, const std::vector<CefString>& paths);
  Dict Row(const Entry& entry) const;
  void Emit(const Entry& entry, bool reveal = false);
  void Refresh();
  void Finish(Entry& entry, const std::string& state, const std::string& reason,
              bool cancel = false);
  void Trim();

  Notify notify_;
  std::optional<Permit> permit_;
  std::map<int, Entry> records_;
  int pending_ = 0;
  int serial_ = 0;
};

}  // namespace rooted::linux_pilot
