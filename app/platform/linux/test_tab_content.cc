// Produce the actual in-memory document without launching CEF or modifying ui/.
#include "pilot_route.h"
#include "tab_page.h"

#include <fstream>
#include <iostream>
#include <iterator>

using namespace rooted::linux_pilot;

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "Usage: test_tab_content path/to/newtab.html en-US|ru-RU\n";
    return 2;
  }
  std::ifstream input(argv[1], std::ios::binary);
  const std::string source(std::istreambuf_iterator<char>(input), {});
  auto body = MakeTabContent(source, argv[2]);
  if (body.empty()) {
    std::cerr << "Invalid New Tab template or locale\n";
    return 1;
  }
  if (!MakeTabContent(body, argv[2]).empty() || !MakeTabContent(source, "bad").empty()) return 1;
  for (const std::string mark : {"</head>\n<body>", "</script>\n</body>\n</html>",
                                 R"(id="q")", R"(action="https://duckduckgo.com/")",
                                 "[hidden] { display: none !important; }"}) {
    std::string changed = source;
    const auto pos = changed.find(mark);
    if (pos == std::string::npos) return 1;
    changed.erase(pos, mark.size());
    if (!MakeTabContent(changed, argv[2]).empty()) return 1;
  }
  if (SupportsLocalPage("") || SupportsLocalPage("// rooted-local-page-v1\n   ") ||
      SupportsLocalPage("// rooted-local-page-v2\nalert") ||
      !SupportsLocalPage("// rooted-local-page-v1\n'use strict';") ||
      FindStripAsset("rooted://app/local-page.js")) return 1;
  const auto route = PilotRoute::Open(false, argv[2], std::move(body), {});
  if (!route) return 1;
  std::cout << route->Current()->html;
  return std::cout ? 0 : 1;
}
