#pragma once

#include <optional>
#include <ostream>
#include <string>

#include "browse_policy.h"
#include "profile_store.h"

namespace rooted::linux_pilot {

// Capture with CEF available, then commit plain bytes after orderly shutdown.
// The primary v1 profile is mandatory. The two optional files are independent:
// a failed write for one must not suppress a valid change to the other.
class PendingProfile {
 public:
  explicit PendingProfile(const BrowseSession& session)
      : state_(session.EncodeProfile()), save_appearance_(session.appearance_changed()),
        save_ui_(session.ui_prefs_changed()) {
    if (save_appearance_) appearance_ = session.EncodeAppearance();
    if (save_ui_) ui_ = session.EncodeUiPrefs();
  }

  bool Commit(ProfileStore& store, std::ostream& errors) const {
    std::string reason = "could not encode bounded profile";
    if (!state_ || !store.Write(*state_, reason)) {
      errors << "Cannot save local browser profile: " << reason << '\n';
      return false;
    }
    bool ok = true;
    if (save_appearance_) {
      reason = "could not encode the theme and accent";
      if (!appearance_ || !store.WriteAppearance(*appearance_, reason)) {
        errors << "Local profile saved, but cannot save appearance: " << reason << '\n';
        ok = false;
      }
    }
    if (save_ui_) {
      reason = "could not encode UI preferences";
      if (!ui_ || !store.WriteUiPrefs(*ui_, reason)) {
        errors << "Local profile saved, but cannot save UI preferences: " << reason << '\n';
        ok = false;
      }
    }
    return ok;
  }

 private:
  std::optional<std::string> state_, appearance_, ui_;
  bool save_appearance_, save_ui_;
};

}  // namespace rooted::linux_pilot
