#pragma once

#include <string>
#include <vector>

// Phase 2 storage: browsing history + bookmarks, persisted as JSON files in
// the profile dir (%LOCALAPPDATA%\Rooted). State lives in memory after the
// first lazy load; every mutation rewrites its file. All calls must run on
// the CEF UI thread (OnQuery / client callbacks). The API is intentionally
// narrow so the JSON backend can later be swapped for SQLite (TODO Ф2) or a
// DPAPI-protected password store without touching callers.
// Audio visualizer style id (Settings «Вид визуализации»): built-ins
// bars/wave/dots/line, "theme" (taken from --rooted-audio-viz-style) or a
// module-registered id matching /^[a-z0-9][a-z0-9_-]{0,31}$/.
// Visualizer frequency order / fade mode and last-tab-close behaviour
// (Settings «Порядок частот», «Затухание», «Закрытие последней вкладки»).
// Orders: inner/outer/ltr/rtl/center (bass in the middle of each block);
// fades: out/in/none/mid/ends/level (by loudness).
// Unknown values fall back to the defaults.
inline std::string RootedAudioVizOrderId(const std::string& v) {
  return (v == "outer" || v == "ltr" || v == "rtl" || v == "center") ? v : std::string("inner");
}
inline std::string RootedAudioVizFadeId(const std::string& v) {
  return (v == "in" || v == "none" || v == "mid" || v == "ends" || v == "level") ? v : std::string("out");
}
// «Сила затухания», 0…100 % (default 70 = the original look). Returns the
// canonical decimal string; anything else falls back to "70".
inline std::string RootedAudioVizFadeStrength(const std::string& v) {
  if (v.empty() || v.size() > 3) return "70";
  int n = 0;
  for (char c : v) {
    if (c < '0' || c > '9') return "70";
    n = n * 10 + (c - '0');
  }
  return n <= 100 ? std::to_string(n) : std::string("70");
}
// «Скругление» of «Полоски»/«Столбики» (OWNER-REQUESTS-8.9.10.6 §3):
// none/top/both; "" = not set by the user (theme --rooted-audio-viz-round, else none).
inline std::string RootedAudioVizRoundId(const std::string& v) {
  return (v == "none" || v == "top" || v == "both") ? v : std::string();
}
// «Учитывать громкость», 0…100 % (§4); "" = not set (theme
// --rooted-audio-viz-volume, else 0 = the old look). Canonical decimal or "".
inline std::string RootedAudioVizVolume(const std::string& v) {
  if (v.empty() || v.size() > 3) return std::string();
  int n = 0;
  for (char c : v) {
    if (c < '0' || c > '9') return std::string();
    n = n * 10 + (c - '0');
  }
  return n <= 100 ? std::to_string(n) : std::string();
}
inline std::string RootedLastTabCloseMode(const std::string& v) {
  return (v == "close" || v == "keep") ? v : std::string("confirm");
}
inline bool RootedAudioVizStyleId(const std::string& id) {
  if (id.empty() || id.size() > 32) return false;
  for (size_t i = 0; i < id.size(); ++i) {
    const char c = id[i];
    const bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    if (!alnum && (i == 0 || (c != '_' && c != '-'))) return false;
  }
  return true;
}

