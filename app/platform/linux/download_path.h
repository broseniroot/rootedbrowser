#pragma once

#include <memory>
#include <string>

namespace rooted::linux_pilot {

// Never treat a server-provided name as a path or an implicit save action.
std::string SuggestedDownloadName(const std::string& suggested);

// A preflight, not a reservation. Only Commit can publish a completed file.
bool NewDownloadPath(const std::string& full_path);

// Create only after a trusted, user-confirmed Save As callback. Hand CEF the
// private staging_path(), not the selected destination. Keep the target until
// completion/cancellation. Commit requires the exact CEF completion path and
// atomically refuses to overwrite an intervening file or link.
class DownloadTarget {
 public:
  static std::unique_ptr<DownloadTarget> Reserve(const std::string& chosen);
  ~DownloadTarget();
  DownloadTarget(const DownloadTarget&) = delete;
  DownloadTarget& operator=(const DownloadTarget&) = delete;
  const std::string& staging_path() const;
  bool Commit(const std::string& completed_path);

 private:
  struct Impl;
  explicit DownloadTarget(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

}  // namespace rooted::linux_pilot
