// The CEF view-order policy alone: this does not assert pixel presentation.
#include "browse_presentation.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <map>
#include <utility>
#include <vector>

namespace {
using rooted::linux_pilot::PresentBrowseSlot;
using Event = std::pair<int, bool>;
int checks;
void Check(bool ok, const char* text) {
  ++checks;
  if (ok) return;
  std::cerr << "FAIL view order: " << text << '\n';
  std::exit(1);
}
#define REQUIRE(expr) Check(static_cast<bool>(expr), #expr)

struct Probe;
struct View {
  Probe* owner;
  int slot;
  bool visible;
  bool attached = true;
  bool valid = true;
  bool IsValid() const { return valid; }
  bool IsAttached() const { return attached; }
  bool IsVisible() const { return visible; }
  void SetVisible(bool next);
};

bool Content(int slot) { return slot != 0 && slot != -100; }

struct Probe {
  std::map<int, View*> views;
  std::vector<Event> log;
  int minimum{};
  int count() const {
    return static_cast<int>(std::count_if(views.begin(), views.end(), [](const auto& row) {
      return Content(row.first) && row.second && row.second->visible && row.second->valid;
    }));
  }
  bool Select(int current, bool ready = true) {
    log.clear();
    minimum = count();
    return PresentBrowseSlot(views, current, ready, Content);
  }
};

void View::SetVisible(bool next) {
  REQUIRE(valid && attached);
  REQUIRE(next != visible);
  visible = next;
  owner->log.emplace_back(slot, next);
  owner->minimum = std::min(owner->minimum, owner->count());
}
}  // namespace

int main() {
  Probe p;
  View a{&p, 1, true}, b{&p, 2, false}, local{&p, -3, false};
  View strip{&p, 0, true}, overlay{&p, -100, true};
  p.views = {{a.slot, &a}, {b.slot, &b}, {local.slot, &local},
             {strip.slot, &strip}, {overlay.slot, &overlay}};
  REQUIRE(p.Select(b.slot));
  REQUIRE((p.log == std::vector<Event>{{b.slot, true}, {a.slot, false}}));
  REQUIRE(p.minimum == 1 && p.count() == 1);

  REQUIRE(p.Select(a.slot));
  REQUIRE((p.log == std::vector<Event>{{a.slot, true}, {b.slot, false}}));
  REQUIRE(p.minimum == 1 && p.count() == 1);
  REQUIRE(p.Select(local.slot));
  REQUIRE((p.log == std::vector<Event>{{local.slot, true}, {a.slot, false}}));
  REQUIRE(p.minimum == 1 && strip.visible && overlay.visible);
  for (int i = 0; i < 80; ++i) {
    REQUIRE(p.Select(i % 2 ? local.slot : b.slot));
    REQUIRE(p.minimum == 1 && p.count() == 1);
  }
  REQUIRE(p.Select(local.slot) && p.log.empty());

  // A new/closing pair without a live browser does not leave the old origin
  // active underneath a different tab label. No focus is requested by caller.
  REQUIRE(!p.Select(b.slot, false));
  REQUIRE((p.log == std::vector<Event>{{local.slot, false}}));
  REQUIRE(p.count() == 0);
  b.attached = false;
  REQUIRE(!p.Select(b.slot) && p.log.empty());
  REQUIRE(p.Select(a.slot));  // selecting something else supersedes the first tab
  b.attached = true;          // late callback for b; host re-reads current a
  REQUIRE(p.Select(a.slot) && p.log.empty());
  REQUIRE(!b.visible && a.visible && p.count() == 1);

  p.views.erase(a.slot);      // retired native view does not participate again
  REQUIRE(!p.Select(a.slot) && p.log.empty());
  REQUIRE(p.Select(b.slot) && p.count() == 1);
  b.valid = false;
  REQUIRE(!p.Select(b.slot) && p.log.empty());
  REQUIRE(p.Select(local.slot) && local.visible && p.count() == 1);
  REQUIRE(strip.visible && overlay.visible);
  std::cout << "PASS " << checks << " CEF Views order-policy checks (no compositor)\n";
}
