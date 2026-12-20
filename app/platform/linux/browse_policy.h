#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "browse_keys.h"
#include "chrome_dock.h"
#include "browse_restore.h"
#include "include/cef_values.h"
#include "browse_shields.h"
#include "tab_model/tab_protocol.h"

namespace rooted::linux_pilot {

// No page value is inferred from the command payload.
enum class Surface {
  Web, Chrome, NewTab, History, Bookmarks, Suggestions, Downloads, DownloadCard, MainMenu, Settings, Design, Shields,
  PageError, CloseConfirm, Welcome, Session, Import, Chat
};
enum class LibraryChange { History, Bookmarks };
// Re-read through the ordinary page-specific query gate. No records or URLs
// are embedded in the notification and no renderer may issue it as a command.
inline constexpr char kLibraryChanged[] = R"({"type":"libraryChanged"})";
using Dict = CefRefPtr<CefDictionaryValue>;
using Files = std::map<std::string, std::string>;
inline constexpr int kChromeHeight = 90;  // app/ui-source/chrome.css: 34 + 30 + 26
inline constexpr size_t kMaxQuery = 65536;

const char* Document(Surface surface, bool private_window = false);
Surface LocalDocument(const std::string& url);
const char* AssetMime(Surface surface, const std::string& file);
const std::vector<std::string>& BrowseFiles();
// A separate bundle, opened only for explicit echo or manual review.
// Private and subsequent windows never inherit this grant.
const std::vector<std::string>& ChatFiles();
bool PrepareChatFiles(Files& chat, const Files& base, bool manual = false);
// Validate the actual generated templates and bind only the in-memory copy.
bool PrepareBrowseFiles(Files& files, const std::string& locale);
// Change the initial language in an isolated copy of the validated bundle.
// No file is reopened after the user finishes the welcome wizard.
bool SetPreparedLocale(Files& files, const std::string& locale);
std::string SafeTitle(const CefString& title);
std::optional<std::string> HttpURL(const std::string& input);
// A prebuilt search URL must still match the confirmed session provider
// when the action reaches the UI thread. Literal addresses have no tag.
std::optional<std::string> BrowseTarget(std::string input, const std::string& engine,
                                        const std::string& search_engine = {});
// A user-selected search is always a bounded query, never a URL to visit.
std::optional<std::string> SearchSelectionTarget(const std::string& input, const std::string& engine);
bool CanQuery(Surface surface, bool owned, bool current_main, bool persistent,
              const std::string& url, size_t size, bool private_window = false,
              bool local_profile = false, bool chat_enabled = false);
Dict BrowseCommand(Surface surface, const CefString& request, bool local_profile = false,
                   bool chat_enabled = false);
// Only fixed destinations. No general navigation, tab model, user data
// or download management commands are accepted from the application menu.
std::optional<BrowseKey> MenuShortcut(Dict object);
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
  bool library_dirty = false;  // deferred while this local tab is inactive
  bool direct_get = false;  // only set by a matching successful OnLoadEnd
  // Never serialize the one-step Home return to the strip, disk or start view.
  std::string previous_get;
  std::string shields_host;  // Only for the local protection tab. No path or query.
  // Native only; a session placeholder is a local document, not a site.
  std::string deferred_get;
  bool ForgetDeferred(const std::string& removed = {});
  std::optional<std::string> SnapshotTarget(const std::string& frame, bool busy,
        const std::string& visible = {}, const std::string& original = {},
        int status = 0, bool has_post_data = true) const;
  bool CanGoHome(const std::string& frame, const std::string& visible,
                 const std::string& original, int status, bool has_post_data) const;
  bool ForgetReturn(const std::string& removed = {});
  std::optional<std::string> TakeReturn();
};

struct BookmarkInput;

// Never supplied by a renderer. Tab IDs are unique for all windows in the
// workspace. Recheck the main frame and active tab after every prompt.
struct LocalSource {
  TabId tab = 0;
  std::string frame;
  bool valid() const { return tab > 0 && !frame.empty(); }
  bool Is(const LocalSource& other) const { return tab == other.tab && frame == other.frame; }
};
using ImportSource = LocalSource;
struct ImportTicket {
  ImportSource source;
  int number = 0;
};

// Only the originating native window holds this exact object. The renderer
// sees a one-use number and a count, never the collection or the source.
struct BookmarkClearTicket {
  LocalSource source;
  int number;
  size_t count;
};
using ClearRequest = std::shared_ptr<const BookmarkClearTicket>;
using ClearTime = std::chrono::steady_clock::time_point;

