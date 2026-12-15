// Deterministic C++ policy test; no real CEF, renderer, sockets, or pixels.
#include "browse_presentation.h"
#include "cold_web_gate.h"

#include <cstdlib>
#include <iostream>
#include <map>
#include <string>

namespace {
using namespace rooted::linux_pilot;
int count;
void check(bool pass, const char* text) {
  ++count;
  if (pass) return;
  std::cerr << "FAIL cold web: " << text << '\n';
  std::exit(1);
}
#define CHECK(v) check(static_cast<bool>(v), #v)

struct View {
  bool visible;
  bool IsValid() const { return true; }
  bool IsAttached() const { return true; }
  bool IsVisible() const { return visible; }
  void SetVisible(bool state) { visible = state; }
};
const ColdWebKey first{2, 102, "first-main", 11};
constexpr char start[] = "http://127.0.0.1:9/start";
constexpr char next[] = "https://fixture.invalid/final";

void VisibilityAgainstPreviousPolicy() {
  ColdWebGate gate;
  CHECK(gate.Arm(first, start, false, false));
  View a{true}, b{false};
  const std::map<TabId, View*> views{{1, &a}, {2, &b}};
  // Model only exposed content. The actual WebView draws behind a native
  // mask, so pending Web visibility is not itself a presentation failure.
  const auto exposed = [&] {
    const bool shown = PresentBrowseSlot(views, 2, true, [](TabId) { return true; });
#ifdef ROOTED_PRE_GATE_TEST
    return shown;
#else
    return shown && !gate.ShouldCover(first, 2);
#endif
  };
  CHECK(!exposed() && !a.visible && b.visible);
  CHECK(gate.Commit(first, start, 2, false) == ColdWebCommit::Active);
  CHECK(exposed() && !a.visible && b.visible);
  CHECK(gate.Commit(first, start, 2, false) == ColdWebCommit::Ignored);
}

void OwnersAndAttempts() {
  ColdWebGate gate;
  for (auto bad : {ColdWebKey{0,102,"first-main",11}, ColdWebKey{2,0,"first-main",11},
                   ColdWebKey{2,102,"",11}, ColdWebKey{2,102,"-4",11}, ColdWebKey{2,102,"first-main",0}})
    CHECK(!gate.Arm(bad, start, false, false));
  for (auto bad : {"", "https://", "about:blank", "file:///synthetic", "rooted://app/newtab.html",
                   "http:///bad", "https://user:pass@fixture.invalid/", "https://fixture.invalid/a b",
                   "https://fixture.invalid/a\\b", "https://fixture.invalid/a\nb"})
    CHECK(!gate.Arm(first, bad, false, false));
  CHECK(!gate.Arm(first, start, true, false));
  CHECK(!gate.Arm(first, start, false, true));
  CHECK(!gate.ShouldCover(first, 2));
  CHECK(gate.Arm(first, start, false, false));
  CHECK(!gate.Arm(first, start, false, false));
  CHECK(!gate.Arm({2,102,"first-main",12}, start, false, false));
  for (unsigned mask = 1; mask < 16; ++mask) {
    const ColdWebKey stale{(mask & 1) ? 3 : 2, (mask & 2) ? 103 : 102,
                           (mask & 4) ? "subframe" : "first-main", (mask & 8) ? 10u : 11u};
    CHECK(!gate.Matches(stale));
    CHECK(!gate.ShouldCover(stale, 2));
    CHECK(!gate.Redirect(stale, start, next));
    CHECK(!gate.RebindMainFrame(stale, "wrong-replacement"));
    CHECK(!gate.Cancel(stale));
    CHECK(gate.Commit(stale, start, 2, false) == ColdWebCommit::Ignored);
    CHECK(gate.ShouldCover(first, 2));
  }
  CHECK(gate.Commit(first, start, 2, true) == ColdWebCommit::Ignored);
  CHECK(gate.Commit(first, "about:blank", 2, false) == ColdWebCommit::Ignored);
  CHECK(gate.Commit(first, start, -2, false) == ColdWebCommit::Ignored);
  CHECK(!gate.ShouldCover(first, 1));
  CHECK(gate.Matches(first));  // inactive tab stays pending, no reveal or focus
  CHECK(gate.ShouldCover(first, 2));  // A→B→A→B before terminal result
  CHECK(gate.Commit(first, start, 1, false) == ColdWebCommit::Background);
  CHECK(!gate.ShouldCover(first, 2));
  CHECK(!gate.Arm({2,102,"first-main",12}, start, false, false));
}

void RedirectLineageAndAbort() {
  ColdWebGate gate;
  CHECK(gate.Arm(first, start, false, false));
  CHECK(!gate.Redirect(first, next, start));
  CHECK(!gate.Redirect(first, start, "file:///ignored"));
  CHECK(gate.Redirect(first, start, next));
  CHECK(gate.Commit(first, start, 2, false) == ColdWebCommit::Ignored);
  CHECK(!gate.RebindMainFrame(first, ""));
  CHECK(!gate.RebindMainFrame(first, first.frame));
  CHECK(gate.RebindMainFrame(first, "after-redirect-main"));
  CHECK(!gate.Matches(first));
  CHECK(gate.Commit(first, next, 2, false) == ColdWebCommit::Ignored);
  CHECK(!gate.Cancel(first));
  const ColdWebKey rebound{2,102,"after-redirect-main",11};
  CHECK(gate.Matches(rebound));
  CHECK(!gate.Close(3,102) && !gate.Close(2,103));
  CHECK(gate.Commit(rebound, next, 2, false) == ColdWebCommit::Active);
  CHECK(!gate.Redirect(rebound, next, start) && !gate.Cancel(rebound));
  CHECK(rebound.SameNavigation(first.tab, first.browser, first.generation));
  CHECK(!rebound.SameNavigation(first.tab + 1, first.browser, first.generation));
  CHECK(!rebound.SameNavigation(first.tab, first.browser + 1, first.generation));
  CHECK(!rebound.SameNavigation(first.tab, first.browser, first.generation + 1));
  CHECK(!ColdWebKey{}.SameNavigation(0, 0, 0));
  CHECK(gate.Close(2,102) && !gate.Close(2,102));

  ColdWebGate aborted, closed, other_window;
  CHECK(aborted.Arm(first, start, false, false));
  CHECK(aborted.Cancel(first) && !aborted.Cancel(first));
  CHECK(!aborted.ShouldCover(first, 2));
  CHECK(aborted.Commit(first, start, 2, false) == ColdWebCommit::Ignored);
  CHECK(!aborted.Arm({2,102,"first-main",12}, next, false, false));
  CHECK(closed.Arm(first, start, false, false) && closed.Close(2,102));
  CHECK(closed.Commit(first, start, 2, false) == ColdWebCommit::Ignored);
  CHECK(!closed.Cancel(first) && !closed.Arm(first, start, false, false));
  const ColdWebKey unrelated{2,202,"first-main",11};
  CHECK(other_window.Arm(unrelated,start,false,false));
  CHECK(other_window.Commit(first,start,2,false) == ColdWebCommit::Ignored);
  CHECK(other_window.ShouldCover(unrelated,2));
}
}

int main() {
  VisibilityAgainstPreviousPolicy();
  OwnersAndAttempts();
  RedirectLineageAndAbort();
  std::cout << "PASS " << count << " cold WebView commit-gate checks (no compositor)\n";
}
