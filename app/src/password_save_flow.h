#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace rooted {
// Browser-process policy only: no CEF/Windows dependencies and no credentials.
// The caller must validate native ownership, current TLS/origin and source frame
// before Navigate/Capture. This exact production state machine is tested offline.
struct PasswordSaveFlow {
  using Tick = std::uint64_t;
  static constexpr Tick kLifetime = 60000;
  static constexpr Tick kHandoffGrace = 2000;
  static constexpr int kMaxRedirects = 10;
  enum Phase { Registered, Captured, Checking, Consent, Rechecking,
               Navigating, DestinationConsent, Cancelled };
  Phase phase = Registered;
  Tick expires = 0, handoff_deadline = 0;
  bool live = true, candidate = false, released = false, loaded = false, stopped = false;
  int redirects = 0;
  std::string action, destination, first_target;
  std::vector<std::string> superseded;

  static std::string Resource(const std::string& url) { return url.substr(0, url.find('#')); }
  bool InNavigation() const { return phase == Navigating || phase == DestinationConsent; }
  bool Expired(Tick now) const {
    return !live || (expires && now >= expires) || (handoff_deadline && now >= handoff_deadline);
  }
  void Cancel() { live = false; phase = Cancelled; }
  bool Capture(Tick now, Tick deadline, const std::string& target) {
    if (Expired(now) || candidate || (phase != Registered && phase != Navigating) ||
        deadline <= now || deadline - now > kLifetime || target.empty() ||
        (phase == Navigating && Resource(target) != Resource(first_target))) return false;
    action = target;
    expires = expires ? (std::min)(expires, deadline) : deadline;
    candidate = true;
    if (phase == Navigating) handoff_deadline = 0;
    else phase = Captured;
    return true;
  }
  bool Navigate(Tick now, const std::string& target, const std::string& method, bool redirect) {
    if (Expired(now) || target.empty()) return false;
    if (phase == Navigating) {
      if (!redirect || loaded || redirects >= kMaxRedirects ||
          (method != "GET" && method != "POST")) return false;
      superseded.push_back(destination); ++redirects;
    } else {
      if ((phase != Registered && phase != Captured && phase != Checking && phase != Consent && phase != DestinationConsent) || redirect ||
          (candidate ? (method != "GET" && method != "POST") : method != "POST")) return false;
      first_target = target;
      if (!expires) expires = now + kLifetime;
      phase = Navigating;
    }
    destination = target; loaded = false; stopped = false;
    // The POST and IPC may cross, but never wait indefinitely for missing IPC.
    // Redirects do not extend the original two-second rendezvous deadline.
    if (candidate) handoff_deadline = 0;
    else if (!handoff_deadline) handoff_deadline = now + kHandoffGrace;
    return true;
  }
  bool Release(Tick now) {
    if (Expired(now) || phase == Rechecking) return false;
    released = true;
    if (!InNavigation() && !handoff_deadline) handoff_deadline = now + kHandoffGrace;
    return true;
  }
  bool BeginCheck(Tick now) {
    if (Expired(now) || released || phase != Captured) return false;
    phase = Checking; return true;
  }
  bool Load(Tick now, const std::string& url, int status) {
    if (Expired(now) || phase != Navigating || url != destination ||
        status < 200 || status >= 300 || status == 204 || status == 205) return false;
    loaded = true; return true;
  }
  void Stopped() { if (phase == Navigating) stopped = true; }
  bool Ready(Tick now) const {
    return !Expired(now) && phase == Navigating && candidate && loaded && stopped;
  }
  bool SupersededAbort(const std::string& url, bool aborted) const {
    return aborted && live && phase == Navigating && !loaded && url != destination &&
        std::find(superseded.begin(), superseded.end(), url) != superseded.end();
  }
};
}  // namespace rooted
