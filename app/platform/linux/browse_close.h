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
  // Present only for a user closing the sole tab. A regular WM request
  // for a one-tab window still needs no prompt absent active transfers.
  bool from_tab = false;
  LastTab mode = LastTab::Confirm;
  void FromTab(LastTab choice) { from_tab = true; mode = choice; }
  bool Risk() const {
    return tabs.size() > 1 || !transfers.empty() || (from_tab && mode == LastTab::Confirm);
  }
  bool Same(const CloseContents& other) const {
    return tabs == other.tabs && transfers == other.transfers &&
           from_tab == other.from_tab && (!from_tab || mode == other.mode);
  }
};

// The Linux transfer belongs to its source tab. Even replacing that tab
// would cancel its download. Keep therefore cannot silently replace it.
enum class LastAction { Refuse, Replace, WaitForTransfer, Ask, Close };
inline LastAction LastDecision(TabId id, const CloseContents& now) {
  if (!now.from_tab || id <= 0 || now.tabs.size() != 1 || now.tabs.front() != id) return LastAction::Refuse;
  if (now.mode == LastTab::Keep)
    return now.transfers.empty() ? LastAction::Replace : LastAction::WaitForTransfer;
  if (now.mode == LastTab::Confirm) return LastAction::Ask;
  if (now.mode == LastTab::CloseWindow)
    return now.transfers.empty() ? LastAction::Close : LastAction::Ask;
  return LastAction::Refuse;
}

// One instance per window. Both a WM close and Ctrl+Shift+W go through
// CanClose. Even after an explicit Yes, compare again in that callback.
class CloseGate {
 public:
  enum class Action { Allow, Show, Wait, Cancel };
  struct Prompt { int ticket, count, downloads; };

  bool pending() const { return phase_ != Phase::Idle; }
  bool visible() const { return phase_ == Phase::Visible; }
  bool last_tab() const { return previous_.from_tab; }
  bool approved(int ticket) const { return phase_ == Phase::Approved && serial_ == ticket; }

  Action Request(CloseContents now) {
    // Turning a single-tab decision into a window-wide action after the
    // target or preference changed could close unrelated work.
    if ((last_tab() && (!now.from_tab || previous_.mode != now.mode || previous_.tabs != now.tabs)) ||
        (now.from_tab && (now.tabs.size() != 1 || now.tabs.front() <= 0 ||
                          (now.mode != LastTab::Confirm && now.mode != LastTab::CloseWindow)))) {
      Cancel();
      return Action::Cancel;
    }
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
