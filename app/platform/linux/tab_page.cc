#include "tab_page.h"

#include "tab_model/tab_protocol.h"

namespace rooted::linux_pilot {
namespace {
bool Once(const std::string& source, const std::string& text) {
  const auto pos = source.find(text);
  return pos != std::string::npos && source.find(text, pos + text.size()) == std::string::npos;
}
}  // namespace

std::string MakeStrip(std::string html, const std::string& locale) {
  const std::string head = R"(<!doctype html><html lang="ru"><head>)";
  const std::string css = R"(<link rel="stylesheet" href="app.css">)";
  const std::string app = R"(<script src="app.js"></script>)";
  const std::string core = R"(<script src="omnibox-core.js"></script>)";
  const std::string omni = R"(<script src="omnibox.js"></script>)";
  const auto tail = app + core + omni + "</body></html>";
  if ((locale != "en-US" && locale != "ru-RU") || html.find(head) != 0 ||
      !Once(html, head) || !Once(html, css) || html.find(css) >= html.find("</head>") ||
      html.find("</head>") == std::string::npos || !Once(html, app) || !Once(html, core) ||
      !Once(html, omni) || !Once(html, tail) ||
      html.find_first_not_of(" \r\n\t", html.find(tail) + tail.size()) != std::string::npos ||
      html.find("data-rooted-local-tabs") != std::string::npos ||
      html.find("data-rooted-tab-limit") != std::string::npos ||
      html.find("local-tabs.js") != std::string::npos ||
      html.find("local-tabs.css") != std::string::npos) return {};
  html.replace(html.find(tail), tail.size(),
               R"(<script src="local-tabs.js"></script>)" + app + "</body></html>");
  html.insert(html.find(css) + css.size(), R"(<link rel="stylesheet" href="local-tabs.css">)");
  html.replace(0, head.size(), "<!doctype html><html lang=\"" + locale + "\" data-locale=\"" +
               locale + "\" data-rooted-local-tabs=\"1\" data-rooted-tab-limit=\"" +
               std::to_string(kTabLimit) + "\"><head>");
  return html;
}

const StripAsset* FindStripAsset(const std::string& url) {
  static constexpr StripAsset assets[] = {
      {"app.css", "text/css"}, {"local-tabs.css", "text/css"},
      {"app.js", "text/javascript"}, {"local-tabs.js", "text/javascript"},
      {"inter-rooted.woff2", "font/woff2"}};
  for (const auto& asset : assets)
    if (url == std::string("rooted://app/") + asset.file) return &asset;
  return nullptr;
}

}  // namespace rooted::linux_pilot
