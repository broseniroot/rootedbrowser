#include "download_path.h"

#include <sys/random.h>

#include <cerrno>
#include <cstdio>
#include <utility>

#include "selected_file.h"

namespace rooted::linux_pilot {
namespace {
using selected_file::Fd;
using selected_file::kDirectory;
using selected_file::SafeName;
using selected_file::SameNode;

struct Destination : selected_file::Selection {
  bool Open(const std::string& path) {
    if (!OpenParent(path, selected_file::Intent::NewDownload)) return false;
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
