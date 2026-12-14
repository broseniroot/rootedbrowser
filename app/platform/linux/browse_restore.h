#pragma once

#include <string>
#include <utility>
#include <vector>

#include "tab_model/tab_model.h"

namespace rooted::linux_pilot {

// Browser process only. The profile parser owns URL validation. The renderer
// receives counts and host labels, never this vector or an address to replay.
class RestorePlan {
 public:
  bool Configure(std::vector<std::string> tabs, bool existed) {
    if (stage_ != Stage::Off) return false;
    existed_ = existed;
    targets_ = std::move(tabs);
    stage_ = targets_.empty() ? Stage::Record : Stage::Waiting;
    return true;
  }

  bool Claim(TabId seed) {
    if (stage_ != Stage::Waiting || seed <= 0) return false;
    stage_ = Stage::Offered;
    seed_ = seed;
    return true;
  }

  bool Offering(TabId seed) const { return stage_ == Stage::Offered && seed == seed_; }
  const std::vector<std::string>& targets() const { return targets_; }

  // Consume the answer before posting UI work. Closing the prompt, declining,
  // a failed restore or an unanswered prompt must preserve the old file.
  bool Decline(TabId seed) {
    if (!Offering(seed)) return false;
    targets_.clear();
    stage_ = Stage::Preserve;
    return true;
  }

  std::vector<std::string> Accept(TabId seed) {
    if (!Offering(seed)) return {};
    stage_ = Stage::Restoring;
    return std::move(targets_);
  }

  bool Complete(TabId seed) {
    if (stage_ != Stage::Restoring || seed != seed_) return false;
    stage_ = Stage::Record;
    return true;
  }

  bool recording() const { return stage_ == Stage::Record; }
  bool Capture(std::vector<std::string> tabs) {
    if (!recording()) return false;
    targets_ = std::move(tabs);
    stage_ = Stage::Captured;
    return true;
  }
  bool existing() const { return existed_; }
  bool should_write() const {
    return stage_ == Stage::Captured && (existed_ || !targets_.empty());
  }

 private:
  enum class Stage { Off, Waiting, Offered, Restoring, Preserve, Record, Captured };
  Stage stage_ = Stage::Off;
  TabId seed_ = 0;
  bool existed_ = false;
  std::vector<std::string> targets_;
};

// Explicit selection is distinct from becoming the model's active tab.
// Mounting, closing, drag-hover and an optimistic reorder do not grant it.
enum class SavedGesture { None, Click, Shortcut, Button };
struct SavedSelection {
  TabId target, active, shown;
  SavedGesture gesture;
  bool live, focused, visible, modal;
  bool permitted() const {
    return target > 0 && target == active && shown == -target && live && focused &&
           visible && !modal && (gesture == SavedGesture::Click ||
                                gesture == SavedGesture::Shortcut || gesture == SavedGesture::Button);
  }
};

}  // namespace rooted::linux_pilot
