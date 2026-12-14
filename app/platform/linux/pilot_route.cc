#include "pilot_route.h"

#include <utility>

#include "include/cef_parser.h"

namespace rooted::linux_pilot {
namespace {
// The common bootstrap reads data-locale before the first paint. Keep the
// generated file byte-for-byte unchanged on disk and never read a user profile.
std::string BindLocale(std::string html, const std::string& locale) {
  if (locale != "en-US" && locale != "ru-RU") return {};
  const auto start = html.find("<html ");
  if (start == std::string::npos) return {};
  const auto end = html.find('>', start);
  const auto attr = html.find(" lang=\"", start);
  if (end == std::string::npos || attr >= end ||
      html.find(" data-locale=", start) < end) return {};
  const auto close = html.find('"', attr + 7);
  if (close >= end) return {};
  html.replace(attr + 7, close - attr - 7, locale + "\" data-locale=\"" + locale);
  return html;
}

}  // namespace

PilotPage::PilotPage(bool wizard, std::string body)
    : wizard(wizard), html(std::move(body)) {}

PilotPage::Resource PilotPage::Resolve(const CefString& request_url) const {
  if (request_url == url()) return Resource::kDocument;
  if (wizard && request_url == "rooted://app/inter-rooted.woff2") return Resource::kFont;
  if (!wizard && request_url == "rooted://app/greeting.js") return Resource::kGreeting;
  return Resource::kDenied;
}

bool PilotRoute::SupportsSetup(const std::string& welcome) {
  // Only a versioned declaration in our generated HTML can enable this route.
  // In particular, the old three-step wizard must never open on Linux.
  constexpr char marker[] = R"(<meta name="rooted-setup" content="session-only-v1">)";
  const auto head = welcome.find("<head>");
  const auto end = welcome.find("</head>", head);
  const auto at = welcome.find(marker, head);
  if (end == std::string::npos || at >= end || welcome.find(marker, at + 1) != std::string::npos)
    return false;
  // Ignore examples and comments in the controlled, unminified build output.
  const auto inside = [&](const char* open, const char* close) {
    const auto start = welcome.rfind(open, at);
    const auto stop = welcome.rfind(close, at);
    return start != std::string::npos && (stop == std::string::npos || start > stop);
  };
  return !inside("<!--", "-->") && !inside("<script", "</script>") && !inside("<style", "</style>");
}

std::unique_ptr<PilotRoute> PilotRoute::Open(bool setup, const std::string& locale,
                                             std::string home, std::string welcome) {
  auto route = std::unique_ptr<PilotRoute>(new PilotRoute());
  if (!setup) {
    auto first = BindLocale(std::move(home), locale);
    if (first.empty()) return nullptr;
    route->Publish(false, std::move(first));
    return route;
  }
  route->setup_ = SetupSession::Create(setup, locale);
  if (!route->setup_ || !SupportsSetup(welcome) || BindLocale(home, locale).empty()) return nullptr;
  auto first = BindLocale(welcome, locale);
  if (first.empty()) return nullptr;
  route->home_ = std::move(home);
  route->welcome_ = std::move(welcome);
  route->Publish(true, std::move(first));
  return route;
}

CefRefPtr<PilotPage> PilotRoute::Current() const {
  std::lock_guard<std::mutex> guard(mutex_);
  return page_;
}

void PilotRoute::Publish(bool wizard, std::string html) {
  CefRefPtr<PilotPage> next = new PilotPage(wizard, std::move(html));
  std::lock_guard<std::mutex> guard(mutex_);
  page_ = next;
}

std::optional<std::string> PilotRoute::Query(const CefString& frame_url, bool main_frame,
                                             bool persistent, const CefString& request) {
  if (!main_frame || persistent || request.empty() || request.length() > 1024 ||
      frame_url != Current()->url()) return std::nullopt;

  if (setup_) {
    const auto previous_locale = setup_->locale();
    const bool pending = setup_->pending();
    auto result = setup_->Query(frame_url, main_frame, persistent, request);
    if (result) {
      // Publish the destination before acknowledging welcomeDone. Design
      // travels separately via the common read-only designGet contract.
      if (pending && !setup_->pending()) {
        Publish(false, BindLocale(std::move(home_), setup_->locale()));
        welcome_.clear();
      } else if (previous_locale != setup_->locale()) {
        Publish(true, BindLocale(welcome_, setup_->locale()));
      }
      return result;
    }
  }
  if (frame_url != SetupSession::kHome) return std::nullopt;
  auto value = CefParseJSON(request, JSON_PARSER_RFC);
  if (!value || value->GetType() != VTYPE_DICTIONARY ||
      value->GetDictionary()->GetString("cmd") != "newtabData") return std::nullopt;
  // This session has no browsing history or statistics providers.
  return R"({"top":[],"stats":{}})";
}

}  // namespace rooted::linux_pilot
