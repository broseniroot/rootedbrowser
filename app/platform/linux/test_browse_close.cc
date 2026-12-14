// Pure UI-thread state machine. No desktop, network, CEF or profile.
#include "browse_close.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>

namespace {
using namespace rooted::linux_pilot;
using Action = CloseGate::Action;
int checks = 0;
void Check(bool ok, int line) {
  ++checks;
  if (ok) return;
  std::cerr << "Close confirmation contract failed at line " << line << '\n';
  std::exit(1);
}
#define REQUIRE(cond) Check(static_cast<bool>(cond), __LINE__)

void Lifetime() {
  const CloseContents single{{1}, {}}, tabs{{1, 2}, {}}, download{{1}, {1}}, empty{};
  const std::vector<CloseContents> cases{
      single, tabs, download, empty, {{2, 3}, {}}, {{1, 2}, {1, 2}}, {{1, 2}, {1, 3}},
      {{1, 2}, {1}}, {{1}, {3}}, {{1, 2, 3}, {}}, {{2, 1}, {}}};
  CloseGate gate;
  REQUIRE(gate.Request(single) == Action::Allow && gate.Request(empty) == Action::Allow);
  int previous = 0;
  for (const auto& old : cases) {
    if (!old.Risk()) continue;
    for (const auto& current : cases) {
      for (int stage = 0; stage < 4; ++stage) {
        gate.Cancel();
        REQUIRE(gate.Request(old) == Action::Show && gate.pending() && !gate.visible());
        REQUIRE(gate.Request(old) == Action::Wait);
        REQUIRE(!gate.Answer(previous, true, old));
        auto prompt = gate.Present();
        REQUIRE(prompt && prompt->ticket > previous);
        REQUIRE(prompt->count == static_cast<int>(old.tabs.size()));
        REQUIRE(prompt->downloads == static_cast<int>(old.transfers.size()));
        previous = prompt->ticket;
        REQUIRE(!gate.Present() && !gate.Presented(previous - 1));
        REQUIRE(!gate.Answer(previous, true, old));
        if (stage >= 1) {  // shown but unanswered
          REQUIRE(gate.Presented(previous));
          REQUIRE(!gate.Presented(previous) && gate.visible());
          REQUIRE(!gate.Answer(previous - 1, true, old));
          REQUIRE(gate.Request(old) == Action::Wait);
        }
        if (stage >= 2) {  // explicit Yes, before the deferred native close
          REQUIRE(gate.Answer(previous, true, old));
          REQUIRE(gate.approved(previous) && !gate.Answer(previous, true, old));
          REQUIRE(gate.Review(old) == Action::Wait);
        }
        if (current.Same(old)) {
          if (stage < 2) {
            if (stage == 1) REQUIRE(gate.Answer(previous, false, current));
            else gate.Cancel();
            REQUIRE(!gate.pending() && !gate.approved(previous));
          } else {
            REQUIRE(gate.Request(current) == Action::Allow);
            REQUIRE(gate.Request(current) == Action::Show);  // consumed once
          }
          continue;
        }
        if (stage == 1) REQUIRE(!gate.Answer(previous, true, current));
        const auto action = stage == 3 ? gate.Request(current) : gate.Review(current);
        REQUIRE(action == (current.Risk() ? Action::Show : Action::Cancel));
        REQUIRE(!gate.approved(previous) && !gate.Presented(previous));
        REQUIRE(!gate.Answer(previous, true, current));
        if (current.Risk()) {
          const auto fresh = gate.Present();
          REQUIRE(fresh && fresh->ticket > previous && gate.Presented(fresh->ticket));
          REQUIRE(!gate.Answer(previous, true, current));
          REQUIRE(gate.Answer(fresh->ticket, false, current) && !gate.pending());
        }
      }
    }
  }
}

void Orderings() {
  // The independent oracle uses only positions of events in the trace.
  // The affected set changes once; either this happens after the native
  // close check or it must already be reflected by a newly issued card.
  enum Event { Present, Ack, Yes, No, Change, Review, Escape, Close, Size };
  std::array<Event, Size> order{Present, Ack, Yes, No, Change, Review, Escape, Close};
  int samples = 0, allowed = 0;
  do {
    std::array<int, Size> at{};
    for (int i = 0; i < Size; ++i) at[order[i]] = i;
    const bool expected =
        at[Present] < at[Ack] && at[Ack] < at[Yes] && at[Yes] < at[Close] &&
        at[Close] < at[Escape] && !(at[Ack] < at[No] && at[No] < at[Yes]) &&
        (at[Change] > at[Close] || (at[Change] < at[Review] && at[Review] < at[Present]));
    CloseGate gate;
    CloseContents contents{{1, 2}, {}};
    REQUIRE(gate.Request(contents) == Action::Show);
    int ticket = 0;
    for (auto event : order) {
      switch (event) {
        case Present:
          if (const auto prompt = gate.Present()) ticket = prompt->ticket;
          break;
        case Ack: gate.Presented(ticket); break;
        case Yes: gate.Answer(ticket, true, contents); break;
        case No: gate.Answer(ticket, false, contents); break;
        case Change: contents = {{1, 4}, {8}}; break;
        case Review: REQUIRE(gate.Review(contents) != Action::Allow); break;
        case Escape: gate.Cancel(); break;
        case Close: {
          const bool grant = gate.Request(contents) == Action::Allow;
          REQUIRE(grant == expected);
          if (grant) ++allowed;
          break;
        }
        case Size: REQUIRE(false);
      }
    }
    ++samples;
  } while (std::next_permutation(order.begin(), order.end()));
  REQUIRE(samples == 40320 && allowed == 103);
}
}  // namespace

int main() {
  Lifetime();
  Orderings();
  std::cout << "PASS " << checks << " close checks; 40320 orderings, 103 exact approvals\n";
}
