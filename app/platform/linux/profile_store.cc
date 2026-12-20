#include "profile_store.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/random.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace rooted::linux_pilot {
namespace {
constexpr int kDirectory = O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW;

class Fd {
 public:
  explicit Fd(int fd) : fd_(fd) {}
  Fd(const Fd&) = delete;
  Fd& operator=(const Fd&) = delete;
  ~Fd() { Reset(-1); }
  int Get() const { return fd_; }
  int Release() { return std::exchange(fd_, -1); }
  void Reset(int fd) {
    if (fd_ >= 0) close(fd_);
    fd_ = fd;
  }

 private:
  int fd_;
};

bool Fail(std::string& error, const char* reason) {
  error = reason;
  return false;
}

bool SafeDirectory(int fd, bool dedicated) {
  struct stat st {};
  if (fstat(fd, &st) != 0 || !S_ISDIR(st.st_mode)) return false;
  if (dedicated)
    return st.st_uid == geteuid() && (st.st_mode & 07777) == 0700;
  // An ordinary home path may include a sticky temporary directory, but
  // another account must not be able to replace an ancestor we accepted.
  return (st.st_uid == 0 || st.st_uid == geteuid()) &&
         (!(st.st_mode & 0022) || (st.st_mode & S_ISVTX));
}

bool StatePath(std::vector<std::string>& parts) {
  const char* state = std::getenv("XDG_STATE_HOME");
  const bool fallback = !state || !*state;
  if (fallback) state = std::getenv("HOME");
  if (!state || *state != '/') return false;
  const std::string base(state);
  if (base.size() > 4096) return false;
  for (unsigned char c : base)
    if (c < 32 || c == 127) return false;
  for (size_t at = 1; at < base.size();) {
    const size_t end = base.find('/', at);
    const auto part = base.substr(at, end - at);
    if (part == "." || part == ".." || part.size() > 255) return false;
    if (!part.empty()) parts.push_back(part);
    if (end == std::string::npos) break;
    at = end + 1;
  }
  if (parts.empty()) return false;
  if (fallback) {
    parts.emplace_back(".local");
    parts.emplace_back("state");
  }
  parts.emplace_back("rooted-linux-pilot");
  parts.emplace_back("profile-v1");
  return true;
}

bool SafeFile(const struct stat& st, size_t limit) {
  return S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
         (st.st_mode & 07777) == 0600 && st.st_nlink == 1 && st.st_size > 0 &&
         st.st_size <= static_cast<off_t>(limit);
}

bool SameFile(const struct stat& a, const struct stat& b, size_t limit) {
  return SafeFile(b, limit) && a.st_dev == b.st_dev && a.st_ino == b.st_ino &&
         a.st_size == b.st_size && a.st_mtim.tv_sec == b.st_mtim.tv_sec &&
         a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
         a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}

std::string TemporaryName() {
  unsigned char bytes[16];
  ssize_t n;
  do {
    n = getrandom(bytes, sizeof(bytes), 0);
  } while (n < 0 && errno == EINTR);
  if (n != sizeof(bytes)) return {};
  constexpr char digits[] = "0123456789abcdef";
  std::string name(".new-");
  for (auto byte : bytes) {
    name += digits[byte >> 4];
    name += digits[byte & 15];
  }
  return name;
}

bool SaveFile(int fd, const std::string& data, size_t limit) {
  for (size_t done = 0; done < data.size();) {
    const auto n = write(fd, data.data() + done, data.size() - done);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
    done += static_cast<size_t>(n);
  }
  struct stat st {};
  return fstat(fd, &st) == 0 && SafeFile(st, limit) &&
         st.st_size == static_cast<off_t>(data.size()) && fsync(fd) == 0;
}
}  // namespace

