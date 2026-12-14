#include "download_path.h"

#include <fcntl.h>
#include <limits.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string_view>
#include <utility>

namespace rooted::linux_pilot {
namespace {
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
bool VisibleText(std::string_view name) {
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
        value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff) ||
        value < 0x20 || (value >= 0x7f && value <= 0x9f) ||
        value == 0xad || value == 0x61c || value == 0xfeff ||
        (value >= 0x200b && value <= 0x200f) ||
        (value >= 0x2028 && value <= 0x202e) ||
        (value >= 0x2060 && value <= 0x206f))
      return false;
  }
  return true;
}

std::string Lower(std::string name) {
  for (auto& c : name)
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  return name;
}

bool SafePart(const std::string& name) {
  return !name.empty() && name.size() <= 255 && name.front() != '.' &&
         name.front() != ' ' && name.back() != ' ' && name.back() != '.' &&
         name.find_first_of("/\\:") == std::string::npos && VisibleText(name);
}

bool SafeName(const std::string& name) {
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

bool ReservedFolder(const std::string& name) {
  const auto lower = Lower(name);
  for (const auto* folder : {"bin", "sbin", "lib", "lib64", "etc", "autostart",
                             "applications", "systemd", "dbus-1", "rooted-linux-pilot"})
    if (lower == folder) return true;
  return false;
}

bool Below(const std::string& file, const std::string& dir) {
  return file.size() > dir.size() && file[dir.size()] == '/' &&
         file.compare(0, dir.size(), dir) == 0;
}

std::string Base(const char* key) {
  const auto* value = std::getenv(key);
  std::string path = value ? value : "";
  while (path.size() > 1 && path.back() == '/') path.pop_back();
  return path;
}

bool SameNode(const struct stat& a, const struct stat& b) {
  return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

struct Destination {
  Fd parent;
  std::string filename;
  std::string folder;

  bool Open(const std::string& path) {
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
      if (path == base || Below(path, base)) return false;
    }
    const auto slash = path.rfind('/');
    filename = path.substr(slash + 1);
    if (!SafeName(filename)) return false;
    folder = path.substr(0, slash);
    parent.Reset(open("/", kDirectory));
    for (size_t start = 1; start <= slash;) {
      const auto end = path.find('/', start);
      const auto part = path.substr(start, end - start);
      if (!SafePart(part) || (end > home.size() && ReservedFolder(part))) return false;
      parent.Reset(openat(parent.Get(), part.c_str(), kDirectory));
      struct stat st {};
      if (fstat(parent.Get(), &st) != 0 ||
          (st.st_uid != geteuid() && st.st_uid != 0)) return false;
      if (end >= home.size()) {
        if (st.st_uid != geteuid() || (st.st_mode & 0022) || !(st.st_mode & 0100))
          return false;
        if (end == slash && !(st.st_mode & 0200)) return false;
      } else if ((st.st_mode & 0022) && !(st.st_mode & S_ISVTX)) return false;
      start = end + 1;
    }
    struct stat existing {};
    return fstatat(parent.Get(), filename.c_str(), &existing, AT_SYMLINK_NOFOLLOW) != 0 &&
           errno == ENOENT;
  }
};

std::string TemporaryFolder() {
  unsigned char bytes[16];
  ssize_t received;
  do {
    received = getrandom(bytes, sizeof(bytes), 0);
  } while (received < 0 && errno == EINTR);
  if (received != sizeof(bytes)) return {};
  std::string name = ".rooted-transfer-";
  for (const auto byte : bytes) {
    static constexpr char digits[] = "0123456789abcdef";
    name += digits[byte >> 4];
    name += digits[byte & 15];
  }
  return name;
}
}  // namespace

std::string SuggestedDownloadName(const std::string& suggested) {
  return SafeName(suggested) ? suggested : "download";
}

bool NewDownloadPath(const std::string& full_path) {
  Destination selected;
  return selected.Open(full_path);
}

struct DownloadTarget::Impl {
  Destination selected;
  Fd staging;
  std::string chosen;
  std::string temporary;
  std::string path;
  bool finished = false;

  bool OwnDirectory() const {
    struct stat held {}, named {};
    return fstat(staging.Get(), &held) == 0 && S_ISDIR(held.st_mode) &&
           held.st_uid == geteuid() && (held.st_mode & 07777) == 0700 &&
           fstatat(selected.parent.Get(), temporary.c_str(), &named, AT_SYMLINK_NOFOLLOW) == 0 &&
           SameNode(held, named);
  }

  ~Impl() {
    if (!OwnDirectory()) return;
    // Never walk or remove an unfamiliar tree. Only our two expected names.
    if (!finished) {
      unlinkat(staging.Get(), selected.filename.c_str(), 0);
      unlinkat(staging.Get(), (selected.filename + ".crdownload").c_str(), 0);
    }
    unlinkat(selected.parent.Get(), temporary.c_str(), AT_REMOVEDIR);
  }
};

DownloadTarget::DownloadTarget(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
DownloadTarget::~DownloadTarget() = default;

std::unique_ptr<DownloadTarget> DownloadTarget::Reserve(const std::string& chosen) {
  auto impl = std::make_unique<Impl>();
  if (!impl->selected.Open(chosen)) return nullptr;
  impl->chosen = chosen;
  impl->temporary = TemporaryFolder();
  if (impl->temporary.empty() ||
      mkdirat(impl->selected.parent.Get(), impl->temporary.c_str(), 0700) != 0)
    return nullptr;
  impl->staging.Reset(openat(impl->selected.parent.Get(), impl->temporary.c_str(), kDirectory));
  if (!impl->OwnDirectory()) return nullptr;
  // Keep the real extension visible to Chromium. Never use the final pathname
  // as the in-progress output, even when it did not exist at dialog time.
  impl->path = impl->selected.folder + "/" + impl->temporary + "/" + impl->selected.filename;
  return std::unique_ptr<DownloadTarget>(new DownloadTarget(std::move(impl)));
}

const std::string& DownloadTarget::staging_path() const { return impl_->path; }

bool DownloadTarget::Commit(const std::string& completed_path) {
  auto& state = *impl_;
  if (state.finished || completed_path != state.path || !state.OwnDirectory()) return false;
  const auto* leaf = state.selected.filename.c_str();
  Fd file(openat(state.staging.Get(), leaf, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW));
  struct stat data {}, named {}, parent {}, current {};
  if (fstat(file.Get(), &data) != 0 || !S_ISREG(data.st_mode) ||
      data.st_uid != geteuid() || data.st_nlink != 1 || fchmod(file.Get(), 0600) != 0 ||
      fstat(file.Get(), &data) != 0 || (data.st_mode & 07777) != 0600)
    return false;

  // The user may have moved a directory or created the chosen name while
  // Chromium was writing. Recheck the exact parent and source, then publish
  // in one kernel operation. No non-atomic or overwriting fallback.
  Destination check;
  if (!check.Open(state.chosen) ||
      fstat(state.selected.parent.Get(), &parent) != 0 ||
      fstat(check.parent.Get(), &current) != 0 || !SameNode(parent, current) ||
      !state.OwnDirectory() ||
      fstatat(state.staging.Get(), leaf, &named, AT_SYMLINK_NOFOLLOW) != 0 ||
      !SameNode(data, named) || named.st_nlink != 1 ||
      renameat2(state.staging.Get(), leaf, state.selected.parent.Get(), leaf,
                RENAME_NOREPLACE) != 0) return false;
  state.finished = true;
  return true;
}
}  // namespace rooted::linux_pilot
