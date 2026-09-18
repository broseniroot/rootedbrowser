#include "filter/filter_engine.h"

#include <algorithm>
#include <cctype>

namespace rooted::filter {
namespace {

constexpr uint32_t Bit(ResourceType t) {
  return 1u << static_cast<uint32_t>(t);
}

inline char Lower(char c) {
  return static_cast<char>(
      std::tolower(static_cast<unsigned char>(c)));
}

std::string ToLower(std::string s) {
  for (char& c : s) c = Lower(c);
  return s;
}

inline bool IsAlnum(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) != 0;
}

// ABP: '^' matches any char that is not a letter, digit, '_', '-', '.' or '%',
// and also matches the end of the address.
inline bool IsSeparator(char c) {
  return !(IsAlnum(c) || c == '_' || c == '-' || c == '.' || c == '%');
}

std::string Trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
  return s.substr(a, b - a);
}

std::vector<std::string> Split(const std::string& s, char sep) {
  std::vector<std::string> out;
  size_t start = 0;
  while (start <= s.size()) {
    const size_t at = s.find(sep, start);
    if (at == std::string::npos) {
      out.push_back(s.substr(start));
      break;
    }
    out.push_back(s.substr(start, at - start));
    start = at + 1;
  }
  return out;
}

// Glob matcher: '*' = any run, '^' = one separator or end of text.
// Returns the end offset of the match, or npos. Patterns are tiny, so plain
// backtracking is cheaper than building a DFA.
size_t MatchHere(const std::string& pat, const std::string& text, size_t i,
                 size_t j) {
  while (i < pat.size()) {
    const char c = pat[i];
    if (c == '*') {
      while (i < pat.size() && pat[i] == '*') ++i;
      if (i == pat.size()) return text.size();
      for (size_t k = j; k <= text.size(); ++k) {
        const size_t end = MatchHere(pat, text, i, k);
        if (end != std::string::npos) return end;
      }
      return std::string::npos;
    }
    if (c == '^') {
      if (j == text.size()) {
        // End of address satisfies '^' only when the pattern ends too.
        return (i + 1 == pat.size()) ? j : std::string::npos;
      }
      if (!IsSeparator(text[j])) return std::string::npos;
      ++i;
      ++j;
      continue;
    }
    if (j >= text.size() || text[j] != c) return std::string::npos;
    ++i;
    ++j;
  }
  return j;
}

// [start,end) of the authority (host[:port]) inside |url|.
void AuthoritySpan(const std::string& url, size_t* start, size_t* end) {
  size_t at = url.find("://");
  size_t from = (at == std::string::npos) ? 0 : at + 3;
  if (at == std::string::npos) {
    const size_t colon = url.find(':');
    if (colon != std::string::npos && colon + 1 < url.size() &&
        url[colon + 1] == '/') {
      from = colon + 1;
      while (from < url.size() && url[from] == '/') ++from;
    }
  }
  size_t stop = url.size();
  for (size_t i = from; i < url.size(); ++i) {
    if (url[i] == '/' || url[i] == '?' || url[i] == '#') {
      stop = i;
      break;
    }
  }
  const size_t credentials = url.rfind('@', stop);
  if (credentials != std::string::npos && credentials > from &&
      credentials < stop) {
    from = credentials + 1;
  }
  *start = from;
  *end = stop;
}

bool HostMatchesDomain(const std::string& host, const std::string& domain) {
  if (domain.empty() || host.empty()) return false;
  if (host == domain) return true;
  return host.size() > domain.size() &&
         host.compare(host.size() - domain.size(), domain.size(), domain) == 0 &&
         host[host.size() - domain.size() - 1] == '.';
}

// Maximal alphanumeric runs of >= 3 chars, used as index keys on both sides.
std::vector<std::string> UrlTokens(const std::string& url) {
  std::vector<std::string> tokens;
  size_t i = 0;
  while (i < url.size()) {
    if (!IsAlnum(url[i])) {
      ++i;
      continue;
    }
    size_t j = i;
    while (j < url.size() && IsAlnum(url[j])) ++j;
    if (j - i >= 3) tokens.push_back(url.substr(i, j - i));
    i = j;
  }
  std::sort(tokens.begin(), tokens.end());
  tokens.erase(std::unique(tokens.begin(), tokens.end()), tokens.end());
  return tokens;
}

