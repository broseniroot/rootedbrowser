#include "browse_shields.h"

#include "filter/filter_lists.h"

namespace rooted::linux_pilot {
namespace {
using filter::FilterEngine;
using filter::Category;
constexpr size_t kMaxOverrides = 128;

// Immutable, built once. No network list updates or JavaScript injection.
const FilterEngine& Rules() {
  static const auto rules = [] {
    FilterEngine engine;
    engine.AddRules(filter::DefaultAdList(), Category::kAds);
    engine.AddRules(filter::DefaultTrackerList(), Category::kTrackers);
    engine.AddRules(filter::DefaultTelemetryList(), Category::kTelemetry);
    return engine;
  }();
  return rules;
}
}  // namespace

BrowseShields::BrowseShields() {
  // Keep explicit HTTP navigations usable until the user opts into HTTPS
  // upgrading. No automatic downgrade on certificate or network errors.
  state_.SetKey("https", false, {});
  state_.SetKey("cosmetic", false, {});
}

bool BrowseShields::Key(const std::string& key) {
  return key == "shields" || key == "ads" || key == "trackers" ||
         key == "https" || key == "params" || key == "referrer";
}

bool BrowseShields::ValidHost(const std::string& host) {
  return !host.empty() && host.size() <= 253 &&
         host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-_:[]") == std::string::npos &&
         !FilterEngine::RegistrableDomain(host).empty();
}

BrowseShields::Decision BrowseShields::Before(const filter::Request& request, bool safe_get,
                                             const std::string& referrer) {
  const bool main = request.type == Type::kDocument;
  const auto host = FilterEngine::HostFromUrl(main || request.document_url.empty()
                                                ? request.url : request.document_url);
  filter::Toggles flags;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    flags = state_.ForHost(host);
  }
  Decision result;
  if (!flags.shields) return result;
  if (!main) {
    const auto match = Rules().Match(request, flags.ads, flags.trackers);
    if (match.blocked) {
      std::lock_guard<std::mutex> lock(mutex_);
      state_.CountBlock(host, match.category);
      result.block = true;
      return result;
    }
  }
  if ((!main && request.type != Type::kSubdocument) || !safe_get) return result;
  auto url = request.url;
  size_t removed = 0;
  // A question mark within a fragment is not a query string.
  if (flags.strip_params && url.find('?') < url.find('#')) {
    auto clean = FilterEngine::StripTrackingParams(url, &removed);
    if (removed) url = std::move(clean);
  }
  const bool upgrade = flags.https_only && FilterEngine::CanUpgradeToHttps(url);
  if (upgrade) url = FilterEngine::UpgradeToHttps(url);
  if (flags.trim_referrer && !referrer.empty()) {
    const auto origin = FilterEngine::TrimReferrer(referrer, url);
    if (origin != referrer) result.referrer = origin;
  }
  if (removed || upgrade) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (removed) state_.CountParams(host, removed);
    if (upgrade) state_.CountUpgrade(host);
    result.url = std::move(url);
  }
  return result;
}

std::string BrowseShields::Badge(const std::string& url) const {
  const auto host = FilterEngine::HostFromUrl(url);
  std::lock_guard<std::mutex> lock(mutex_);
  return "{\"host\":\"" + filter::ShieldsState::JsonEscape(host) + "\",\"shields\":" +
         (state_.ForHost(host).shields ? "true" : "false") +
         ",\"blocked\":" + std::to_string(state_.SessionFor(host).blocked()) + "}";
}

std::string BrowseShields::Panel(const std::string& url) const {
  const auto lists = "{\"network\":" + std::to_string(Rules().network_rules()) +
                     ",\"cosmetic\":0,\"files\":[]}";
  std::lock_guard<std::mutex> lock(mutex_);
  return state_.StateJson(url, lists);
}

bool BrowseShields::Set(const std::string& host, const std::string& key, bool value) {
  if (!Key(key) || (!host.empty() && !ValidHost(host))) return false;
  std::lock_guard<std::mutex> lock(mutex_);
  if (!host.empty() && (!state_.global().shields ||
      (!state_.HasSite(host) && state_.sites().size() >= kMaxOverrides))) return false;
  return state_.SetKey(key, value, host);
}

bool BrowseShields::ResetSite(const std::string& host) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!ValidHost(host) || !state_.HasSite(host)) return false;
  state_.ClearSite(host);
  return true;
}

void BrowseShields::ResetCounters() {
  std::lock_guard<std::mutex> lock(mutex_);
  state_.ResetSession();
}

bool BrowseShields::Load(const std::string& text) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (initial_) return false;
  if (!text.empty()) {
    filter::ShieldsState candidate;
    if (!candidate.Deserialize(text) || candidate.Serialize() != text ||
        candidate.global().cosmetic || candidate.sites().size() > kMaxOverrides) return false;
    for (const auto& entry : candidate.sites())
      if (!ValidHost(entry.first) || entry.second.cosmetic ||
          FilterEngine::RegistrableDomain(entry.first) != entry.first) return false;
    state_ = std::move(candidate);
  }
  initial_ = state_.Serialize();
  return true;
}

std::optional<std::string> BrowseShields::Save() const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!initial_) return std::nullopt;
  const auto data = state_.Serialize();
  if (data == *initial_) return std::nullopt;
  return data;
}

}  // namespace rooted::linux_pilot
