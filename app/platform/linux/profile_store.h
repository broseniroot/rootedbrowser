#pragma once

#include <sys/stat.h>

#include <cstddef>
#include <memory>
#include <string>

namespace rooted::linux_pilot {

// Only for explicit --browse --local-profile, in the browser process. The
// caller validates the JSON schema and must not write after a schema error.
// Keep this handle alive for the session: one writer per private directory.
class ProfileStore {
 public:
  static constexpr size_t kMaxBytes = 8 * 1024 * 1024;
  static constexpr size_t kMaxAppearanceBytes = 1024;
  static constexpr size_t kMaxUiPrefsBytes = 1024;
  static std::unique_ptr<ProfileStore> Open(std::string& error);

  ~ProfileStore();
  ProfileStore(const ProfileStore&) = delete;
  ProfileStore& operator=(const ProfileStore&) = delete;

  // Successful reads return an empty string only for an absent state file.
  bool Read(std::string& json, std::string& error);
  bool Write(const std::string& json, std::string& error);

  // Call after all three reads, under this store's lock. Only a verified
  // empty directory is a first run. This never creates a "wizard done" file.
  bool Fresh() const;

  // The independent sidecar is optional: a failure must not block the v1
  // profile. Read the profile first, then explicitly read this file. On
  // first use, write the main state before saving an opted-in color change.
  bool ReadAppearance(std::string& json, std::string& error);
  bool WriteAppearance(const std::string& json, std::string& error);

  // UI scale and the last-tab choice are independent of the color file.
  // A missing optional file is not created unless that setting changes.
  bool ReadUiPrefs(std::string& json, std::string& error);
  bool WriteUiPrefs(const std::string& json, std::string& error);

 private:
  // Only these three internal slots may name a destination. Track each file
  // separately under the same session lock and pinned directory descriptor.
  struct Slot {
    const char* name;
    size_t limit;
    bool ready = false;
    bool existed = false;
    struct stat observed {};
  };
  explicit ProfileStore(int directory) : directory_(directory) {}
  bool Unchanged(const Slot& slot) const;
  bool ReadOptional(Slot& slot, std::string& json, std::string& error);
  bool WriteOptional(Slot& slot, const std::string& json, std::string& error);
  bool ReadSlot(Slot& slot, std::string& json, std::string& error);
  bool WriteSlot(Slot& slot, const std::string& json, std::string& error);

  const int directory_;
  Slot state_{"state.json", kMaxBytes};
  Slot appearance_{"appearance-v1.json", kMaxAppearanceBytes};
  Slot ui_prefs_{"ui-prefs-v1.json", kMaxUiPrefsBytes};
};
}  // namespace rooted::linux_pilot
