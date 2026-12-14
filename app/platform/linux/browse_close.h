#pragma once

#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "tab_model/tab_model.h"

namespace rooted::linux_pilot {

// The window owns this snapshot. No titles, addresses, download paths or
// transfer IDs go to the renderer. Equality compares identities, not counts.
struct CloseContents {
  std::vector<TabId> tabs;
  std::vector<int> transfers;
  bool Risk() const { return tabs.size() > 1 || !transfers.empty(); }
  bool Same(const CloseContents& other) const {
    return tabs == other.tabs && transfers == other.transfers;
  }
};

// One instance per window. Both a WM close and Ctrl+Shift+W go through
// CanClose. Even after an explicit Yes, compare again in that callback.
class CloseGate {
 public:
  enum class Action { Allow, Show, Wait, Cancel };
  struct Prompt { int ticket, count, downloads; };

  bool pending() const { return phase_ != Phase::Idle; }
  bool visible() const { return phase_ == Phase::Visible; }
  bool approved(int ticket) const { return phase_ == Phase::Approved && serial_ == ticket; }

  Action Request(CloseContents now) {
    if (!pending() && !now.Risk()) return Action::Allow;
    if (pending() && previous_.Same(now)) {
      if (phase_ != Phase::Approved) return Action::Wait;
      Cancel();
      return Action::Allow;
    }
    // Never convert a stale Yes into a close, even if a transfer has
    // just finished and this window no longer needs a warning.
    Cancel();
    if (!now.Risk() || serial_ == std::numeric_limits<int>::max()) return Action::Cancel;
    ++serial_;
    previous_ = std::move(now);
    phase_ = Phase::Queued;
    return Action::Show;
  }

  // A change while rendering or after acceptance revokes the old grant.
  // Routine progress updates cannot authorize a close or replace a ticket.
  Action Review(CloseContents now) {
    return !pending() || previous_.Same(now) ? Action::Wait : Request(std::move(now));
  }

  std::optional<Prompt> Present() {
    if (phase_ != Phase::Queued) return std::nullopt;
    phase_ = Phase::Rendering;
    return Prompt{serial_, static_cast<int>(previous_.tabs.size()),
                  static_cast<int>(previous_.transfers.size())};
  }

  bool Presented(int ticket) {
    if (phase_ != Phase::Rendering || ticket != serial_) return false;
    phase_ = Phase::Visible;
    return true;
  }

  bool Answer(int ticket, bool yes, const CloseContents& now) {
    if (!visible() || ticket != serial_) return false;
    if (!yes) Cancel();
    else if (previous_.Same(now)) phase_ = Phase::Approved;
    else return false;
    return true;
  }

  void Cancel() {
    previous_ = {};
    phase_ = Phase::Idle;
  }

 private:
  enum class Phase { Idle, Queued, Rendering, Visible, Approved };
  CloseContents previous_;
  Phase phase_ = Phase::Idle;
  int serial_ = 0;
};

}  // namespace rooted::linux_pilot