std::unique_ptr<ProfileStore> ProfileStore::Open(std::string& error) {
  error.clear();
  std::vector<std::string> parts;
  if (geteuid() == 0 || geteuid() != getuid() || getegid() != getgid() ||
      !StatePath(parts)) {
    error = "Local profile requires a regular account and an absolute XDG state path.";
    return nullptr;
  }
  // Walk relative to pinned directory descriptors, never through a symlink.
  Fd parent(open("/", kDirectory));
  if (!SafeDirectory(parent.Get(), false)) {
    error = "Cannot access the local profile filesystem.";
    return nullptr;
  }
  for (size_t i = 0; i < parts.size(); ++i) {
    const auto* name = parts[i].c_str();
    int child = openat(parent.Get(), name, kDirectory);
    if (child == -1 && errno == ENOENT) {
      if (mkdirat(parent.Get(), name, 0700) == 0 || errno == EEXIST)
        child = openat(parent.Get(), name, kDirectory);
    }
    parent.Reset(child);
    if (!SafeDirectory(parent.Get(), i + 2 >= parts.size())) {
      error = "Cannot open a private local profile directory. Check ownership, links and permissions.";
      return nullptr;
    }
  }
  if (flock(parent.Get(), LOCK_EX | LOCK_NB) != 0) {
    error = "Local profile is in use or this filesystem cannot lock it.";
    return nullptr;
  }
  std::string path;
  for (const auto& part : parts) path += "/" + part;
  return std::unique_ptr<ProfileStore>(new ProfileStore(parent.Release(), path));
}

ProfileStore::~ProfileStore() { close(directory_); }

bool ProfileStore::PrepareSiteData(std::string& root, std::string& error) {
  root.clear();
  error.clear();
  // Reject renamed profiles. CEF accepts an absolute path, not our locked fd.
  struct stat held {}, named {};
  if (!state_.ready || !SafeDirectory(directory_, true) ||
      fstat(directory_, &held) || lstat(path_.c_str(), &named) ||
      held.st_dev != named.st_dev || held.st_ino != named.st_ino)
    return Fail(error, "Local profile unavailable or replaced.");
  Fd parent(openat(directory_, ".", kDirectory));
  for (const auto* name : {"site-data-v1", "Web"}) {
    if (mkdirat(parent.Get(), name, 0700) && errno != EEXIST)
      return Fail(error, "Cannot create private site storage.");
    parent.Reset(openat(parent.Get(), name, kDirectory));
    if (!SafeDirectory(parent.Get(), true))
      return Fail(error, "Unsafe site storage. Check ownership, permissions and links.");
  }
  root = path_ + "/site-data-v1";
  return true;
}

bool ProfileStore::Read(std::string& json, std::string& error) {
  appearance_.ready = false;
  ui_prefs_.ready = false;
  session_.ready = false;
  chrome_dock_.ready = false;
  shields_.ready = false;
  return ReadSlot(state_, json, error);
}

bool ProfileStore::Write(const std::string& json, std::string& error) {
  return WriteSlot(state_, json, error);
}

bool ProfileStore::Fresh() const {
  if (!state_.ready || state_.existed || !appearance_.ready || appearance_.existed ||
      !ui_prefs_.ready || ui_prefs_.existed || !SafeDirectory(directory_, true))
    return false;

  // A partial restore, a leftover save or an unknown file is not proof of
  // first use. Inspect names only until the first entry; do not follow
  // links or disturb the locked descriptor's directory offset.
  Fd scan(openat(directory_, ".", kDirectory));
  if (scan.Get() < 0) return false;
  DIR* entries = fdopendir(scan.Get());
  if (!entries) return false;
  scan.Release();  // closedir owns the scan descriptor
  bool empty = false;
  for (;;) {
    errno = 0;
    const auto* entry = readdir(entries);
    if (!entry) {
      empty = errno == 0;
      break;
    }
    if (std::strcmp(entry->d_name, ".") && std::strcmp(entry->d_name, "..")) break;
  }
  return closedir(entries) == 0 && empty && Unchanged(state_) &&
         Unchanged(appearance_) && Unchanged(ui_prefs_);
}

bool ProfileStore::ReadAppearance(std::string& json, std::string& error) {
  return ReadOptional(appearance_, json, error);
}

bool ProfileStore::WriteAppearance(const std::string& json, std::string& error) {
  return WriteOptional(appearance_, json, error);
}

bool ProfileStore::ReadUiPrefs(std::string& json, std::string& error) {
  return ReadOptional(ui_prefs_, json, error);
}

bool ProfileStore::WriteUiPrefs(const std::string& json, std::string& error) {
  return WriteOptional(ui_prefs_, json, error);
}

bool ProfileStore::ReadChromeDock(std::string& json, std::string& error) {
  return ReadOptional(chrome_dock_, json, error);
}

bool ProfileStore::WriteChromeDock(const std::string& json, std::string& error) {
  return WriteOptional(chrome_dock_, json, error);
}

bool ProfileStore::ReadShields(std::string& text, std::string& error) {
  return ReadOptional(shields_, text, error);
}

bool ProfileStore::WriteShields(const std::string& text, std::string& error) {
  return WriteOptional(shields_, text, error);
}

