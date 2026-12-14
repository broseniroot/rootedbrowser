#include "setup_session.h"

#include <limits>

#include "include/cef_parser.h"

namespace rooted::linux_pilot {
namespace {
bool ValidLocale(const std::string& locale) {
  return locale == "en-US" || locale == "ru-RU";
}
}  // namespace

std::optional<SetupSession> SetupSession::Create(bool requested, const std::string& locale) {
  if (!requested || !ValidLocale(locale)) return std::nullopt;
  return SetupSession(locale);
}

std::string SetupSession::Design() const {
  // RootedDesign normalizes the remaining defaults. Do not accept design
  // objects, URLs, CSS, imported data or profile identifiers from the caller.
  return R"({"api":"rooted.design/v1","revision":)" + std::to_string(revision_) +
         R"(,"appearance":{"theme":")" + theme_ + R"(","accent":"mint"}})";
}

std::optional<std::string> SetupSession::Query(const CefString& frame_url, bool main_frame,
                                               bool persistent, const CefString& request) {
  if (!main_frame || persistent || frame_url != page() ||
      request.empty() || request.length() > 1024) return std::nullopt;
  const auto value = CefParseJSON(request, JSON_PARSER_RFC);
  if (!value || value->GetType() != VTYPE_DICTIONARY) return std::nullopt;
  const auto fields = value->GetDictionary();
  if (fields->GetType("cmd") != VTYPE_STRING) return std::nullopt;
  const auto cmd = fields->GetString("cmd");
  const auto count = fields->GetSize();

  // design-api.js asks before the wizard loads as well as on the New Tab.
  if (cmd == "designGet" && count == 1) return Design();
  if (!pending()) return std::nullopt;
  if (cmd == "welcomeStatus" && count == 1) {
    return R"({"pending":true,"sessionOnly":true,"locale":")" + locale_ + R"("})";
  }
  if (cmd == "setSetting" && count == 3 &&
      fields->GetType("k") == VTYPE_STRING && fields->GetString("k") == "locale" &&
      fields->GetType("v") == VTYPE_STRING) {
    const auto locale = fields->GetString("v").ToString();
    if (!ValidLocale(locale)) return std::nullopt;
    locale_ = locale;
    // Back/Continue must reconfirm the theme before finishing.
    step_ = Step::kTheme;
    return R"({"locale":")" + locale_ + R"("})";
  }
  if (cmd == "welcomeTheme" && count == 3 && step_ != Step::kLanguage &&
      fields->GetType("expectedRevision") == VTYPE_INT &&
      fields->GetInt("expectedRevision") == revision_ &&
      revision_ < std::numeric_limits<int>::max() && fields->GetType("theme") == VTYPE_STRING) {
    const auto theme = fields->GetString("theme").ToString();
    if (theme != "dark" && theme != "light" && theme != "system") return std::nullopt;
    theme_ = theme;
    ++revision_;
    step_ = Step::kConfirm;
    return Design();
  }
  if (cmd == "welcomeDone" && count == 2 && step_ == Step::kConfirm &&
      fields->GetType("action") == VTYPE_STRING && fields->GetString("action") == "skip") {
    step_ = Step::kDone;
    return R"({"done":true})";
  }
  return std::nullopt;
}

}  // namespace rooted::linux_pilot
