#pragma once
// ROOTED Ф4 — Shields settings + counters.
//
// Also CEF-independent: the glue (src/shields.cc) owns one instance, guards it
// with a shared_mutex and persists Serialize() into the profile directory.
// Per-site overrides are keyed by registrable domain, so a toggle set on
// news.example.com also covers example.com and its other subdomains.
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "filter/filter_engine.h"

namespace rooted::filter {

struct Toggles {
  bool shields = true;        // master switch for this scope
  bool ads = true;            // ad lists
  bool trackers = true;       // tracker + telemetry lists
  bool cosmetic = true;       // element hiding
  bool https_only = true;     // upgrade http:// navigations
  bool strip_params = true;   // drop utm_/fbclid/yclid...
  bool trim_referrer = true;  // cross-site referrer -> origin
};

struct Counters {
  uint64_t ads = 0;
  uint64_t trackers = 0;
  uint64_t telemetry = 0;
  uint64_t params = 0;
  uint64_t upgrades = 0;

  uint64_t blocked() const { return ads + trackers + telemetry; }
  uint64_t total() const { return blocked() + params + upgrades; }
};

class ShieldsState {
 public:
  const Toggles& global() const { return global_; }
  void SetGlobal(const Toggles& toggles) { global_ = toggles; }

  // |key| is one of shields/ads/trackers/cosmetic/https/params/referrer.
  // Empty |host| edits the global defaults. Returns false for unknown keys.
  bool SetKey(const std::string& key, bool value, const std::string& host);

  bool HasSite(const std::string& host) const;
  Toggles ForHost(const std::string& host) const;
  void SetSite(const std::string& host, const Toggles& toggles);
  void ClearSite(const std::string& host);
  std::vector<std::pair<std::string, Toggles>> sites() const;

  void CountBlock(const std::string& host, Category category);
  void CountParams(const std::string& host, uint64_t count);
  void CountUpgrade(const std::string& host);
  void ResetSession();

  Counters SessionFor(const std::string& host) const;
  Counters SessionTotal() const { return session_total_; }
  Counters Lifetime() const { return lifetime_; }

  // Compact line format written to <profile>\filters\shields.cfg.
  std::string Serialize() const;
  bool Deserialize(const std::string& text);

  // Payload for rooted://shields; |lists| is a JSON fragment describing the
  // loaded filter lists (see src/shields.cc).
  std::string StateJson(const std::string& page_url,
                        const std::string& lists_json) const;

  static std::string JsonEscape(const std::string& text);

 private:
  Toggles global_;
  std::map<std::string, Toggles> sites_;
  std::map<std::string, Counters> session_;
  Counters session_total_;
  Counters lifetime_;
};

}  // namespace rooted::filter