bool ProfileStore::ReadSession(std::string& json, std::string& error) {
  return ReadOptional(session_, json, error);
}

bool ProfileStore::WriteSession(const std::string& json, std::string& error) {
  return WriteOptional(session_, json, error);
}

bool ProfileStore::ReadOptional(Slot& slot, std::string& json, std::string& error) {
  json.clear();
  slot.ready = false;
  if (!state_.ready || !Unchanged(state_))
    return Fail(error, "Read a stable local profile before loading optional settings.");
  return ReadSlot(slot, json, error);
}

bool ProfileStore::WriteOptional(Slot& slot, const std::string& json, std::string& error) {
  if (!state_.ready || !state_.existed || !Unchanged(state_))
    return Fail(error, "Save a stable local profile before saving optional settings.");
  return WriteSlot(slot, json, error);
}

bool ProfileStore::Unchanged(const Slot& slot) const {
  if (!SafeDirectory(directory_, true)) return false;
  struct stat now {};
  if (fstatat(directory_, slot.name, &now, AT_SYMLINK_NOFOLLOW) != 0)
    return !slot.existed && errno == ENOENT;
  return slot.existed && SameFile(slot.observed, now, slot.limit);
}

bool ProfileStore::ReadSlot(Slot& slot, std::string& json, std::string& error) {
  json.clear();
  error.clear();
  slot.ready = false;
  if (!SafeDirectory(directory_, true))
    return Fail(error, "Local profile directory is no longer private.");
  slot.existed = fstatat(directory_, slot.name, &slot.observed, AT_SYMLINK_NOFOLLOW) == 0;
  if (!slot.existed) {
    if (errno != ENOENT) return Fail(error, "Cannot inspect local profile.");
    slot.ready = true;
    return true;
  }
  // A sidecar without a primary profile is not valid for this session.
  if (&slot != &state_ && !state_.existed)
    return Fail(error, "Optional settings have no matching local profile. Existing data kept.");
  if (!SafeFile(slot.observed, slot.limit))
    return Fail(error, "Invalid local profile file, access mode or size.");
  Fd file(openat(directory_, slot.name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK));
  struct stat st {};
  if (fstat(file.Get(), &st) != 0 || !SameFile(slot.observed, st, slot.limit))
    return Fail(error, "Cannot open a stable local profile.");
  std::string data(static_cast<size_t>(st.st_size), '\0');
  for (size_t done = 0; done < data.size();) {
    const auto n = read(file.Get(), data.data() + done, data.size() - done);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return Fail(error, "Cannot read complete local profile.");
    done += static_cast<size_t>(n);
  }
  if (data.find('\0') != std::string::npos || !Unchanged(slot))
    return Fail(error, "Local profile is malformed or changed while reading.");
  json.swap(data);
  slot.ready = true;
  return true;
}

bool ProfileStore::WriteSlot(Slot& slot, const std::string& json, std::string& error) {
  error.clear();
  if (!slot.ready || json.empty() || json.size() > slot.limit ||
      json.find('\0') != std::string::npos)
    return Fail(error, "Refusing to save invalid or unread local profile.");
  if (!Unchanged(slot)) return Fail(error, "Local profile changed. Existing data kept.");
  const auto name = TemporaryName();
  if (name.empty()) return Fail(error, "Cannot allocate a local profile file name.");
  Fd file(openat(directory_, name.c_str(), O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC |
                 O_WRONLY, 0600));
  if (file.Get() < 0) return Fail(error, "Could not create a private local profile file.");
  const bool saved = SaveFile(file.Get(), json, slot.limit);
  const bool closed = close(file.Release()) == 0;
  // Commit only complete, private bytes. Never overwrite an intervening first save.
  if (!saved || !closed || !Unchanged(slot) ||
      (&slot != &state_ && !Unchanged(state_)) ||
      renameat2(directory_, name.c_str(), directory_, slot.name,
                slot.existed ? 0 : RENAME_NOREPLACE) != 0) {
    unlinkat(directory_, name.c_str(), 0);
    return Fail(error, "Cannot save local profile. Existing data kept.");
  }
  slot.existed = true;
  slot.ready = false;
  if (fsync(directory_) != 0 ||
      fstatat(directory_, slot.name, &slot.observed, AT_SYMLINK_NOFOLLOW) != 0 ||
      !SafeFile(slot.observed, slot.limit))
    return Fail(error, "Local profile replaced, but durable storage is not confirmed.");
  slot.ready = true;
  return true;
}
}  // namespace rooted::linux_pilot
