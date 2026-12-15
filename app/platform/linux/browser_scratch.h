#pragma once

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>

namespace rooted::linux_pilot {

// Pinned Chromium 144: CreateNewTempDirectory("", ...) appends the first
// component, then ProcessSingleton appends the second and requires a NUL.
// Linux measures bytes, not Unicode characters. FilePath strips trailing '/'.
inline bool NeedsShortTemp(std::string_view dir) {
  constexpr std::string_view suffix = "/org.chromium.Chromium.XXXXXX/SingletonSocket";
  while (!dir.empty() && dir.back() == '/') dir.remove_suffix(1);
  return dir.size() + suffix.size() >= sizeof(sockaddr_un::sun_path);
}

// This is the single-use CEF cache, never a persistent ROOTED profile.
// Pin the directories across CEF startup/shutdown; do not remove a different
// node if an entry has disappeared or been replaced.
class BrowserScratch {
 public:
  BrowserScratch() = default;
  BrowserScratch(const BrowserScratch&) = delete;
  BrowserScratch& operator=(const BrowserScratch&) = delete;

  bool Create() {
    if (created_ || !mkdtemp(path_)) return false;
    created_ = true;
    root_ = open(path_, kFlags);
    if (!Owned(root_, AT_FDCWD, path_)) return false;
    const char* dir = std::getenv("TMPDIR");
    if (!dir || !NeedsShortTemp(dir)) return true;
    // Use the already isolated short profile, not a shared directory,
    // symlink, caller-specified file, or change to the user's environment.
    shortened_ = true;
    if (mkdirat(root_, "tmp", 0700) != 0) return false;
    temp_ = openat(root_, "tmp", kFlags);
    if (!Intact() || setenv("TMPDIR", (std::string(path_) + "/tmp").c_str(), 1)) return false;
    std::cerr << "TMPDIR too long for Chromium sockets; using private session storage\n";
    return true;
  }

  const char* path() const { return path_; }

  ~BrowserScratch() {
    if (!created_) return;
    std::error_code error;
    const bool owned = Intact();
    if (owned) std::filesystem::remove_all(path_, error);
    if (!owned || error) std::cerr << "Cannot safely remove temporary CEF profile\n";
    if (temp_ >= 0) close(temp_);
    if (root_ >= 0) close(root_);
  }

 private:
  static constexpr int kFlags = O_PATH | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;

  static bool Owned(int fd, int parent, const char* name) {
    struct stat held {}, named {};
    return fd >= 0 && !fstat(fd, &held) && !fstatat(parent, name, &named, AT_SYMLINK_NOFOLLOW) &&
           S_ISDIR(held.st_mode) && held.st_uid == geteuid() && (held.st_mode & 07777) == 0700 &&
           held.st_dev == named.st_dev && held.st_ino == named.st_ino;
  }

  bool Intact() const {
    return Owned(root_, AT_FDCWD, path_) && (!shortened_ || Owned(temp_, root_, "tmp"));
  }

  char path_[sizeof("/tmp/rooted-linux-pilot-XXXXXX")] = "/tmp/rooted-linux-pilot-XXXXXX";
  int root_ = -1, temp_ = -1;
  bool created_ = false, shortened_ = false;
};

}  // namespace rooted::linux_pilot
