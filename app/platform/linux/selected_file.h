#pragma once

#include <fcntl.h>
#include <limits.h>
#include <linux/magic.h>
#include <linux/openat2.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#include <unistd.h>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>

namespace rooted::linux_pilot::selected_file {
constexpr int kDirectory = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;

class Fd {
 public:
  explicit Fd(int value = -1) : value_(value) {}
  Fd(const Fd&) = delete;
  Fd& operator=(const Fd&) = delete;
  ~Fd() { Reset(-1); }
  int Get() const { return value_; }
  void Reset(int next) {
    if (value_ >= 0) close(value_);
    value_ = next;
  }
 private:
  int value_;
};

// Linux filenames are byte strings. The dialog and CEF use Unicode: reject
// lossy UTF-8, control characters and invisible direction/extension changes.
inline bool ValidText(std::string_view name, bool document = false) {
  for (size_t i = 0; i < name.size();) {
    const auto first = static_cast<unsigned char>(name[i++]);
    std::uint32_t value = first;
    int more = 0;
    if (first >= 0xf0 && first <= 0xf4) { value &= 7; more = 3; }
    else if (first >= 0xe0 && first <= 0xef) { value &= 15; more = 2; }
    else if (first >= 0xc2 && first <= 0xdf) { value &= 31; more = 1; }
    else if (first >= 0x80) return false;
    for (int n = 0; n < more; ++n) {
      if (i == name.size()) return false;
      const auto part = static_cast<unsigned char>(name[i++]);
      if ((part & 0xc0) != 0x80) return false;
      value = (value << 6) | (part & 63);
    }
    if ((more == 2 && value < 0x800) || (more == 3 && value < 0x10000) ||
        value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return false;
    // Parse document text as UTF-8 first. Apply the stricter name/label
    // policy per extracted row, so one bad title cannot hide other entries.
    if (document) {
      if (value < 0x20 && value != '\n' && value != '\r' && value != '\t' && value != '\f')
        return false;
      continue;
    }
    if (value < 0x20 || (value >= 0x7f && value <= 0x9f) ||
        value == 0xad || value == 0x61c || value == 0xfeff ||
        (value >= 0x200b && value <= 0x200f) ||
        (value >= 0x2028 && value <= 0x202e) ||
        (value >= 0x2060 && value <= 0x206f))
      return false;
  }
  return true;
}

inline std::string Lower(std::string name) {
  for (auto& c : name)
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  return name;
}

inline bool SafePart(const std::string& name) {
  return !name.empty() && name.size() <= 255 && name.front() != '.' &&
         name.front() != ' ' && name.back() != ' ' && name.back() != '.' &&
         name.find_first_of("/\\:") == std::string::npos && ValidText(name);
}

inline bool SafeName(const std::string& name) {
  if (!SafePart(name) || name.size() > 240 || name.front() == '-') return false;
  const auto lower = Lower(name);
  if (lower == "autorun.inf" || lower == "desktop.ini" || lower == "mimeapps.list")
    return false;
  const auto dot = lower.rfind('.');
  if (dot == std::string::npos) return true;
  const auto ext = lower.substr(dot);
  for (const auto* suffix : {".desktop", ".directory", ".service", ".socket",
                             ".timer", ".path", ".mount", ".automount", ".target",
                             ".slice", ".scope", ".swap", ".url", ".lnk", ".scf"})
    if (ext == suffix) return false;
  return true;
}

inline bool ReservedFolder(const std::string& name) {
  const auto lower = Lower(name);
  for (const auto* folder : {"bin", "sbin", "lib", "lib64", "etc", "autostart",
                             "applications", "systemd", "dbus-1", "rooted-linux-pilot"})
    if (lower == folder) return true;
  return false;
}

inline bool Below(const std::string& file, const std::string& dir) {
  return file.size() > dir.size() && file[dir.size()] == '/' &&
         file.compare(0, dir.size(), dir) == 0;
}

inline std::string Base(const char* key) {
  const auto* value = std::getenv(key);
  std::string path = value ? value : "";
  while (path.size() > 1 && path.back() == '/') path.pop_back();
  return path;
}

inline bool SameNode(const struct stat& a, const struct stat& b) {
  return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

enum class Intent { NewDownload, ReadExport };

// Accept bookmark files only on recognised local filesystems. Below HOME
// never traverse a mount, including bind mounts. No less restrictive fallback
// when openat2 is unavailable. The download contract is unchanged.
inline bool LocalFilesystem(int fd) {
  struct statfs info {};
  if (fstatfs(fd, &info) != 0) return false;
  switch (info.f_type) {
    case EXT4_SUPER_MAGIC:  // also ext2 and ext3
    case BTRFS_SUPER_MAGIC:
    case XFS_SUPER_MAGIC:
    case F2FS_SUPER_MAGIC:
    case TMPFS_MAGIC:
    case OVERLAYFS_SUPER_MAGIC:
      return true;
    default:
      return false;
  }
}

inline int OpenLocal(int parent, const char* name, int flags) {
  struct open_how how {};
  how.flags = flags;
  how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_XDEV;
  return static_cast<int>(syscall(SYS_openat2, parent, name, &how, sizeof(how)));
}

// Pin the selected parent once. The caller must independently establish
// absence before saving or validate a single regular file before reading.
struct Selection {
  Fd parent;
  std::string filename;
  std::string folder;

  bool OpenParent(const std::string& path, Intent intent) {
    const bool reading = intent == Intent::ReadExport;
    const auto home = Base("HOME");
    if (getuid() == 0 || getuid() != geteuid() || getgid() != getegid() ||
        home.size() < 2 || home.front() != '/' || !Below(path, home) ||
        path.size() > PATH_MAX - 96) return false;
    // XDG service/profile directories may be configured without a leading dot.
    for (const auto* key : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME",
                            "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"}) {
      const auto raw = Base(key);
      if (raw.empty() || raw.front() != '/') continue;
      auto base = std::filesystem::path(raw).lexically_normal().string();
      while (base.size() > 1 && base.back() == '/') base.pop_back();
      if ((reading && base == "/") || path == base || Below(path, base)) return false;
    }
    const auto slash = path.rfind('/');
    filename = path.substr(slash + 1);
    if (!SafeName(filename)) return false;
    if (reading) {
      const auto dot = filename.rfind('.');
      if (dot == std::string::npos) return false;
      const auto ext = Lower(filename.substr(dot));
      if (ext != ".html" && ext != ".htm") return false;
    }
    folder = path.substr(0, slash);
    parent.Reset(open("/", kDirectory));
    for (size_t start = 1; start <= slash;) {
      const auto end = path.find('/', start);
      const auto part = path.substr(start, end - start);
      if (!SafePart(part) || (end > home.size() && ReservedFolder(part))) return false;
      parent.Reset(reading && end > home.size()
                       ? OpenLocal(parent.Get(), part.c_str(), kDirectory)
                       : openat(parent.Get(), part.c_str(), kDirectory));
      if (reading && !LocalFilesystem(parent.Get())) return false;
      struct stat st {};
      if (fstat(parent.Get(), &st) != 0 ||
          (st.st_uid != geteuid() && st.st_uid != 0)) return false;
      if (end >= home.size()) {
        if (st.st_uid != geteuid() || (st.st_mode & 0022) || !(st.st_mode & 0100))
          return false;
        if (!reading && end == slash && !(st.st_mode & 0200)) return false;
      } else if ((st.st_mode & 0022) && !(st.st_mode & S_ISVTX)) return false;
      start = end + 1;
    }
    return true;
  }
};

}  // namespace rooted::linux_pilot::selected_file
