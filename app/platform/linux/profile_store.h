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
  static std::unique_ptr<ProfileStore> Open(std::string& error);

  ~ProfileStore();
  ProfileStore(const ProfileStore&) = delete;
  ProfileStore& operator=(const ProfileStore&) = delete;

  // Successful reads return an empty string only for an absent state file.
  bool Read(std::string& json, std::string& error);
  bool Write(const std::string& json, std::string& error);

 private:
  explicit ProfileStore(int directory) : directory_(directory) {}
  bool Unchanged() const;

  const int directory_;
  bool ready_ = false;
  bool existed_ = false;
  struct stat observed_ {};
};
}  // namespace rooted::linux_pilot
