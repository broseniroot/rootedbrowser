#include "browse_chat.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <type_traits>

using rooted::linux_pilot::ChatMode;
using rooted::linux_pilot::ChatSession;
using rooted::linux_pilot::ChatReviewLine;

#define CHECK(x) do { ++checks; if (!(x)) { \
    std::cerr << "Chat fixture contract failed at " << __LINE__ << "\n"; return 1; \
  } } while (false)

int main() {
  static_assert(!std::is_copy_constructible_v<ChatSession>);
  int checks = 0;
  for (unsigned mask = 0; mask != 8; ++mask)
    CHECK(ChatSession::Allowed(mask & 1, mask & 2, mask & 4) == (mask == 1));
  for (int c = 0; c <= 127; ++c)
    CHECK(ChatSession::ValidText(std::string("a") + char(c)) ==
          ((c >= 32 && c < 127) || c == 9 || c == 10));
  CHECK(!ChatSession::ValidText("\n \t   ") && !ChatSession::ValidText(""));
  CHECK(!ChatSession::ValidText(std::string(48001, 'x')));
  CHECK(ChatSession::ValidText(std::string(48000, 'x')));
  const std::string prompt = "Жду\n\t<svg/onload=0> ![a](https://example.invalid) 👋";
  std::array<int, 6> order = {0, 1, 2, 3, 4, 5};
  do {
    ChatSession chat(ChatMode::Echo), other(ChatMode::Echo);
    CHECK(!chat.open() && chat.Submit(1, prompt).expired());
    CHECK(chat.Open() && other.Open() && !chat.Open());
    CHECK(chat.Submit(-1, prompt).expired() && chat.Submit(0, prompt).expired());
    CHECK(chat.Submit(1, "  ").expired());
    const auto old = chat.Submit(1, prompt);
    const auto foreign = other.Submit(1, "other");
    CHECK(chat.Current(old) && !other.Current(old) && !chat.Current(foreign));
    CHECK(chat.Submit(2, prompt).expired());
    CHECK(!chat.Approve(old) && !chat.Finish(old) && !chat.Approve(foreign));
    bool viable = true;
    for (int action : order) {
      if (action == 0) {
        CHECK(chat.Cancel(1) == viable);
        viable = false;
      } else if (action == 1 || action == 2) {
        const auto answer = chat.Echo(old);
        CHECK(!!answer == viable);
        if (answer) CHECK(*answer == prompt);
        viable = false;
      } else if (action == 3) {
        chat.Close();
        CHECK(!chat.open() && old.expired() && !chat.Echo(old));
        CHECK(chat.Open());
        // Same numeric request after close, never the same native owner.
        const auto fresh = chat.Submit(1, "new");
        CHECK(!chat.Current(old) && !chat.Echo(old) && chat.Current(fresh));
        CHECK(chat.Echo(fresh) == "new");
        viable = false;
      } else if (action == 4) {
        CHECK(!chat.Echo(foreign) && !other.Echo(old));
      } else {
        CHECK(!chat.Cancel(2) && chat.Submit(1, prompt).expired());
      }
      CHECK(chat.Current(old) == viable && other.Current(foreign));
    }
    CHECK(other.Echo(foreign) == "other");
    CHECK(chat.Submit(1, prompt).expired());
    const auto newer = chat.Submit(std::numeric_limits<int>::max(), "newer");
    CHECK(chat.Current(newer) && !chat.Cancel(1) && !chat.Echo(old));
    CHECK(chat.Echo(newer) == "newer" && !chat.Echo(newer));
    chat.Close();
    CHECK(!chat.open() && !chat.Cancel(1));
  } while (std::next_permutation(order.begin(), order.end()));
  for (auto mode : {ChatMode::Off, static_cast<ChatMode>(99)}) {
    ChatSession off(mode);
    CHECK(!off.enabled() && !off.Open() && off.Submit(1, "text").expired());
    CHECK(!off.Approve({}) && !off.Finish({}) && !off.Echo({}));
  }
  CHECK(ChatReviewLine("line\n\t\\n") == "line\\n\\t\\\\n");
  CHECK(ChatReviewLine("Жду 👋") == "Жду 👋");
  CHECK(ChatReviewLine("\u200e\u2028\u2029\u202b\u202e\u2066\u2069") ==
        "\\u200e\\u2028\\u2029\\u202b\\u202e\\u2066\\u2069");

  // Check the actual one-shot native request state, not a simulated website
  // or a provider. Replaying a panel id across a close must never revive it.
  std::array<int, 8> events{0, 1, 2, 3, 4, 5, 6, 7};
  do {
    ChatSession chat(ChatMode::Manual), other(ChatMode::Manual);
    CHECK(chat.manual() && chat.enabled() && chat.Open() && other.Open());
    const auto current = chat.Submit(1, prompt);
    const auto foreign = other.Submit(1, "other");
    CHECK(chat.Current(current) && !chat.Echo(current) && !chat.Finish(current));
    enum { Reviewing, Sent, Stopped } state = Reviewing;
    int approvals = 0, replies = 0;
    for (int event : events) {
      switch (event) {
        case 0: case 1: {
          const auto released = chat.Approve(current);
          CHECK(!!released == (state == Reviewing));
          if (released) {
            ++approvals;
            CHECK(*released == prompt && current.lock()->text.empty());
            state = Sent;
          }
          break;
        }
        case 2: case 3: {
          const bool completed = chat.Finish(current);
          CHECK(completed == (state == Sent));
          if (completed) {
            ++replies;
            state = Stopped;
          }
          break;
        }
        case 4:
          CHECK(chat.Cancel(1) == (state != Stopped));
          state = Stopped;
          break;
        case 5:
          chat.Close();
          CHECK(chat.Open() && !chat.Finish(current) && !chat.Approve(current));
          {
            const auto fresh = chat.Submit(1, "new");
            CHECK(!chat.Approve(current) && !chat.Finish(current) && chat.Current(fresh));
            CHECK(chat.Approve(fresh) == "new" && !chat.Approve(fresh));
            CHECK(!chat.Finish(current) && chat.Finish(fresh));
          }
          state = Stopped;
          break;
        case 6:
          CHECK(!chat.Approve(foreign) && !chat.Finish(foreign) && !other.Approve(current));
          break;
        case 7:
          CHECK(!chat.Cancel(2) && chat.Submit(1, "repeat").expired());
          break;
      }
      CHECK(chat.Current(current) == (state != Stopped));
      CHECK(!chat.Echo(current) && !chat.Echo(foreign));
      CHECK(approvals <= 1 && replies <= approvals);
    }
    CHECK(other.Approve(foreign) == "other" && other.Finish(foreign));
    CHECK(!chat.Finish(current) && !chat.Approve(current));
  } while (std::next_permutation(events.begin(), events.end()));
  std::cout << "PASS " << checks << " chat checks: 720 echo + 40320 review orderings, no network\n";
}
