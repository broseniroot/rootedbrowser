#include "browse_chat.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <type_traits>

using rooted::linux_pilot::ChatFixture;

#define CHECK(x) do { ++checks; if (!(x)) { \
    std::cerr << "Chat fixture contract failed at " << __LINE__ << "\n"; return 1; \
  } } while (false)

int main() {
  static_assert(!std::is_copy_constructible_v<ChatFixture>);
  int checks = 0;
  for (unsigned mask = 0; mask != 8; ++mask)
    CHECK(ChatFixture::Allowed(mask & 1, mask & 2, mask & 4) == (mask == 1));
  for (int c = 0; c <= 127; ++c)
    CHECK(ChatFixture::ValidText(std::string("a") + char(c)) ==
          ((c >= 32 && c < 127) || c == 9 || c == 10));
  CHECK(!ChatFixture::ValidText("\n \t   ") && !ChatFixture::ValidText(""));
  CHECK(!ChatFixture::ValidText(std::string(48001, 'x')));
  CHECK(ChatFixture::ValidText(std::string(48000, 'x')));
  const std::string prompt = "Жду\n\t<svg/onload=0> ![a](https://example.invalid) 👋";
  std::array<int, 6> order = {0, 1, 2, 3, 4, 5};
  do {
    ChatFixture chat, other;
    CHECK(!chat.open() && chat.Submit(1, prompt).expired());
    CHECK(chat.Open() && other.Open() && !chat.Open());
    CHECK(chat.Submit(-1, prompt).expired() && chat.Submit(0, prompt).expired());
    CHECK(chat.Submit(1, "  ").expired());
    const auto old = chat.Submit(1, prompt);
    const auto foreign = other.Submit(1, "other");
    CHECK(chat.Current(old) && !other.Current(old) && !chat.Current(foreign));
    CHECK(chat.Submit(2, prompt).expired());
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
  std::cout << "PASS " << checks << " chat fixture checks, 720 orderings, in-memory echo only\n";
}
