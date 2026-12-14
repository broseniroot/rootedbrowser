#pragma once

#include <algorithm>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "browse_policy.h"

namespace rooted::linux_pilot {

// One instance per window, on the UI thread. Only the CEF main-navigation
// callbacks populate this map. No renderer supplies a retry URL or method.
class PageErrors {
 public:
  enum class Result { Ignore, Browser, Card };

  // OnLoadError has a URL, not a request identifier. If two unfinished
  // requests to the same address overlap, keep Chromium's normal surface:
  // we cannot prove which request failed, so do not offer an extra action.
  void Begin(TabId id, const std::string& url, const std::string& method,
             bool has_body, bool redirect) {
    if (id <= 0) return;
    const auto old = attempts_.find(id);
    auto& pending = superseded_[id];
    if (old != attempts_.end() && !old->second.code && pending.size() < kPendingLimit)
      pending.push_back(Fingerprint(old->second.url));
    End(id);
    const auto canonical = HttpURL(url);
    if (!canonical || *canonical != url) return;
    const bool direct = method == "GET" && !has_body && !redirect &&
        pending.size() < kPendingLimit &&
        std::find(pending.begin(), pending.end(), Fingerprint(url)) == pending.end();
    attempts_.emplace(id, Attempt{url, direct, 0});
  }

  // Only a matching, unambiguous direct GET can become a Home return.
  // Callers that finish a download or an error ignore this result.
  bool Finish(TabId id, const std::string& url) {
    const auto it = attempts_.find(id);
    if (it == attempts_.end() || it->second.code || it->second.url != url) {
      RetireOld(id, url);
      return false;
    }
    const bool direct = it->second.direct;
    End(id);
    return direct;
  }

  Result Fail(TabId id, int code, const std::string& failed_url) {
    const auto it = attempts_.find(id);
    if (it == attempts_.end() || it->second.code || it->second.url != failed_url) {
      RetireOld(id, failed_url);
      return Result::Ignore;
    }
    if (code >= 0 || code == ERR_ABORTED || !it->second.direct || !Kind(code)) {
      End(id);
      return code < 0 && code != ERR_ABORTED ? Result::Browser : Result::Ignore;
    }
    it->second.code = code;
    return Result::Card;
  }

  void Forget(TabId id) {
    End(id);
    superseded_.erase(id);
  }

  void LeaveFailure(TabId id) {
    if (Failed(id)) End(id);
  }

  bool Failed(TabId id) const {
    const auto it = attempts_.find(id);
    return it != attempts_.end() && it->second.code;
  }

  void Dismiss() {
    bound_ = 0;
    visible_ = false;
  }

  // A reused view starts hidden. Acknowledge only after it has replaced
  // the previous contents. Re-selecting even the same tab needs a new ticket.
  std::optional<std::string> Select(TabId active) {
    if (active == bound_) return std::nullopt;
    Dismiss();
    if (!Failed(active) || serial_ == std::numeric_limits<int>::max()) return std::nullopt;
    bound_ = active;
    const int code = attempts_.at(active).code;
    auto data = CefDictionaryValue::Create();
    data->SetString("type", "pageError");
    data->SetString("kind", Kind(code));
    data->SetInt("code", code);
    data->SetInt("ticket", ++serial_);
    return Json(data);  // no request URL, headers, body, referrer or CEF text
  }

  bool Acknowledge(TabId active, int ticket) {
    if (visible_ || !Matches(active, ticket)) return false;
    visible_ = true;
    return true;
  }

  bool Visible(TabId active) const {
    return visible_ && active == bound_ && Failed(active);
  }

  int TicketFor(TabId active) const { return Visible(active) ? serial_ : 0; }

  std::optional<std::string> Take(TabId active, int ticket) {
    if (!visible_ || !Matches(active, ticket)) return std::nullopt;
    auto url = std::move(attempts_.at(active).url);
    End(active);  // consume before calling CEF, including failed dispatches
    return HttpURL(url);
  }

 private:
  struct Attempt {
    std::string url;
    bool direct;
    int code;
  };
  // Intentionally not an interval. No TLS, proxy, authentication, policy,
  // HTTP status or canceled navigation receives a custom retry.
  static const char* Kind(int code) {
    switch (code) {
      case ERR_INTERNET_DISCONNECTED: return "offline";
      case ERR_NAME_NOT_RESOLVED: return "dns";
      case ERR_TIMED_OUT:
      case ERR_CONNECTION_TIMED_OUT: return "timeout";
      case ERR_CONNECTION_CLOSED:
      case ERR_CONNECTION_RESET:
      case ERR_CONNECTION_REFUSED:
      case ERR_CONNECTION_ABORTED:
      case ERR_CONNECTION_FAILED:
      case ERR_ADDRESS_UNREACHABLE:
      case ERR_EMPTY_RESPONSE: return "connection";
      default: return nullptr;
    }
  }
  bool Matches(TabId active, int ticket) const {
    return ticket > 0 && ticket == serial_ && bound_ == active && Failed(active);
  }

  void End(TabId id) {
    if (bound_ == id) Dismiss();
    attempts_.erase(id);
  }

  // An unfinished A may also arrive after A → B → A. Keep only bounded
  // fingerprints, not a list of addresses. A collision can only deny an
  // optional action. On saturation prefer the stock UI until tab close.
  static constexpr size_t kPendingLimit = 8;
  static size_t Fingerprint(const std::string& url) { return std::hash<std::string>{}(url); }
  void RetireOld(TabId id, const std::string& url) {
    auto it = superseded_.find(id);
    if (it == superseded_.end() || it->second.size() >= kPendingLimit) return;
    auto& old = it->second;
    auto record = std::find(old.begin(), old.end(), Fingerprint(url));
    if (record != old.end()) old.erase(record);
  }

  std::map<TabId, std::vector<size_t>> superseded_;
  std::map<TabId, Attempt> attempts_;
  TabId bound_ = 0;
  int serial_ = 0;
  bool visible_ = false;
};

}  // namespace rooted::linux_pilot