struct Site {
  std::string url;
  std::string title;
  std::int64_t at;
  unsigned visits;
};

// A shared lifetime counter, NOT a registry of other windows, URLs or sessions.
// Control and network clients may finish draining after their window disappears.
// Quit once and only once, after all ordinary and private clients have drained.
class WindowLifetime {
 public:
  using Id = std::uint64_t;
  explicit WindowLifetime(bool& opened) : opened_(opened) {}
  Id Register(bool private_window);
  void Ready(Id id);
  void Failed(Id id);
  bool BeginClose(Id id);  // last ordinary window, before asynchronous teardown
  bool Drained(Id id);
  size_t live() const { return windows_.size(); }
 private:
  std::map<Id, bool> windows_;  // true for private, which never authorizes a profile write
  std::set<Id> closing_;
  Id next_ = 0;
  bool& opened_;
  bool failed_ = false;
};

// Ordinary windows within a process share these values. The default is ephemeral.
// Private windows each get a fresh session. Only the main process may opt into
// loading/writing the bounded local schema for the ordinary session.
// No page can turn this on, choose a file, import credentials or save cookies.
class BrowseSession {
 public:
  explicit BrowseSession(std::string locale);
  BrowseSession(const BrowseSession&) = delete;
  BrowseSession& operator=(const BrowseSession&) = delete;
  BrowseSession(BrowseSession&&) = default;
  BrowseSession& operator=(BrowseSession&&) = default;
  std::shared_ptr<BrowseSession> NewPrivateSession() const;
  // Startup gate only. Never allow any tab, site or private workspace to
  // create this surface. The draft isn't a settings or profile transaction.
  bool BeginWelcome(bool requested, bool fresh, bool explicit_locale);
  bool pending_welcome() const { return welcome_ == Welcome::Language || welcome_ == Welcome::Theme; }
  bool cancelled_welcome() const { return welcome_ == Welcome::Cancelled; }
  void CancelWelcome();
  std::optional<std::string> WelcomeQuery(const CefString& raw, bool active);
  // One outstanding request per collection, including each private session.
  ClearRequest BeginBookmarkClear(const LocalSource& source, ClearTime now);
  bool PendingBookmarkClear(const ClearRequest& request, ClearTime now) const;
  bool PresentBookmarkClear(const ClearRequest& request, ClearTime now);
  bool ConfirmBookmarkClear(const ClearRequest& request, ClearTime now);
  bool CancelBookmarkClear(const ClearRequest& request);
  // At most one manually initiated import in the ordinary local profile.
  // No file path, HTML, renderer-provided URL or title enters this protocol.
  std::optional<ImportTicket> BeginImport(const ImportSource& source);
  bool PickerAllowed(const ImportSource& source) const;
  bool ImportPending(const ImportTicket& ticket) const;
  bool BeginRead(const ImportTicket& ticket);
  bool PreviewImport(const ImportTicket& ticket, const BookmarkInput* input);
  std::optional<std::string> ImportStatus(const ImportSource& source);
  std::optional<size_t> ConfirmImport(const ImportTicket& ticket);
  bool CancelImport(const ImportTicket& ticket);
  void LeaveImport(TabId tab);
  // Opt-in --remember-tabs. No profile reads or disk access in a view.
  bool LoadSession(const std::string& json);
  RestorePlan& restore() { return restore_; }
  const RestorePlan& restore() const { return restore_; }
  bool WillSaveSession() const;
  bool DeferredAvailable(const WebTab& tab) const;
  std::optional<std::string> EncodeSession() const;
  std::optional<std::string> SessionInfo(TabId ticket, const WebTab* placeholder = nullptr) const;
  std::optional<std::string> SelectSaved(const SavedSelection& selection, const WebTab& tab) const;
  bool private_window() const { return private_window_; }
  const std::string& locale() const { return locale_; }
  const std::string& engine() const { return engine_; }
  const std::string& ui_scale() const { return ui_scale_; }
  LastTab last_tab_close() const { return last_tab_close_; }
  const std::string& theme() const { return theme_; }
  const std::string& accent() const { return accent_; }
  bool show_bar() const { return show_bar_; }
  void ToggleBar() { show_bar_ = !show_bar_; }
  bool local_profile() const { return local_profile_; }
  std::shared_ptr<BrowseShields> shields() const { return shields_; }
  // Empty input denotes a new store; a real empty file is rejected by ProfileStore.
  // Invalid input never modifies live state. A command-line locale takes priority.
  bool LoadProfile(const std::string& json, bool keep_locale, bool keep_site_data = false);
  bool keep_site_data() const { return local_profile_ && !private_window_ && keep_site_data_; }
  std::optional<std::string> EncodeProfile() const;
  // Independently validated sidecar. The main v1 profile stays readable by
  // older builds. Only a changed, previously validated session can encode it.
  bool LoadAppearance(const std::string& json);
  bool local_appearance() const { return local_profile_ && !private_window_ && !initial_theme_.empty(); }
  bool appearance_changed() const {
    return local_appearance() && (theme_ != initial_theme_ || accent_ != initial_accent_);
  }
  std::optional<std::string> EncodeAppearance() const;
  // Do not change the v1 colours file: older builds still read it on rollback.
  ChromeDock chrome_dock() const { return chrome_dock_; }
  bool LoadChromeDock(const std::string& json);
  bool local_chrome_dock() const { return initial_dock_.has_value(); }
  bool chrome_dock_changed() const { return initial_dock_ && *initial_dock_ != chrome_dock_; }
  std::optional<std::string> EncodeChromeDock() const;
  // A second, optional file. Never save over an unsupported or unread file.
  bool LoadUiPrefs(const std::string& json);
  bool local_ui_prefs() const { return local_profile_ && !private_window_ && !initial_scale_.empty(); }
  bool ui_prefs_changed() const {
    return local_ui_prefs() && (ui_scale_ != initial_scale_ || last_tab_close_ != initial_last_);
  }
  std::optional<std::string> EncodeUiPrefs() const;
  bool Visit(const std::string& url, const std::string& title, std::int64_t now);
  bool MayNotify(const BrowseSession& recipient, Surface page, LibraryChange change) const;
  bool Starred(const std::string& url) const;
  std::string Settings(bool event = false) const;
  std::string Snapshot(const TabModel& model, const std::map<TabId, WebTab>& state,
                       bool can_create = true) const;
  // Nullopt = not a session operation. The caller handles navigation and
  // window/tab commands separately, after validating the sender and shape.
  std::optional<std::string> Query(Dict request, bool& changed,
                                   const std::string& omit_from_start = {});

