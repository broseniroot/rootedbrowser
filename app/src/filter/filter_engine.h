#pragma once
// ROOTED Phase 4 — FilterEngine: ABP/EasyList network + cosmetic matcher.
//
// Deliberately CEF-independent (STL only) so it can be unit-tested on any
// toolchain; src/shields.cc is the only place that knows about CefRequest.
// All methods are const after AddRules(), so matching can run on the IO
// thread while the owner guards mutations with a lock.
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rooted::filter {

// Mirrors the subset of cef_resource_type_t we can act on.
enum class ResourceType : uint8_t {
  kOther = 0,
  kDocument,
  kSubdocument,
  kScript,
  kStylesheet,
  kImage,
  kMedia,
  kFont,
  kXhr,
  kWebsocket,
  kPing,
  kObject,
  kCount
};

// Which list a rule came from. Users can switch categories independently, so
// the category has to survive parsing.
enum class Category : uint8_t { kAds = 0, kTrackers = 1, kTelemetry = 2, kCount };

struct Request {
  std::string url;           // full request URL
  std::string document_url;  // top-level document URL (third-party + $domain)
  ResourceType type = ResourceType::kOther;
};

struct MatchResult {
  bool blocked = false;
  bool exception = false;  // an @@ rule decided the outcome
  Category category = Category::kAds;
  std::string rule;  // matched rule text, for the panel and logs
};

struct ParseStats {
  size_t network = 0;
  size_t cosmetic = 0;
  size_t skipped = 0;   // unsupported syntax, kept visible instead of silent
  size_t comments = 0;
  size_t duplicates = 0;
};

class FilterEngine {
 public:
  // Parses EasyList-syntax text. Unsupported rules are counted, never guessed.
  ParseStats AddRules(const std::string& text, Category category);
  void Clear();

  size_t network_rules() const { return net_.size(); }
  size_t cosmetic_rules() const { return cosmetic_.size(); }

  // |ads| / |trackers| let a site turn categories off without reparsing.
  MatchResult Match(const Request& request, bool ads, bool trackers) const;

  std::vector<std::string> CosmeticSelectors(const std::string& host,
                                             size_t limit = 3000) const;
  // Ready-to-inject CSS; empty when nothing applies to |host|.
  std::string CosmeticStylesheet(const std::string& host,
                                 size_t limit = 3000) const;

  // --- URL helpers (also used by the request glue) ---
  static std::string SchemeFromUrl(const std::string& url);
  static std::string HostFromUrl(const std::string& url);
  static std::string RegistrableDomain(const std::string& host);
  static bool IsThirdParty(const std::string& host,
                           const std::string& document_host);
  static bool IsTrackingParam(const std::string& name);
  // Removes known campaign/click ids; |removed| gets the count when non-null.
  static std::string StripTrackingParams(const std::string& url,
                                         size_t* removed);
  static bool CanUpgradeToHttps(const std::string& url);
  static std::string UpgradeToHttps(const std::string& url);
  // Cross-site referrers are cut back to their origin; same-site is untouched.
  static std::string TrimReferrer(const std::string& referrer,
                                  const std::string& target_url);

 private:
  struct NetworkRule {
    std::string raw;
    std::string pattern;  // '*' and '^' wildcards, anchors stripped
    bool anchor_domain = false;
    bool anchor_start = false;
    bool anchor_end = false;
    bool exception = false;
    bool important = false;
    bool match_case = false;
    int third_party = 0;  // 0 any, 1 third-party only, -1 first-party only
    uint32_t types_allow = 0;
    uint32_t types_deny = 0;
    std::vector<std::string> domains_include, domains_exclude;
    Category category = Category::kAds;
  };

  struct CosmeticRule {
    std::string selector;
    std::vector<std::string> domains_include, domains_exclude;
    bool exception = false;
  };

  bool ParseNetworkRule(const std::string& line, Category category);
  bool ParseCosmeticRule(const std::string& line, size_t split, bool exception);
  bool RuleMatches(const NetworkRule& rule, const Request& request,
                   const std::string& url, const std::string& host,
                   bool third_party) const;
  const NetworkRule* FindMatch(bool exceptions, const Request& request,
                               const std::string& url, const std::string& host,
                               bool third_party, bool ads, bool trackers) const;

  std::vector<NetworkRule> net_;
  std::vector<CosmeticRule> cosmetic_;
  std::unordered_map<std::string, std::vector<uint32_t>> block_index_,
      allow_index_;
  std::vector<uint32_t> block_generic_, allow_generic_;
  std::unordered_map<std::string, std::vector<uint32_t>> cosmetic_by_domain_;
  std::vector<uint32_t> cosmetic_generic_;
  std::unordered_set<std::string> seen_;
};

}  // namespace rooted::filter