// A pattern run only qualifies as an index token when the URL cannot extend it
// on either side; otherwise a rule token like "ads" would never equal the URL
// token "adserver" and the rule would silently stop matching.
std::string IndexToken(const std::string& pattern, bool anchor_start,
                       bool anchor_domain, bool anchor_end) {
  std::string best;
  size_t i = 0;
  while (i < pattern.size()) {
    if (!IsAlnum(pattern[i])) {
      ++i;
      continue;
    }
    size_t j = i;
    while (j < pattern.size() && IsAlnum(pattern[j])) ++j;
    const bool left_ok = (i == 0) ? (anchor_start || anchor_domain)
                                  : pattern[i - 1] != '*';
    const bool right_ok =
        (j == pattern.size()) ? anchor_end : pattern[j] != '*';
    if (left_ok && right_ok && j - i >= 3 && j - i > best.size())
      best = pattern.substr(i, j - i);
    i = j;
  }
  return best;
}

bool IsIpv4Literal(const std::string& host) {
  int dots = 0;
  for (char c : host) {
    if (c == '.') {
      ++dots;
      continue;
    }
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  }
  return dots == 3;
}

const char* const kTrackingPrefixes[] = {"utm_",     "pk_",   "piwik_",
                                         "matomo_",  "vero_", "_hs",
                                         "hsa_",     "oly_",  "mtm_"};

const char* const kTrackingParams[] = {
    "gclid",   "gclsrc",     "dclid",     "wbraid",     "gbraid",
    "gad_source", "gadsource", "fbclid",  "igshid",     "igsh",
    "twclid",  "ttclid",     "li_fat_id", "epik",       "rdt_cid",
    "sccid",   "msclkid",    "mc_cid",    "mc_eid",     "mkt_tok",
    "yclid",   "ysclid",     "_openstat", "etext",      "frommail",
    "lgudid",  "stat_id",    "appmetrica_tracking_id",  "appmetrica_click_id",
    "s_kwcid", "ef_id",      "spm",       "scm",        "_ga",
    "_gl",     "guccounter", "guce_referrer", "guce_referrer_sig",
    "wickedid", "vgo_ee",    "ml_subscriber", "ml_subscriber_hash",
    "ref_src", "ref_url",    "cmpid",     "campaign_id"};

}  // namespace

// ---------------------------------------------------------------------------
// Parsing

void FilterEngine::Clear() {
  net_.clear();
  cosmetic_.clear();
  block_index_.clear();
  allow_index_.clear();
  block_generic_.clear();
  allow_generic_.clear();
  cosmetic_by_domain_.clear();
  cosmetic_generic_.clear();
  seen_.clear();
}

ParseStats FilterEngine::AddRules(const std::string& text, Category category) {
  ParseStats stats;
  for (const std::string& raw_line : Split(text, '\n')) {
    const std::string line = Trim(raw_line);
    if (line.empty()) continue;
    if (line[0] == '!' || line.rfind("[Adblock", 0) == 0) {
      ++stats.comments;
      continue;
    }
    if (!seen_.insert(std::to_string(static_cast<int>(category)) + "\x1f" + line)
             .second) {
      ++stats.duplicates;
      continue;
    }
    const size_t hide = line.find("##");
    const size_t hide_exception = line.find("#@#");
    if (hide_exception != std::string::npos) {
      if (ParseCosmeticRule(line, hide_exception, true))
        ++stats.cosmetic;
      else
        ++stats.skipped;
      continue;
    }
    if (hide != std::string::npos) {
      if (ParseCosmeticRule(line, hide, false))
        ++stats.cosmetic;
      else
        ++stats.skipped;
      continue;
    }
    // Scriptlets / extended CSS / HTML filtering are out of scope for Ф4.
    if (line.find("#?#") != std::string::npos ||
        line.find("#$#") != std::string::npos ||
        line.find("#%#") != std::string::npos ||
        line.find("$$") != std::string::npos) {
      ++stats.skipped;
      continue;
    }
    if (ParseNetworkRule(line, category))
      ++stats.network;
    else
      ++stats.skipped;
  }
  return stats;
}

