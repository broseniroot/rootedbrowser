#pragma once

#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include "filter/shields_state.h"

namespace rooted::linux_pilot {

// One per ordinary session or private window. CEF invokes Before on the IO
// thread. Neither the IO side nor the filter ever calls into a CEF view.
class BrowseShields {
 public:
  using Type = filter::ResourceType;
  struct Decision {
    bool block = false;
    std::string url;
    std::string referrer;
  };

  BrowseShields();
  Decision Before(const filter::Request& request, bool safe_get, const std::string& referrer);
  std::string Badge(const std::string& url) const;
  std::string Panel(const std::string& url) const;
  bool Set(const std::string& host, const std::string& key, bool value);
  bool ResetSite(const std::string& host);
  void ResetCounters();

  // Optional independent profile file. Never overwrite a malformed or
  // newer version. Do not store the list of visited sites, just overrides.
  bool Load(const std::string& text);
  std::optional<std::string> Save() const;
  static bool Key(const std::string& key);
  static bool ValidHost(const std::string& host);

 private:
  mutable std::mutex mutex_;
  filter::ShieldsState state_;
  std::optional<std::string> initial_;
};

}  // namespace rooted::linux_pilot