// AI-CHAT-STYLES-PLAN §4: «Вид ИИ-чата». Keep in sync with AI_STYLES in
// ui-source/build.py (app/tests/ai_styles_offline.py checks both lists).
inline bool RootedAiChatStyleId(const std::string& id) {
  static const char* const kStyles[] = {"base", "glass", "cosmos", "paper", "graphite", "studio", "neon", "editorial"};
  for (const char* s : kStyles) if (id == s) return true;
  return false;
}
// §5.5: quick action cards on the empty chat ("none" = no cards).
inline bool RootedAiQuickActionsValid(const std::string& v) {
  if (v == "none") return true;
  if (v.empty() || v.size() > 200) return false;
  static const char* const kIds[] = {"summary", "translate", "find", "compare", "look", "explain", "skills"};
  size_t start = 0;
  while (start <= v.size()) {
    const size_t end = v.find(',', start);
    const std::string part = v.substr(start, end == std::string::npos ? std::string::npos : end - start);
    bool known = false;
    for (const char* k : kIds) if (part == k) known = true;
    if (!known) return false;
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return true;
}

class RootedStorage {
 public:
  static std::wstring DataDir();
  static int NextDownloadId();
  static void SetDataDir(const std::wstring& dir);  // before first use

  // One history entry per URL; re-visits bump visit_count and last_visit.
  // |fav| is the page icon URL (may be empty, filled later via UpdateFav).
  // rooted:// and empty URLs are ignored.
  static void AddVisit(const std::string& url, const std::string& title,
                       const std::string& fav);
  static void ClearHistory();
  static void RemoveVisit(const std::string& url);
  static void UpdateVisitFav(const std::string& url, const std::string& fav);
  // Update stored title/fav of an entry without touching count/date.
  static void UpdateVisitMeta(const std::string& url, const std::string& title,
                              const std::string& fav);
  static bool MergeImportedVisit(const std::string& url, const std::string& title,
                                 int visit_count, long long last_visit);

  static bool IsBookmarked(const std::string& url);
  static bool RemoveBookmark(const std::string& url);
  // Returns true when the URL is bookmarked after the call.
  static bool ToggleBookmark(const std::string& url, const std::string& title,
                             const std::string& fav);
  static bool AddImportedBookmark(const std::string& url, const std::string& title);
  // Preserved importer API: atomic exact-record merge, never replacement.
  static bool StoreImportedPasswords(const std::string& json);

  struct PasswordMetadata {
    std::string id, url, origin, username, revision;
    long long created = 0, updated = 0;
  };
  // Canonical exact HTTPS origin, including a non-default port; empty if unsafe.
  static std::string PasswordOrigin(const std::string& url);
  // Password methods are browser-process/UI-thread only. Errors fail closed;
  // unreadable or malformed vaults are never treated as empty or overwritten.
  static bool PasswordsJson(const std::string& query, const std::string& origin,
                            std::string* json, std::string* error);
  static bool PasswordMetadataById(const std::string& id, PasswordMetadata* out,
                                   std::string* error);
  // Native manager only: never wire this directly to a generic renderer/AI API.
  // Caller must confirm the gesture, check revision, and wipe the returned buffer.
  static bool PasswordSecret(const std::string& id, const std::string& revision,
                             std::string* secret, std::string* error);
  // Empty id adds; editing requires the current revision. A null password keeps
  // the existing secret, so editing metadata never needs to expose the password.
  static bool SavePassword(const std::string& id, const std::string& revision,
                           const std::string& url, const std::string& username,
                           const std::string* password, std::string* saved_id,
                           std::string* error);
  static bool RemovePassword(const std::string& id, const std::string& revision,
                             std::string* error);

  // Ready-to-send JSON payloads for the rooted://app pages:
  //   {"v":[{"u":..,"t":..,"at":..,"n":..},..]}  /  {"b":[...]}
  // |query| is a case-insensitive substring match over url+title.
  static std::string HistoryJson(const std::string& query, size_t limit);
  static std::string BookmarksJson(const std::string& query);
  // Bare JSON array for the bookmarks bar: [{"u":..,"t":..,"f":..},..]
  static std::string BookmarksArrayJson();
  // Bounded metadata-only snapshot for the omnibox worker: no favicons/secrets.
  static std::string OmniboxSourcesJson();
  // {"top":[{"u","t","n","f"},..],"stats":{"sites":N,"bookmarks":M}}
  // top = most visited (visit_count desc, recency tiebreak), excludes
  // rooted:// pages; feeds the new-tab tiles.
  static std::string NewtabJson(size_t top_limit);
  // Local icon only; never contact saved sites just to draw the restore banner.
  static std::string CachedFavicon(const std::string& url);
  // Last known page title for a history URL (jump list items), "" if unknown.
  static std::string HistoryTitle(const std::string& url);

  // --- downloads (downloads.json): [{"id":N,"name":..,"path":..,"at":..}] ---
  static void AddDownload(int id, const std::string& name,
                          const std::string& path);
  static void UpsertDownload(int id, const std::string& name,
                             const std::string& path, const std::string& status,
                             long long received = 0, long long total = 0,
                             const std::string& reason = std::string());
  // Original http(s) address; restarted=true also moves the row to "now".
  static void SetDownloadUrl(int id, const std::string& url, bool restarted = false);
  static std::string DownloadUrl(int id);
  // Callers decide activity by the live registry (RootedShell::RemoveDownloadRow).
  static bool RemoveDownload(int id, bool delete_file);
  // keep: ids still downloading right now.
  static void ClearDownloads(bool delete_files, const std::vector<int>& keep = {});
  // [{"id":..,"name":..,"path":..,"at":..},..] newest first.
  static std::string DownloadsJson();
  // Full path for the id, empty when unknown; converts to wide for ShellExecute.
  static std::wstring DownloadPathW(int id);

  // --- settings (settings.json): {"search":"ddg","showBar":1} ---
  // value is a string; bools are "0"/"1".
  static std::string SettingsJson();      // {"search":..,"showBar":..}
  static void SetSetting(const std::string& key, const std::string& value);
  static std::string Setting(const std::string& key);
  static bool SetAppearance(const std::string& theme,const std::string& accent);
};
