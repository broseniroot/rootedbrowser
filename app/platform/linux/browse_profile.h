#pragma once

#include <optional>
#include <ostream>
#include <string>

#include "browse_policy.h"
#include "profile_store.h"

namespace rooted::linux_pilot {

// Capture with CEF available, then commit plain bytes after orderly shutdown.
// The primary v1 profile is mandatory. The optional files are independent:
// a failed write for one must not suppress a valid change to the other.
class PendingProfile {
 public:
  explicit PendingProfile(const BrowseSession& session)
      : state_(session.EncodeProfile()), save_appearance_(session.appearance_changed()),
        save_ui_(session.ui_prefs_changed()), save_tabs_(session.WillSaveSession()),
        save_dock_(session.chrome_dock_changed()) {
    shields_ = session.shields()->Save();
    if (save_appearance_) appearance_ = session.EncodeAppearance();
    if (save_ui_) ui_ = session.EncodeUiPrefs();
    if (save_tabs_) tabs_ = session.EncodeSession();
    if (save_dock_) dock_ = session.EncodeChromeDock();
  }

  bool Commit(ProfileStore& store, std::ostream& errors) const {
    std::string reason = "could not encode bounded profile";
    if (!state_ || !store.Write(*state_, reason)) {
      errors << "Cannot save local browser profile: " << reason << '\n';
      return false;
    }
    bool ok = true;
    if (shields_ && !store.WriteShields(*shields_, reason)) {
      errors << "Local profile saved, but cannot save Shields: " << reason << '\n';
      ok = false;
    }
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
    if (save_tabs_) {
      reason = "could not encode saved tabs";
      if (!tabs_ || !store.WriteSession(*tabs_, reason)) {
        errors << "Local profile saved, but cannot save open tabs: " << reason << '\n';
        ok = false;
      }
    }
    if (save_dock_) {
      reason = "could not encode tab position";
      if (!dock_ || !store.WriteChromeDock(*dock_, reason)) {
        errors << "Local profile saved, but cannot save tab position: " << reason << '\n';
        ok = false;
      }
    }
    return ok;
  }

 private:
  std::optional<std::string> state_, appearance_, ui_, tabs_, dock_, shields_;
  bool save_appearance_, save_ui_, save_tabs_, save_dock_;
};

}  // namespace rooted::linux_pilot
