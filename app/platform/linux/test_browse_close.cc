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

void LastTabDecisions() {
  using L = LastAction;
  const CloseContents direct{{9}, {}};
  REQUIRE(LastDecision(9, direct) == L::Refuse);
  for (const auto mode : {LastTab::Confirm, LastTab::CloseWindow, LastTab::Keep}) {
    for (const auto& transfers : {std::vector<int>{}, std::vector<int>{18}, std::vector<int>{18, 19}}) {
      const CloseContents current{{9}, transfers, true, mode};
      const auto planned = LastDecision(9, current);
      REQUIRE(LastDecision(8, current) == L::Refuse);
      REQUIRE(LastDecision(0, {{0}, transfers, true, mode}) == L::Refuse);
      REQUIRE(LastDecision(9, {{8, 9}, transfers, true, mode}) == L::Refuse);
      REQUIRE(LastDecision(9, {{}, transfers, true, mode}) == L::Refuse);
      CloseGate gate;
      if (mode == LastTab::Keep) {
        REQUIRE(planned == (transfers.empty() ? L::Replace : L::WaitForTransfer));
        REQUIRE(gate.Request(current) == Action::Cancel && !gate.pending());
        continue;
      }
      if (mode == LastTab::CloseWindow && transfers.empty()) {
        REQUIRE(planned == L::Close);
        REQUIRE(gate.Request(current) == Action::Allow && !gate.pending());
        continue;
      }
      REQUIRE(planned == L::Ask);
      for (const auto& updated : std::vector<CloseContents>{
          current, direct, {{7}, transfers, true, mode}, {{8, 9}, transfers, true, mode}, {{}, transfers, true, mode},
          {{9}, transfers, true, LastTab::Keep}, {{9}, transfers, true, LastTab::Confirm},
          {{9}, transfers, true, LastTab::CloseWindow}, {{9}, {23}, true, mode}, {{9}, {}, true, mode}}) {
        for (const bool grant : {false, true}) {
          gate.Cancel();
          REQUIRE(gate.Request(current) == Action::Show && gate.last_tab());
          const auto first = gate.Present();
          REQUIRE(first && first->count == 1 && first->downloads == static_cast<int>(transfers.size()));
          REQUIRE(gate.Presented(first->ticket) && gate.visible());
          REQUIRE(gate.Request(current) == Action::Wait);
          if (grant) REQUIRE(gate.Answer(first->ticket, true, current));
          const auto status = gate.Review(updated);
          if (updated.Same(current)) {
            REQUIRE(status == Action::Wait);
            if (grant) REQUIRE(gate.Request(current) == Action::Allow);
            else REQUIRE(gate.Answer(first->ticket, false, current));
            REQUIRE(!gate.pending() && !gate.last_tab());
          } else {
            const bool renew = updated.from_tab && updated.mode == current.mode &&
                               updated.tabs == current.tabs &&
                               updated.Risk();
            REQUIRE(status == (renew ? Action::Show : Action::Cancel));
            REQUIRE(!gate.Answer(first->ticket, true, updated));
            REQUIRE(!gate.approved(first->ticket));
            REQUIRE(gate.pending() == renew && gate.last_tab() == renew);
            if (renew) {
              const auto fresh = gate.Present();
              REQUIRE(fresh && fresh->ticket > first->ticket);
              REQUIRE(gate.Presented(fresh->ticket));
              REQUIRE(gate.Answer(fresh->ticket, false, updated));
            }
          }
          REQUIRE(gate.Request(direct) == Action::Allow);  // WM close is still distinct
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
        case Change:
          contents.tabs.back() = 4;
          contents.transfers.push_back(8);
          break;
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
  LastTabDecisions();
  Orderings();
  std::cout << "PASS " << checks << " close checks; 40320 orderings, 103 exact approvals\n";
}