bool FilterEngine::ParseNetworkRule(const std::string& line,
                                    Category category) {
  NetworkRule rule;
  rule.raw = line;
  rule.category = category;
  std::string body = line;
  if (body.rfind("@@", 0) == 0) {
    rule.exception = true;
    body = body.substr(2);
  }
  // Regex rules (/pattern/) are intentionally unsupported: they would need a
  // full regex engine on the IO thread.
  if (body.size() > 1 && body.front() == '/' && body.back() == '/') return false;

  const size_t dollar = body.rfind('$');
  std::string options;
  if (dollar != std::string::npos && dollar != 0) {
    options = body.substr(dollar + 1);
    body = body.substr(0, dollar);
  }
  if (body.empty()) return false;

  if (body.rfind("||", 0) == 0) {
    rule.anchor_domain = true;
    body = body.substr(2);
  } else if (body[0] == '|') {
    rule.anchor_start = true;
    body = body.substr(1);
  }
  if (!body.empty() && body.back() == '|') {
    rule.anchor_end = true;
    body.pop_back();
  }
  if (body.empty()) return false;

  for (const std::string& raw_option : Split(options, ',')) {
    if (raw_option.empty()) continue;
    std::string option = ToLower(Trim(raw_option));
    bool negated = false;
    if (option[0] == '~') {
      negated = true;
      option = option.substr(1);
    }
    if (option.rfind("domain=", 0) == 0) {
      if (negated) return false;
      for (const std::string& domain : Split(option.substr(7), '|')) {
        if (domain.empty()) continue;
        if (domain[0] == '~')
          rule.domains_exclude.push_back(domain.substr(1));
        else
          rule.domains_include.push_back(domain);
      }
      continue;
    }
    if (option == "third-party" || option == "3p") {
      rule.third_party = negated ? -1 : 1;
      continue;
    }
    if (option == "first-party" || option == "1p") {
      rule.third_party = negated ? 1 : -1;
      continue;
    }
    if (option == "match-case") {
      rule.match_case = !negated;
      continue;
    }
    if (option == "important") {
      rule.important = !negated;
      continue;
    }
    if (option == "all") continue;

    uint32_t bit = 0;
    if (option == "script")
      bit = Bit(ResourceType::kScript);
    else if (option == "image")
      bit = Bit(ResourceType::kImage);
    else if (option == "stylesheet" || option == "css")
      bit = Bit(ResourceType::kStylesheet);
    else if (option == "xmlhttprequest" || option == "xhr")
      bit = Bit(ResourceType::kXhr);
    else if (option == "subdocument" || option == "frame")
      bit = Bit(ResourceType::kSubdocument);
    else if (option == "document" || option == "doc")
      bit = Bit(ResourceType::kDocument);
    else if (option == "media")
      bit = Bit(ResourceType::kMedia);
    else if (option == "font")
      bit = Bit(ResourceType::kFont);
    else if (option == "websocket")
      bit = Bit(ResourceType::kWebsocket);
    else if (option == "ping" || option == "beacon")
      bit = Bit(ResourceType::kPing);
    else if (option == "object" || option == "object-subrequest")
      bit = Bit(ResourceType::kObject);
    else if (option == "other")
      bit = Bit(ResourceType::kOther);
    else
      return false;  // csp=, redirect=, removeparam=, popup, elemhide, ...

    if (negated)
      rule.types_deny |= bit;
    else
      rule.types_allow |= bit;
  }

  rule.pattern = rule.match_case ? body : ToLower(body);
  const std::string token = IndexToken(rule.pattern, rule.anchor_start,
                                       rule.anchor_domain, rule.anchor_end);
  const uint32_t index = static_cast<uint32_t>(net_.size());
  net_.push_back(rule);
  auto& map = rule.exception ? allow_index_ : block_index_;
  auto& generic = rule.exception ? allow_generic_ : block_generic_;
  if (token.empty())
    generic.push_back(index);
  else
    map[token].push_back(index);
  return true;
}

