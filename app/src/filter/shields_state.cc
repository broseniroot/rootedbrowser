#include "filter/shields_state.h"

#include <sstream>

namespace rooted::filter {
namespace {

std::string Bit(bool value) {
  return value ? "1" : "0";
}

std::string TogglesLine(const Toggles& t) {
  return Bit(t.shields) + " " + Bit(t.ads) + " " + Bit(t.trackers) + " " +
         Bit(t.cosmetic) + " " + Bit(t.https_only) + " " + Bit(t.strip_params) +
         " " + Bit(t.trim_referrer);
}

bool ReadToggles(std::istringstream& in, Toggles* out) {
  int values[7] = {1, 1, 1, 1, 1, 1, 1};
  for (int& value : values) {
    if (!(in >> value)) return false;
  }
  out->shields = values[0] != 0;
  out->ads = values[1] != 0;
  out->trackers = values[2] != 0;
  out->cosmetic = values[3] != 0;
  out->https_only = values[4] != 0;
  out->strip_params = values[5] != 0;
  out->trim_referrer = values[6] != 0;
  return true;
}

std::string CountersJson(const Counters& c) {
  return "{\"ads\":" + std::to_string(c.ads) + ",\"trackers\":" +
         std::to_string(c.trackers) + ",\"telemetry\":" +
         std::to_string(c.telemetry) + ",\"params\":" +
         std::to_string(c.params) + ",\"upgrades\":" +
         std::to_string(c.upgrades) + ",\"blocked\":" +
         std::to_string(c.blocked()) + ",\"total\":" +
         std::to_string(c.total()) + "}";
}

std::string TogglesJson(const Toggles& t) {
  return "{\"shields\":" + std::string(t.shields ? "true" : "false") +
         ",\"ads\":" + (t.ads ? "true" : "false") + ",\"trackers\":" +
         (t.trackers ? "true" : "false") + ",\"cosmetic\":" +
         (t.cosmetic ? "true" : "false") + ",\"https\":" +
         (t.https_only ? "true" : "false") + ",\"params\":" +
         (t.strip_params ? "true" : "false") + ",\"referrer\":" +
         (t.trim_referrer ? "true" : "false") + "}";
}

}  // namespace

bool ShieldsState::SetKey(const std::string& key, bool value,
                          const std::string& host) {
  const std::string site = host.empty()
                               ? std::string()
                               : FilterEngine::RegistrableDomain(host);
  Toggles toggles = site.empty() ? global_ : ForHost(site);
  if (key == "shields")
    toggles.shields = value;
  else if (key == "ads")
    toggles.ads = value;
  else if (key == "trackers")
    toggles.trackers = value;
  else if (key == "cosmetic")
    toggles.cosmetic = value;
  else if (key == "https")
    toggles.https_only = value;
  else if (key == "params")
    toggles.strip_params = value;
  else if (key == "referrer")
    toggles.trim_referrer = value;
  else
    return false;

  if (site.empty())
    global_ = toggles;
  else
    sites_[site] = toggles;
  return true;
}

bool ShieldsState::HasSite(const std::string& host) const {
  return sites_.count(FilterEngine::RegistrableDomain(host)) > 0;
}

Toggles ShieldsState::ForHost(const std::string& host) const {
  const auto it = sites_.find(FilterEngine::RegistrableDomain(host));
  if (it == sites_.end()) return global_;
  // A site override is absolute for the switches it carries, but the global
  // master switch still wins when shields are off everywhere.
  Toggles merged = it->second;
  if (!global_.shields) merged.shields = false;
  return merged;
}

void ShieldsState::SetSite(const std::string& host, const Toggles& toggles) {
  const std::string site = FilterEngine::RegistrableDomain(host);
  if (site.empty()) return;
  sites_[site] = toggles;
}

void ShieldsState::ClearSite(const std::string& host) {
  sites_.erase(FilterEngine::RegistrableDomain(host));
}

std::vector<std::pair<std::string, Toggles>> ShieldsState::sites() const {
  return {sites_.begin(), sites_.end()};
}

void ShieldsState::CountBlock(const std::string& host, Category category) {
  const std::string site = FilterEngine::RegistrableDomain(host);
  Counters& per_site = session_[site];
  Counters* const scopes[] = {&per_site, &session_total_, &lifetime_};
  for (Counters* counters : scopes) {
    if (category == Category::kAds)
      ++counters->ads;
    else if (category == Category::kTrackers)
      ++counters->trackers;
    else
      ++counters->telemetry;
  }
}

void ShieldsState::CountParams(const std::string& host, uint64_t count) {
  if (count == 0) return;
  const std::string site = FilterEngine::RegistrableDomain(host);
  session_[site].params += count;
  session_total_.params += count;
  lifetime_.params += count;
}

void ShieldsState::CountUpgrade(const std::string& host) {
  const std::string site = FilterEngine::RegistrableDomain(host);
  ++session_[site].upgrades;
  ++session_total_.upgrades;
  ++lifetime_.upgrades;
}

void ShieldsState::ResetSession() {
  session_.clear();
  session_total_ = Counters();
}

Counters ShieldsState::SessionFor(const std::string& host) const {
  const auto it = session_.find(FilterEngine::RegistrableDomain(host));
  return it == session_.end() ? Counters() : it->second;
}

std::string ShieldsState::Serialize() const {
  std::string out = "v1\n";
  out += "global " + TogglesLine(global_) + "\n";
  out += "total " + std::to_string(lifetime_.ads) + " " +
         std::to_string(lifetime_.trackers) + " " +
         std::to_string(lifetime_.telemetry) + " " +
         std::to_string(lifetime_.params) + " " +
         std::to_string(lifetime_.upgrades) + "\n";
  for (const auto& [host, toggles] : sites_) {
    if (host.find(' ') != std::string::npos) continue;
    out += "site " + host + " " + TogglesLine(toggles) + "\n";
  }
  return out;
}

bool ShieldsState::Deserialize(const std::string& text) {
  std::istringstream lines(text);
  std::string line;
  bool version_seen = false;
  ShieldsState parsed;
  while (std::getline(lines, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) continue;
    std::istringstream in(line);
    std::string kind;
    in >> kind;
    if (kind == "v1") {
      version_seen = true;
    } else if (kind == "global") {
      if (!ReadToggles(in, &parsed.global_)) return false;
    } else if (kind == "total") {
      uint64_t values[5] = {0, 0, 0, 0, 0};
      for (uint64_t& value : values) {
        if (!(in >> value)) return false;
      }
      parsed.lifetime_.ads = values[0];
      parsed.lifetime_.trackers = values[1];
      parsed.lifetime_.telemetry = values[2];
      parsed.lifetime_.params = values[3];
      parsed.lifetime_.upgrades = values[4];
    } else if (kind == "site") {
      std::string host;
      Toggles toggles;
      if (!(in >> host)) return false;
      if (!ReadToggles(in, &toggles)) return false;
      parsed.sites_[host] = toggles;
    }
  }
  if (!version_seen) return false;
  global_ = parsed.global_;
  sites_ = parsed.sites_;
  lifetime_ = parsed.lifetime_;
  return true;
}

std::string ShieldsState::JsonEscape(const std::string& text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (const char c : text) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          static const char* const kHex = "0123456789abcdef";
          out += "\\u00";
          out += kHex[(c >> 4) & 0xF];
          out += kHex[c & 0xF];
        } else {
          out += c;
        }
    }
  }
  return out;
}

