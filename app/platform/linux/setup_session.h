#pragma once

#include <optional>
#include <string>

#include "include/cef_base.h"

namespace rooted::linux_pilot {

// One instance per explicitly requested setup. The browser UI thread owns it;
// never pass it to an IO-thread resource handler. Only the validated locale,
// theme and revision survive a step. Nothing is read from or written to disk.
class SetupSession {
 public:
  static constexpr char kWelcome[] = "rooted://app/welcome.html";
  static constexpr char kHome[] = "rooted://app/newtab.html";

  static std::optional<SetupSession> Create(bool requested, const std::string& locale);

  const std::string& locale() const { return locale_; }
  const std::string& theme() const { return theme_; }
  int revision() const { return revision_; }
  bool pending() const { return step_ != Step::kDone; }
  const char* page() const { return pending() ? kWelcome : kHome; }

  // The caller must supply actual frame metadata, never values from the JSON
  // request. nullopt means deny. This is not a general settings dispatcher.
  std::optional<std::string> Query(const CefString& frame_url, bool main_frame,
                                   bool persistent, const CefString& request);

 private:
  enum class Step { kLanguage, kTheme, kConfirm, kDone };
  explicit SetupSession(const std::string& locale) : locale_(locale) {}
  std::string Design() const;

  Step step_ = Step::kLanguage;
  std::string locale_;
  std::string theme_ = "dark";
  int revision_ = 0;
};

}  // namespace rooted::linux_pilot