bool FilterEngine::ParseCosmeticRule(const std::string& line, size_t split,
                                     bool exception) {
  CosmeticRule rule;
  rule.exception = exception;
  rule.selector = Trim(line.substr(split + (exception ? 3 : 2)));
  if (rule.selector.empty() || rule.selector.size() > 400) return false;
  // Procedural selectors need a JS engine; block them from reaching the CSS.
  static const char* const kUnsupported[] = {":style(",   ":-abp-",
                                             ":has-text(", ":matches-",
                                             ":xpath(",   ":upward(",
                                             ":remove(",  ":watch-attr(",
                                             "+js(",      "{",
                                             "}",         "</"};
  for (const char* bad : kUnsupported) {
    if (rule.selector.find(bad) != std::string::npos) return false;
  }
  const std::string domains = ToLower(Trim(line.substr(0, split)));
  for (const std::string& domain : Split(domains, ',')) {
    const std::string clean = Trim(domain);
    if (clean.empty()) continue;
    if (clean[0] == '~')
      rule.domains_exclude.push_back(clean.substr(1));
    else
      rule.domains_include.push_back(clean);
  }
  const uint32_t index = static_cast<uint32_t>(cosmetic_.size());
  if (rule.domains_include.empty()) {
    cosmetic_generic_.push_back(index);
  } else {
    for (const std::string& domain : rule.domains_include)
      cosmetic_by_domain_[domain].push_back(index);
  }
  cosmetic_.push_back(rule);
  return true;
}

// ---------------------------------------------------------------------------
// Matching

bool FilterEngine::RuleMatches(const NetworkRule& rule, const Request& request,
                               const std::string& url, const std::string& host,
                               bool third_party) const {
  const uint32_t bit = Bit(request.type);
  if (rule.types_allow != 0 && (rule.types_allow & bit) == 0) return false;
  if ((rule.types_deny & bit) != 0) return false;
  if (rule.third_party == 1 && !third_party) return false;
  if (rule.third_party == -1 && third_party) return false;

  if (!rule.domains_include.empty() || !rule.domains_exclude.empty()) {
    const std::string document_host =
        request.document_url.empty() ? host : HostFromUrl(request.document_url);
    for (const std::string& domain : rule.domains_exclude) {
      if (HostMatchesDomain(document_host, domain)) return false;
    }
    if (!rule.domains_include.empty()) {
      bool hit = false;
      for (const std::string& domain : rule.domains_include) {
        if (HostMatchesDomain(document_host, domain)) {
          hit = true;
          break;
        }
      }
      if (!hit) return false;
    }
  }

  if (rule.anchor_domain) {
    size_t start = 0, stop = 0;
    AuthoritySpan(url, &start, &stop);
    for (size_t p = start; p <= stop; ++p) {
      if (p != start && url[p - 1] != '.') continue;
      const size_t end = MatchHere(rule.pattern, url, 0, p);
      if (end == std::string::npos) continue;
      if (!rule.anchor_end || end == url.size()) return true;
    }
    return false;
  }
  if (rule.anchor_start) {
    const size_t end = MatchHere(rule.pattern, url, 0, 0);
    return end != std::string::npos && (!rule.anchor_end || end == url.size());
  }
  for (size_t p = 0; p <= url.size(); ++p) {
    const size_t end = MatchHere(rule.pattern, url, 0, p);
    if (end == std::string::npos) continue;
    if (!rule.anchor_end || end == url.size()) return true;
  }
  return false;
}

const FilterEngine::NetworkRule* FilterEngine::FindMatch(
    bool exceptions, const Request& request, const std::string& url,
    const std::string& host, bool third_party, bool ads, bool trackers) const {
  const auto& map = exceptions ? allow_index_ : block_index_;
  const auto& generic = exceptions ? allow_generic_ : block_generic_;
  const NetworkRule* first = nullptr;

  const auto consider = [&](const std::vector<uint32_t>& bucket) {
    for (const uint32_t index : bucket) {
      const NetworkRule& rule = net_[index];
      if (!exceptions) {
        if (rule.category == Category::kAds && !ads) continue;
        if ((rule.category == Category::kTrackers ||
             rule.category == Category::kTelemetry) &&
            !trackers)
          continue;
      }
      if (first && !rule.important) continue;
      if (!RuleMatches(rule, request, url, host, third_party)) continue;
      if (rule.important) {
        first = &rule;
        return true;  // $important short-circuits: nothing can override it
      }
      if (!first) first = &rule;
    }
    return false;
  };

  if (consider(generic)) return first;
  for (const std::string& token : UrlTokens(url)) {
    const auto it = map.find(token);
    if (it == map.end()) continue;
    if (consider(it->second)) return first;
  }
  return first;
}

