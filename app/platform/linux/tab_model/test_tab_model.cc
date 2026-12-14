#include "tab_model.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <set>
#include <vector>

namespace {
using namespace rooted::linux_pilot;
using Order = std::vector<TabId>;
int checks = 0;
void Check(bool ok, int line) {
  ++checks;
  if (!ok) {
    std::cerr << "FAIL line " << line << '\n';
    std::exit(1);
  }
}
#define CHECK(expr) Check((expr), __LINE__)

void Expect(const TabModel& m, TabId active, const Order& order) {
  Order actual;
  for (const auto& t : m.tabs()) actual.push_back(t.id);
  CHECK(actual == order);
  CHECK(m.active() == active);
  CHECK(std::count(actual.begin(), actual.end(), active) == (active ? 1 : 0));
  CHECK(actual.empty() == !active);
  CHECK(std::set<TabId>(actual.begin(), actual.end()).size() == actual.size());
}

void CreationOrder() {
  Order choices{0, 1, 2};
  do {
    TabIds ids;
    TabModel m(ids);
    const Order order{m.Open().create, m.Open().create, m.Open(false).create};
    const auto a = order[0], b = order[1], c = order[2];
    CHECK(a > 0 && b > a && c > b);
    CHECK(m.tabs()[1].phase == Phase::Creating);
    Expect(m, b, order);
    for (auto pos : choices) {
      CHECK(m.Created(order[pos]).defer_close.empty());
      CHECK(m.tabs()[pos].phase == Phase::Ready);
      Expect(m, b, order);
    }
    CHECK(!m.Activate(0) && !m.Activate(999) && !m.Activate(b));
    CHECK(m.Activate(c) && m.Cycle(1));
    Expect(m, a, order);
    CHECK(m.Cycle(-1));
    Expect(m, c, order);
    CHECK(!m.Cycle(0));
    m.Failed(c);  // A stale failure cannot remove a ready tab.
    Expect(m, c, order);
  } while (std::next_permutation(choices.begin(), choices.end()));
  std::cout << "PASS six creation orders, activation and wraparound without reorder\n";
}

void StripOrder() {
  TabIds ids;
  TabModel m(ids), other(ids);
  const auto foreign = other.Open().create;
  CHECK(!m.Reorder({}) && !m.OpenAfter(0).create);
  const auto a = m.Open().create, b = m.Open(true, a).create, c = m.Open(false).create;
  m.Created(a);
  m.Created(b);
  const auto d = m.OpenAfter(a).create;
  CHECK(d > c && !m.OpenAfter(foreign).create);
  Expect(m, d, {a, d, b, c});
  Order order{a, b, c, d};
  do {
    CHECK(m.Reorder(order));
    Expect(m, d, order);
    for (const auto& tab : m.tabs()) {
      CHECK(tab.opener == (tab.id == b ? a : 0));
      CHECK(tab.phase == ((tab.id == a || tab.id == b) ? Phase::Ready : Phase::Creating));
      if (tab.id == d) CHECK(tab.previous == b);
    }
  } while (std::next_permutation(order.begin(), order.end()));
  CHECK(m.Reorder({d, c, a, b}));
  for (const Order& invalid : std::vector<Order>{{}, {a, b, c}, {a, b, c, c}, {a, b, c, 0},
                                                 {a, b, c, foreign}, {a, b, c, d, foreign}}) {
    CHECK(!m.Reorder(invalid));
    Expect(m, d, {d, c, a, b});
  }
  m.Failed(d);
  Expect(m, b, {c, a, b});
  CHECK(m.Cycle(1));
  Expect(m, c, {c, a, b});
  const auto e = m.OpenAfter(b).create;
  Expect(m, e, {c, a, b, e});
  CHECK(m.Reorder({a, e, b, c}));
  CHECK(m.Activate(b) && m.Close(b).defer_close == Order{b});
  Expect(m, a, {a, e, c});  // opener wins over neighbours
  CHECK(!m.Reorder({b, e, c}) && !m.OpenAfter(b).create);
  m.Closed(b);
  m.Close(c);
  CHECK(m.Created(c).defer_close == Order{c});
  m.Closed(c);
  m.Failed(e);
  const auto ticket = m.Close(a).confirm;
  CHECK(ticket && !m.Reorder({a}) && !m.OpenAfter(a).create);
  m.Answer(ticket, false);
  const auto replacement = m.Close(a, LastTab::Keep).create;
  CHECK(replacement && !m.Reorder({a}) && !m.OpenAfter(a).create);
  m.Failed(replacement);
  CHECK(m.Reorder({a}));
  m.Shutdown();
  CHECK(!m.Reorder({a}) && !m.OpenAfter(a).create);
  std::cout << "PASS all strip permutations, adjacency, rollback, opener, retirement and stale orders\n";
}

void Failures() {
  TabIds ids;
  TabModel m(ids), other(ids);
  auto a = m.Open(false).create;
  m.Failed(a);
  Expect(m, 0, {});
  CHECK(!m.drained() && !m.stopping());
  const auto b = m.Open().create, c = m.Open(false).create;
  m.Created(b);
  m.Created(c);
  const auto d = m.Open().create;
  m.Failed(d);
  Expect(m, b, {b, c});  // Restore previous, not just the leftmost neighbour.
  const auto e = m.Open().create;
  CHECK(m.Activate(c));
  m.Failed(e);
  Expect(m, c, {b, c});
  const auto f = m.Open().create;
  m.Close(c);
  m.Failed(f);
  Expect(m, b, {b});
  CHECK(other.Open().create > f && b > a && e > d);
  m.Failed(d);
  m.Created(0);
  m.Closed(0);
  Expect(m, b, {b});
  std::cout << "PASS failures, explicit selection, previous removed, process-wide IDs\n";
}

void Neighbours() {
  TabIds ids;
  TabModel m(ids);
  const auto a = m.Open().create, b = m.Open().create, c = m.Open().create;
  const auto d = m.Open().create;
  for (auto id : {a, b, c, d}) m.Created(id);
  m.Activate(b);
  CHECK(m.Close(b).defer_close == Order{b});
  Expect(m, c, {a, c, d});
  CHECK(m.Close(b).defer_close.empty());
  m.Closed(b);
  m.Closed(b);
  CHECK(m.Close(a).defer_close == Order{a});
  Expect(m, c, {c, d});
  m.Activate(d);
  m.Closed(d);  // content-initiated, left fallback
  Expect(m, c, {c});
  const auto e = m.Open().create, f = m.Open(true, c).create;
  m.Created(f);
  m.Created(e);
  m.Close(f);
  Expect(m, c, {c, e});  // opener beats neighbour
  const auto g = m.Open(true, c).create;
  m.Created(g);
  m.Close(c);
  m.Close(g);
  Expect(m, e, {e});  // opener is gone
  std::cout << "PASS right, left, opener, missing opener, background and duplicate close\n";
}

void LastAndShutdown() {
  TabIds ids;
  TabModel m(ids);
  const auto a = m.Open().create;
  m.Created(a);
  auto ticket = m.Close(a).confirm;
  CHECK(ticket && !m.Close(a).confirm);
  m.Answer(ticket, false);
  Expect(m, a, {a});
  const auto stale = m.Close(a).confirm;
  const auto b = m.Open(false).create;
  m.Answer(stale, true);
  Expect(m, a, {a, b});
  CHECK(m.Close(b).defer_close.empty());
  ticket = m.Close(a).confirm;
  CHECK(ticket && ticket != stale);
  m.Answer(stale, true);
  CHECK(!m.stopping());
  CHECK(m.Answer(ticket, true).defer_close == Order{a});
  CHECK(m.stopping() && !m.drained() && !m.Open().create);
  CHECK(m.Answer(ticket, true).defer_close.empty());
  m.Closed(a);
  CHECK(!m.drained());
  CHECK(m.Created(b).defer_close == Order{b});  // arrived after Close and Shutdown
  CHECK(m.Created(b).defer_close.empty());
  CHECK(m.Shutdown().defer_close.empty());
  m.Failed(b);
  CHECK(!m.drained());
  m.Closed(b);
  CHECK(m.drained());
  Expect(m, 0, {});

  TabModel last(ids);
  auto pending = last.Open().create;
  CHECK(last.Close(pending, LastTab::CloseWindow).defer_close.empty());
  CHECK(last.stopping() && !last.drained());
  last.Failed(pending);
  CHECK(last.drained());
  std::cout << "PASS confirmation, cancellation, stale replies, delayed attach, shutdown barrier\n";
}

void Interleavings() {
  Order seq{0, 1, 2, 3, 4};
  unsigned schedules = 0;
  do {
    TabIds ids;
    TabModel m(ids);
    const auto a = m.Open().create;
    m.Created(a);
    const auto b = m.Open().create;
    const auto c = m.Open(false).create;
    std::set<TabId> closing;
    bool b_open = true, c_open = true;
    for (auto event : seq) {
      Effects out;
      switch (event) {
        case 0: out = m.Created(b); break;
        case 1: m.Failed(c); c_open = false; break;
        case 2: out = m.Close(b); b_open = false; break;
        case 3: out = m.Close(c); c_open = false; break;
        case 4: out = m.Shutdown(); break;
      }
      CHECK(!out.confirm && !out.create && !out.exhausted);
      for (auto id : out.defer_close) CHECK(closing.insert(id).second);
      CHECK(!m.drained());  // no close callbacks delivered yet
      if (m.stopping()) {
        Expect(m, 0, {});
      } else {
        Order order{a};
        if (b_open) order.push_back(b);
        if (c_open) order.push_back(c);
        Expect(m, b_open ? b : c_open ? c : a, order);
      }
    }
    CHECK((closing == std::set<TabId>{a, b}));
    m.Closed(b);
    m.Closed(b);
    CHECK(!m.drained());
    m.Closed(a);
    CHECK(m.drained());
    ++schedules;
  } while (std::next_permutation(seq.begin(), seq.end()));
  CHECK(schedules == 120);
  std::cout << "PASS 120 orders: create B, fail C, close B, close C, shutdown\n";
}

void ReplacementRaces() {
  TabIds ids;
  TabModel m(ids);
  const auto old = m.Open().create;
  auto first = m.Close(old, LastTab::Keep).create;
  CHECK(first != 0);
  // The proposed view disappears before it was attached to the tab strip.
  m.Closed(first);
  Expect(m, old, {old});
  auto next = m.Close(old, LastTab::Keep).create;
  CHECK(next > first);
  CHECK(m.Created(next).defer_close.empty());
  Expect(m, next, {next});
  CHECK(m.Created(old).defer_close == Order{old});
  CHECK(m.Created(old).defer_close.empty());
  m.Closed(old);
  Expect(m, next, {next});
  std::cout << "PASS rejected replacement, retry and late original view\n";
}

void LastReplacement() {
  TabIds ids;
  TabModel m(ids);
  const auto a = m.Open().create;
  m.Created(a);
  auto next = m.Close(a, LastTab::Keep).create;
  CHECK(next && !m.Close(a, LastTab::Keep).create);
  Expect(m, a, {a});
  m.Failed(next);
  Expect(m, a, {a});
  auto b = m.Close(a, LastTab::Keep).create;
  CHECK(b > next);
  CHECK(m.Created(b).defer_close == Order{a});
  Expect(m, b, {b});
  CHECK(m.Closed(a).create == 0);
  next = m.Close(b, LastTab::Keep).create;
  const auto c = m.Open().create;
  CHECK(m.Created(next).defer_close == Order{b});
  Expect(m, c, {next, c});
  m.Failed(c);
  Expect(m, next, {next});
  const auto replacement = m.Close(next, LastTab::Keep).create;
  CHECK(!m.Closed(next).create);
  Expect(m, replacement, {replacement});
  m.Created(replacement);
  const auto fresh = m.Closed(replacement).create;
  CHECK(fresh > replacement);
  Expect(m, fresh, {fresh});
  m.Failed(fresh);
  Expect(m, 0, {});  // no runaway retries
  CHECK(!m.stopping());

  TabModel s(ids);
  const auto old = s.Open().create;
  s.Created(old);
  const auto hidden = s.Close(old, LastTab::Keep).create;
  CHECK(s.Shutdown().defer_close == Order{old});
  s.Closed(old);
  CHECK(!s.drained());
  CHECK(s.Created(hidden).defer_close == Order{hidden});
  s.Closed(hidden);
  CHECK(s.drained());
  std::cout << "PASS keep, replacement rollback, concurrent open, external close, shutdown during keep\n";
}
}  // namespace

int main() {
  CreationOrder();
  StripOrder();
  Failures();
  Neighbours();
  LastAndShutdown();
  LastReplacement();
  Interleavings();
  ReplacementRaces();
  std::cout << "PASS " << checks << " assertions; model only, no CEF or window\n";
}