 private:
  enum class ImportPhase { Idle, Choosing, Reading, Preview, Presented, Failed };
  struct ImportState {
    ImportTicket ticket;
    ImportPhase phase = ImportPhase::Idle;
    std::vector<Site> rows;
    size_t skipped = 0, duplicates = 0, excess = 0;
  } import_;
  int import_serial_ = 0;
  struct ClearState {
    ClearRequest request;
    ClearTime started;
    std::vector<Site> snapshot;
    bool presented = false;
  } clear_;
  int clear_serial_ = 0;
  void BookmarksChanged();

  RestorePlan restore_;
  // Up to kTabLimit URLs. Revoked on history removal/eviction; revisiting
  // the same URL later cannot recreate a grant for a forgotten card.
  std::set<std::string> deferred_grants_;
  enum class Welcome { Off, Language, Theme, Done, Cancelled };
  Welcome welcome_ = Welcome::Off;
  int welcome_revision_ = 1;
  std::string draft_locale_;
  Dict Design() const;
  std::string initial_theme_, initial_accent_;
  std::string theme_ = "dark";
  std::string accent_ = "mint";
  ChromeDock chrome_dock_ = ChromeDock::Top;
  std::optional<ChromeDock> initial_dock_;
  int design_revision_ = 1;
  std::string locale_;
  std::string engine_ = "ddg";
  bool ui_prefs_attempted_ = false;
  std::string initial_scale_;
  LastTab initial_last_ = LastTab::Confirm;
  std::string ui_scale_ = "auto";  // not an OS or website zoom preference
  LastTab last_tab_close_ = LastTab::Confirm;
  bool show_bar_ = true;
  std::shared_ptr<BrowseShields> shields_ = std::make_shared<BrowseShields>();
  bool local_profile_ = false;
  bool keep_site_data_ = false;  // CLI consent, never loaded from state.json
  bool private_window_ = false;
  std::vector<Site> history_;
  std::vector<Site> bookmarks_;
};

}  // namespace rooted::linux_pilot
