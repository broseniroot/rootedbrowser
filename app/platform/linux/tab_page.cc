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

bool SupportsLocalPage(const std::string& script) {
  constexpr char marker[] = "// rooted-local-page-v1\n";
  return script.find(marker) == 0 && Once(script, marker) &&
         script.find_first_not_of(" \r\n\t", sizeof(marker) - 1) != std::string::npos;
}

std::string MakeTabContent(std::string html, const std::string& locale) {
  // Bind only the generated document, before the regular locale injection.
  // The static status is outside the gate. Blocked/failed JS cannot reveal
  // live controls or a search action on either the first or a later frame.
  const std::string head = "<!doctype html>\n<html lang=\"ru\" data-theme=\"dark\" data-accent=\"mint\">";
  const std::string body = "</head>\n<body>";
  const std::string tail = "</script>\n</body>\n</html>";
  const std::string form = R"(<form class="search" id="searchForm" role="search" autocomplete="off")";
  const std::string action = R"( action="https://duckduckgo.com/" method="get" target="_blank")";
  if ((locale != "en-US" && locale != "ru-RU") || html.find(head) != 0 ||
      !Once(html, head) || !Once(html, body) || !Once(html, tail) ||
      !Once(html, form + action + ">") || !Once(html, R"(id="q")") ||
      !Once(html, "[hidden] { display: none !important; }") ||
      html.find(form) <= html.find(body) || html.find(form) >= html.find(tail) ||
      html.find_first_not_of(" \r\n\t", html.find(tail) + tail.size()) != std::string::npos ||
      html.find("data-rooted-local-tabs") != std::string::npos ||
      html.find("local-page.js") != std::string::npos ||
      html.find("local-status") != std::string::npos ||
      html.find("local-content") != std::string::npos) return {};
  const std::string status = locale == "ru-RU" ? "Вкладка пока недоступна."
                                               : "This tab is not available yet.";
  html.insert(html.find(tail) + sizeof("</script>\n") - 1,
              R"(</div><script src="local-page.js"></script>)");
  html.erase(html.find(form + action) + form.size(), action.size());
  html.insert(html.find(body) + body.size(),
              R"(<p id="local-status" role="status" style="padding:24px">)" + status +
              R"(</p><div id="local-content" hidden inert>)");
  html.insert(head.size() - 1, R"( data-rooted-local-tabs="1")");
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
