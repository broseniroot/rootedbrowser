#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "include/cef_values.h"
#include "tab_model/tab_protocol.h"

namespace rooted::linux_pilot {

// No page value is inferred from the command payload.
enum class Surface { Web, Chrome, NewTab, History, Bookmarks, Suggestions };
using Dict = CefRefPtr<CefDictionaryValue>;
using Files = std::map<std::string, std::string>;
inline constexpr int kChromeHeight = 90;  // app/ui-source/chrome.css: 34 + 30 + 26
inline constexpr size_t kMaxQuery = 65536;

const char* Document(Surface surface);
Surface LocalDocument(const std::string& url);
const char* AssetMime(Surface surface, const std::string& file);
const std::vector<std::string>& BrowseFiles();
// Validate the actual generated templates and bind only the in-memory copy.
bool PrepareBrowseFiles(Files& files, const std::string& locale);
std::string SafeTitle(const CefString& title);
std::optional<std::string> HttpURL(const std::string& input);
std::optional<std::string> BrowseTarget(std::string input, const std::string& engine);
bool CanQuery(Surface surface, bool owned, bool current_main, bool persistent,
              const std::string& url, size_t size);
Dict BrowseCommand(Surface surface, const CefString& request);
std::string Json(Dict object);
std::string EventScript(const std::string& json);

struct WebTab {
  Surface surface = Surface::NewTab;
  std::string url;
  std::string title;
  bool loading = false;
  bool failed = false;
  bool back = false;
  bool forward = false;
  bool muted = false;
  bool secure = false;
};

struct Site {
  std::string url;
  std::string title;
  std::int64_t at;
  unsigned visits;
};

// All windows within a process share these values. The default is ephemeral.
// Only the main process may opt into loading/writing the bounded local schema.
// No page can turn this on, choose a file, import credentials or save cookies.
class BrowseSession {
 public:
  explicit BrowseSession(std::string locale);
  const std::string& locale() const { return locale_; }
  const std::string& engine() const { return engine_; }
  bool show_bar() const { return show_bar_; }
  void ToggleBar() { show_bar_ = !show_bar_; }
  bool local_profile() const { return local_profile_; }
  // Empty input denotes a new store; a real empty file is rejected by ProfileStore.
  // Invalid input never modifies live state. A command-line locale takes priority.
  bool LoadProfile(const std::string& json, bool keep_locale);
  std::optional<std::string> EncodeProfile() const;
  void Visit(const std::string& url, const std::string& title, std::int64_t now);
  bool Starred(const std::string& url) const;
  std::string Snapshot(const TabModel& model, const std::map<TabId, WebTab>& state,
                       bool can_create = true) const;
  // Nullopt = not a session operation. The caller handles navigation and
  // window/tab commands separately, after validating the sender and shape.
  std::optional<std::string> Query(Dict request, bool& changed);

 private:
  std::string locale_;
  std::string engine_ = "ddg";
  bool show_bar_ = true;
  bool local_profile_ = false;
  std::vector<Site> history_;
  std::vector<Site> bookmarks_;
};

}  // namespace rooted::linux_pilot
