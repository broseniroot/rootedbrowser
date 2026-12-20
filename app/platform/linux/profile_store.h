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
  static constexpr size_t kMaxChromeDockBytes = 1024;
  static constexpr size_t kMaxSessionBytes = 128 * 1024;
  static std::unique_ptr<ProfileStore> Open(std::string& error);

  // Only called for an explicitly persistent ordinary web session. Never
  // let Chromium use the directory that contains our application state.
  bool PrepareSiteData(std::string& root, std::string& error);

  ~ProfileStore();
  ProfileStore(const ProfileStore&) = delete;
  ProfileStore& operator=(const ProfileStore&) = delete;

  // Successful reads return an empty string only for an absent state file.
  bool Read(std::string& json, std::string& error);
  bool Write(const std::string& json, std::string& error);

  // Call after reading state, appearance and preferences. Only a verified
  // empty directory under the lock is a first run. This never reads session
  // contents or creates a "wizard done" file.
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

  // Independent of colours and UI scale, so rollback can ignore it.
  bool ReadChromeDock(std::string& json, std::string& error);
  bool WriteChromeDock(const std::string& json, std::string& error);

  // Only --local-profile --remember-tabs reads or saves this independent
  // file. Its existence is not permission to reopen any site. Do not save
  // after a failed parse, an unanswered prompt or a declined restoration.
  bool ReadSession(std::string& json, std::string& error);
  bool ReadShields(std::string& text, std::string& error);
  bool WriteShields(const std::string& text, std::string& error);
  bool WriteSession(const std::string& json, std::string& error);

 private:
  // Only these internal slots may name a destination. Track each file
  // separately under the same session lock and pinned directory descriptor.
  struct Slot {
    const char* name;
    size_t limit;
    bool ready = false;
    bool existed = false;
    struct stat observed {};
  };
  ProfileStore(int directory, const std::string& path) : directory_(directory), path_(path) {}
  bool Unchanged(const Slot& slot) const;
  bool ReadOptional(Slot& slot, std::string& json, std::string& error);
  bool WriteOptional(Slot& slot, const std::string& json, std::string& error);
  bool ReadSlot(Slot& slot, std::string& json, std::string& error);
  bool WriteSlot(Slot& slot, const std::string& json, std::string& error);

  const int directory_;
  const std::string path_;
  Slot state_{"state.json", kMaxBytes};
  Slot appearance_{"appearance-v1.json", kMaxAppearanceBytes};
  Slot ui_prefs_{"ui-prefs-v1.json", kMaxUiPrefsBytes};
  Slot session_{"session-v1.json", kMaxSessionBytes};
  Slot shields_{"shields-v1.cfg", 64 * 1024};
  Slot chrome_dock_{"chrome-dock-v1.json", kMaxChromeDockBytes};
};
}  // namespace rooted::linux_pilot