std::string ShieldsState::StateJson(const std::string& page_url,
                                    const std::string& lists_json) const {
  const std::string host = FilterEngine::HostFromUrl(page_url);
  const std::string domain = FilterEngine::RegistrableDomain(host);
  std::string out = "{\"host\":\"" + JsonEscape(host) + "\",\"domain\":\"" +
                    JsonEscape(domain) + "\",\"siteOverride\":" +
                    (HasSite(host) ? "true" : "false") + ",\"global\":" +
                    TogglesJson(global_) + ",\"site\":" +
                    TogglesJson(ForHost(host)) + ",\"counters\":" +
                    CountersJson(SessionFor(host)) + ",\"session\":" +
                    CountersJson(session_total_) + ",\"lifetime\":" +
                    CountersJson(lifetime_) + ",\"sites\":[";
  bool first = true;
  for (const auto& [site, toggles] : sites_) {
    if (!first) out += ",";
    first = false;
    out += "{\"domain\":\"" + JsonEscape(site) + "\",\"toggles\":" +
           TogglesJson(toggles) + ",\"counters\":" +
           CountersJson(SessionFor(site)) + "}";
  }
  out += "],\"lists\":" + (lists_json.empty() ? std::string("null") : lists_json) +
         "}";
  return out;
}

}  // namespace rooted::filter
