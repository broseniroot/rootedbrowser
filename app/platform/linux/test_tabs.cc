// Emit the same strip as the host without adding a test switch to the pilot.
#include "tab_page.h"

#include <fstream>
#include <iostream>
#include <iterator>

using namespace rooted::linux_pilot;

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "Usage: test_tabs path/to/index.html en-US|ru-RU\n";
    return 2;
  }
  std::ifstream input(argv[1], std::ios::binary);
  std::string source(std::istreambuf_iterator<char>(input), {});
  const auto html = MakeStrip(source, argv[2]);
  if (html.empty()) {
    std::cerr << "Unsupported strip template or locale\n";
    return 1;
  }
  if (!MakeStrip(source, "es-ES").empty() || !MakeStrip(html, argv[2]).empty()) return 1;
  for (const std::string mark : {R"(<script src="omnibox-core.js"></script>)",
                                 R"(<script src="omnibox.js"></script>)",
                                 R"(<script src="app.js"></script>)",
                                 R"(<link rel="stylesheet" href="app.css">)"}) {
    std::string changed = source;
    changed.erase(changed.find(mark), mark.size());
    if (!MakeStrip(changed, argv[2]).empty()) return 1;
    changed = source;
    changed.insert(changed.find(mark), mark);
    if (!MakeStrip(changed, argv[2]).empty()) return 1;
  }
  for (const char* url : {"rooted://app/omnibox.js", "rooted://app/omnibox-worker.js",
                          "rooted://app/newtab.html", "rooted://app/app.css?a",
                          "rooted://app/local-tabs.js#x", "rooted://app/../app.js",
                          "https://app/app.js", "rooted://app/greeting.js"})
    if (FindStripAsset(url)) return 1;
  for (const char* file : {"app.css","app.js","local-tabs.css","local-tabs.js","inter-rooted.woff2"})
    if (!FindStripAsset(std::string("rooted://app/") + file)) return 1;
  std::cout << html;
  return std::cout ? 0 : 1;
}
