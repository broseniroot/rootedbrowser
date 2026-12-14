#pragma once

#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include "setup_session.h"

namespace rooted::linux_pilot {

// The IO thread pins this immutable page for the lifetime of its byte reader.
// A later wizard acknowledgement may replace the current page on the UI thread.
class PilotPage final : public CefBaseRefCounted {
 public:
  enum class Resource { kDenied, kDocument, kGreeting, kFont };
  PilotPage(bool wizard, std::string body);
  const bool wizard;
  const std::string html;
  const char* url() const { return wizard ? SetupSession::kWelcome : SetupSession::kHome; }
  Resource Resolve(const CefString& request_url) const;

 private:
  IMPLEMENT_REFCOUNTING(PilotPage);
};

class PilotRoute {
 public:
  static bool SupportsSetup(const std::string& welcome);
  static std::unique_ptr<PilotRoute> Open(bool setup, const std::string& locale,
                                          std::string home, std::string welcome);
  CefRefPtr<PilotPage> Current() const;
  // Only on the browser UI thread. Frame metadata comes directly from CEF.
  std::optional<std::string> Query(const CefString& frame_url, bool main_frame,
                                   bool persistent, const CefString& request);

 private:
  PilotRoute() = default;
  void Publish(bool wizard, std::string html);
  mutable std::mutex mutex_;
  CefRefPtr<PilotPage> page_;
  std::optional<SetupSession> setup_;
  std::string home_;
  std::string welcome_;
};

}  // namespace rooted::linux_pilot