MatchResult FilterEngine::Match(const Request& request, bool ads,
                                bool trackers) const {
  MatchResult result;
  if (request.url.empty() || (!ads && !trackers)) return result;
  const std::string url = ToLower(request.url);
  if (url.rfind("http", 0) != 0 && url.rfind("ws", 0) != 0) return result;
  const std::string host = HostFromUrl(url);
  const std::string document_host = request.document_url.empty()
                                        ? host
                                        : HostFromUrl(request.document_url);
  const bool third_party = IsThirdParty(host, document_host);

  const NetworkRule* block =
      FindMatch(false, request, url, host, third_party, ads, trackers);
  if (!block) return result;
  if (!block->important) {
    const NetworkRule* allow =
        FindMatch(true, request, url, host, third_party, ads, trackers);
    if (allow) {
      result.exception = true;
      result.rule = allow->raw;
      return result;
    }
  }
  result.blocked = true;
  result.category = block->category;
  result.rule = block->raw;
  return result;
}

std::vector<std::string> FilterEngine::CosmeticSelectors(
    const std::string& raw_host, size_t limit) const {
  std::vector<std::string> selectors;
  if (raw_host.empty() || cosmetic_.empty()) return selectors;
  const std::string host = ToLower(raw_host);

  std::vector<uint32_t> candidates = cosmetic_generic_;
  std::string suffix = host;
  while (!suffix.empty()) {
    const auto it = cosmetic_by_domain_.find(suffix);
    if (it != cosmetic_by_domain_.end())
      candidates.insert(candidates.end(), it->second.begin(), it->second.end());
    const size_t dot = suffix.find('.');
    if (dot == std::string::npos) break;
    suffix = suffix.substr(dot + 1);
  }

  std::unordered_set<std::string> hidden, allowed;
  for (const uint32_t index : candidates) {
    const CosmeticRule& rule = cosmetic_[index];
    bool excluded = false;
    for (const std::string& domain : rule.domains_exclude) {
      if (HostMatchesDomain(host, domain)) {
        excluded = true;
        break;
      }
    }
    if (excluded) continue;
    if (rule.exception)
      allowed.insert(rule.selector);
    else
      hidden.insert(rule.selector);
  }
  for (const std::string& selector : hidden) {
    if (allowed.count(selector)) continue;
    selectors.push_back(selector);
    if (selectors.size() >= limit) break;
  }
  std::sort(selectors.begin(), selectors.end());
  return selectors;
}

std::string FilterEngine::CosmeticStylesheet(const std::string& host,
                                             size_t limit) const {
  const std::vector<std::string> selectors = CosmeticSelectors(host, limit);
  if (selectors.empty()) return std::string();
  std::string css;
  // Chunked so one malformed selector cannot void the whole stylesheet.
  const size_t kChunk = 200;
  for (size_t i = 0; i < selectors.size(); i += kChunk) {
    const size_t stop = (std::min)(selectors.size(), i + kChunk);
    for (size_t j = i; j < stop; ++j) {
      if (j > i) css += ",";
      css += selectors[j];
    }
    css += "{display:none !important}\n";
  }
  return css;
}

// ---------------------------------------------------------------------------
// URL helpers

std::string FilterEngine::SchemeFromUrl(const std::string& url) {
  const size_t at = url.find("://");
  return at == std::string::npos ? std::string() : ToLower(url.substr(0, at));
}

std::string FilterEngine::HostFromUrl(const std::string& url) {
  size_t start = 0, stop = 0;
  AuthoritySpan(url, &start, &stop);
  if (start >= stop) return std::string();
  std::string host = ToLower(url.substr(start, stop - start));
  const size_t colon = host.rfind(':');
  if (colon != std::string::npos && host.find(']') == std::string::npos)
    host = host.substr(0, colon);
  if (!host.empty() && host.back() == '.') host.pop_back();
  return host;
}

std::string FilterEngine::RegistrableDomain(const std::string& raw_host) {
  const std::string host = ToLower(raw_host);
  if (host.empty() || IsIpv4Literal(host)) return host;
  const std::vector<std::string> labels = Split(host, '.');
  if (labels.size() <= 2) return host;
  static const char* const kSecondLevel[] = {"co",  "com", "net", "org",
                                             "ac",  "gov", "edu", "mil",
                                             "gob", "or",  "ne",  "pp"};
  const std::string& tld = labels[labels.size() - 1];
  const std::string& second = labels[labels.size() - 2];
  bool compound = false;
  if (tld.size() <= 3) {
    for (const char* candidate : kSecondLevel) {
      if (second == candidate) {
        compound = true;
        break;
      }
    }
  }
  const size_t keep = compound ? 3 : 2;
  if (labels.size() <= keep) return host;
  std::string out = labels[labels.size() - keep];
  for (size_t i = labels.size() - keep + 1; i < labels.size(); ++i)
    out += "." + labels[i];
  return out;
}

