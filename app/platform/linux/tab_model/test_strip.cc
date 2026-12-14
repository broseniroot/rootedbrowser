// Fixture only. Node maps four UI commands to records on stdin. View callbacks
// and the decision on the last tab come exclusively from the test, never the page.
#include "tab_model.h"

#include <algorithm>
#include <iostream>
#include <string>

using namespace rooted::linux_pilot;

namespace {
void Emit(const TabModel& model, const Effects& effect, const char* result) {
  // All strings are constants. No renderer input is interpolated.
  std::cout << R"({"result":")" << result << R"(","create":)" << effect.create
            << R"(,"confirm":)" << effect.confirm << R"(,"close":[)";
  for (std::size_t i = 0; i < effect.defer_close.size(); ++i)
    std::cout << (i ? "," : "") << effect.defer_close[i];
  std::cout << R"(],"event":{"type":"tabs","bookmarks":[],"showBar":false,)"
            << R"("audioViz":false,"active":)" << model.active() << R"(,"tabs":[)";
  bool first = true;
  for (const Tab& t : model.tabs()) {
    // In this test only, attach and finish loading happen in the same tick.
    std::cout << (first ? "" : ",") << R"({"id":)" << t.id
              << R"(,"url":"rooted://app/newtab.html","title":"Local )" << t.id
              << R"(","fav":"","star":false,"canBack":false,"canForward":false,)"
              << R"("audible":false,"muted":false,"loading":)"
              << (t.phase == Phase::Creating ? "true" : "false") << "}";
    first = false;
  }
  std::cout << "]}}" << std::endl;
}
}  // namespace

int main() {
  TabIds ids;
  TabModel model(ids);
  const auto initial = model.Open();
  model.Created(initial.create);
  std::string op;
  TabId id;
  while (std::cin >> op >> id) {
    Effects out;
    const char* result = "ok";
    if (op == "ready") {
      // Replaying ready must never create another tab.
    } else if (op == "newTab") {
      out = model.Open();
    } else if (op == "activateTab" || op == "closeTab") {
      const auto& tabs = model.tabs();
      if (std::none_of(tabs.begin(), tabs.end(), [id](const Tab& t) { return t.id == id; })) {
        result = "stale";
      } else if (op == "activateTab") {
        if (!model.Activate(id)) result = "unchanged";
      } else {
        out = model.Close(id);
        if (tabs.size() == 1 && tabs.front().id == id)
          result = out.confirm ? "confirm" : "pending";
      }
    } else if (op == "created") {
      out = model.Created(id);
    } else if (op == "failed") {
      model.Failed(id);
    } else if (op == "closed") {
      out = model.Closed(id);
    } else if (op == "cancel") {
      out = model.Answer(id, false);
    } else {
      return 2;
    }
    if (out.exhausted) return 3;
    Emit(model, out, result);
  }
  return std::cin.eof() ? 0 : 4;
}