bool FilterEngine::IsThirdParty(const std::string& host,
                                const std::string& document_host) {
  if (host.empty() || document_host.empty()) return false;
  return RegistrableDomain(host) != RegistrableDomain(document_host);
}

bool FilterEngine::IsTrackingParam(const std::string& raw_name) {
  const std::string name = ToLower(Trim(raw_name));
  if (name.empty()) return false;
  for (const char* prefix : kTrackingPrefixes) {
    const size_t length = std::string(prefix).size();
    if (name.size() > length && name.compare(0, length, prefix) == 0)
      return true;
  }
  for (const char* known : kTrackingParams) {
    if (name == known) return true;
  }
  return false;
}

std::string FilterEngine::StripTrackingParams(const std::string& url,
                                              size_t* removed) {
  if (removed) *removed = 0;
  const size_t query_at = url.find('?');
  if (query_at == std::string::npos) return url;
  const size_t hash_at = url.find('#', query_at);
  const std::string head = url.substr(0, query_at);
  const std::string tail =
      hash_at == std::string::npos ? std::string() : url.substr(hash_at);
  const std::string query = url.substr(
      query_at + 1, (hash_at == std::string::npos ? url.size() : hash_at) -
                        query_at - 1);
  std::string kept;
  size_t dropped = 0;
  for (const std::string& pair : Split(query, '&')) {
    if (pair.empty()) continue;
    const size_t equals = pair.find('=');
    const std::string name =
        equals == std::string::npos ? pair : pair.substr(0, equals);
    if (IsTrackingParam(name)) {
      ++dropped;
      continue;
    }
    if (!kept.empty()) kept += "&";
    kept += pair;
  }
  if (dropped == 0) return url;
  if (removed) *removed = dropped;
  return head + (kept.empty() ? std::string() : "?" + kept) + tail;
}

bool FilterEngine::CanUpgradeToHttps(const std::string& url) {
  if (ToLower(url).rfind("http://", 0) != 0) return false;
  const std::string host = HostFromUrl(url);
  if (host.empty() || host == "localhost" || IsIpv4Literal(host)) return false;
  if (host.find(':') != std::string::npos) return false;  // IPv6 literal
  static const char* const kLocalSuffixes[] = {".local", ".localhost", ".test",
                                               ".internal", ".onion",
                                               ".invalid", ".home.arpa"};
  for (const char* suffix : kLocalSuffixes) {
    const std::string tail(suffix);
    if (host.size() > tail.size() &&
        host.compare(host.size() - tail.size(), tail.size(), tail) == 0)
      return false;
  }
  if (host.find('.') == std::string::npos) return false;  // intranet name
  size_t start = 0, stop = 0;
  AuthoritySpan(url, &start, &stop);
  const std::string authority = url.substr(start, stop - start);
  const size_t colon = authority.rfind(':');
  if (colon != std::string::npos) {
    const std::string port = authority.substr(colon + 1);
    if (port != "80" && !port.empty()) return false;  // dev servers stay as-is
  }
  return true;
}

std::string FilterEngine::UpgradeToHttps(const std::string& url) {
  if (!CanUpgradeToHttps(url)) return url;
  std::string out = "https://" + url.substr(7);
  size_t start = 0, stop = 0;
  AuthoritySpan(out, &start, &stop);
  const std::string authority = out.substr(start, stop - start);
  if (authority.size() > 3 &&
      authority.compare(authority.size() - 3, 3, ":80") == 0) {
    out.erase(start + authority.size() - 3, 3);
  }
  return out;
}

std::string FilterEngine::TrimReferrer(const std::string& referrer,
                                       const std::string& target_url) {
  if (referrer.empty()) return referrer;
  const std::string referrer_host = HostFromUrl(referrer);
  const std::string target_host = HostFromUrl(target_url);
  if (referrer_host.empty()) return referrer;
  if (!IsThirdParty(referrer_host, target_host)) return referrer;
  const std::string scheme = SchemeFromUrl(referrer);
  if (scheme.empty()) return std::string();
  size_t start = 0, stop = 0;
  AuthoritySpan(referrer, &start, &stop);
  return scheme + "://" + referrer.substr(start, stop - start) + "/";
}

}  // namespace rooted::filter
