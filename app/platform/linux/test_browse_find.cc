#include "browse_find.h"

#include <cstdio>
#include <limits>
#include <string>

#define VERIFY_FIND(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed: %s\n", #expr); return 1; } } while (0)

int main() {
  using rooted::linux_pilot::FindState;
  using R = FindState::Request;
  // These view doubles expose only labels: the real binder cannot change
  // the query, request focus or issue a new search during relabelling.
  struct Field {
    std::string placeholder, name;
    void SetPlaceholderText(const char* text) { placeholder = text; }
    void SetAccessibleName(const char* text) { name = text; }
  } field;
  struct Button {
    std::string tooltip, name;
    void SetTooltipText(const char* text) { tooltip = text; }
    void SetAccessibleName(const char* text) { name = text; }
  } previous, next, close;
  for (bool ru : {false, true, true, false}) {
    rooted::linux_pilot::ApplyFindLocale(ru, field, previous, next, close);
    VERIFY_FIND(field.name == field.placeholder);
    VERIFY_FIND(field.name == (ru ? "Найти на странице" : "Find on page"));
    VERIFY_FIND(previous.name == previous.tooltip && next.name == next.tooltip);
    VERIFY_FIND(previous.name == (ru ? "Назад (Shift+Enter)" : "Previous (Shift+Enter)"));
    VERIFY_FIND(next.name == (ru ? "Далее (Enter)" : "Next (Enter)"));
    VERIFY_FIND(close.name == close.tooltip && close.name == (ru ? "Закрыть (Esc)" : "Close (Esc)"));
  }
  FindState state;
  VERIFY_FIND(state.Change("", true, true) == R::None);
  VERIFY_FIND(!state.Update(0, 1, 1, true));
  VERIFY_FIND(state.Change("привет", false, true) == R::First);
  VERIFY_FIND(state.Status() == "…");
  VERIFY_FIND(state.Change("привет", false, true) == R::None);
  VERIFY_FIND(state.Update(5, 11, -1, false));
  VERIFY_FIND(state.Update(5, -1, 2, true));
  VERIFY_FIND(state.Status() == "2 / 11");
  VERIFY_FIND(state.Change("привет", true, false) == R::Previous);
  VERIFY_FIND(state.Change("привет", true, true) == R::Next);
  VERIFY_FIND(state.Change("hello", false, true) == R::First);
  VERIFY_FIND(state.Update(8, 0, 0, true));
  VERIFY_FIND(!state.Update(5, 21, 15, true));
  VERIFY_FIND(state.Status() == "0 / 0");
  VERIFY_FIND(state.Change("", false, true) == R::Cancel);
  VERIFY_FIND(state.Status().empty());
  VERIFY_FIND(!state.Update(9, 4, 1, true));
  VERIFY_FIND(state.Change("new", true, false) == R::First);
  VERIFY_FIND(state.Update(10, 5, 9, true));
  VERIFY_FIND(state.Status() == "0 / 5");
  // Same identifier is valid for further updates to the *same* query,
  // but no longer after an edit, a clear/retype, or close/reopen.
  using rooted::linux_pilot::FindTabs;
  constexpr int a = 71, b = 812;
  int checks = 0;
  for (int id : {0, 1, 5, 1107, std::numeric_limits<int>::max() - 1}) {
    for (bool final : {false, true}) {
      for (int action = 0; action != 3; ++action) {
        FindTabs tabs;
        tabs.Open(a);
        VERIFY_FIND(tabs.Change("старый", false, true) == R::First);
        VERIFY_FIND(tabs.Update(a, id, 7, 2, false));
        if (action == 1) VERIFY_FIND(tabs.Change("", false, true) == R::Cancel);
        if (action == 2) {
          tabs.Close();
          VERIFY_FIND(tabs.Status().empty());
          VERIFY_FIND(tabs.Change("hidden", false, true) == R::None);
          tabs.Open(a);
        }
        const std::string text = action ? "старый" : "new";
        VERIFY_FIND(tabs.Change(text, false, true) == R::First);
        VERIFY_FIND(!tabs.Update(a, id, 7, 3, final));
        VERIFY_FIND(!tabs.Update(a, -1, 8, 4, true));
        VERIFY_FIND(tabs.Status() == "…");
        VERIFY_FIND(tabs.Update(a, id + 1, 2, 1, true));
        VERIFY_FIND(tabs.Status() == "1 / 2");
        VERIFY_FIND(!tabs.Update(a, id, 7, 5, true));
        tabs.Open(a);  // Ctrl+F again selects the current text.
        VERIFY_FIND(tabs.Change(text, false, true) == R::None);
        VERIFY_FIND(tabs.Change(text, true, true) == R::Next);
        VERIFY_FIND(tabs.Update(a, id + 1, -1, 2, true));
        VERIFY_FIND(tabs.Status() == "2 / 2");
        ++checks;
      }
    }
  }

  FindTabs tabs;
  tabs.Open(a);
  VERIFY_FIND(tabs.Change("one", false, true) == R::First);
  VERIFY_FIND(tabs.Update(a, 90, 7, 4, false));
  tabs.Open(b);
  VERIFY_FIND(tabs.Status().empty());
  VERIFY_FIND(tabs.Change("two", false, true) == R::First);
  VERIFY_FIND(tabs.Update(b, 0, 3, 2, true));
  VERIFY_FIND(!tabs.Update(a, 91, 7, 5, true));
  VERIFY_FIND(tabs.Status() == "2 / 3");
  tabs.Open(a);
  VERIFY_FIND(tabs.Change("one", false, true) == R::First);
  VERIFY_FIND(!tabs.Update(a, 91, 7, 5, true));
  VERIFY_FIND(!tabs.Update(b, 1, 3, 3, true));
  VERIFY_FIND(tabs.Status() == "…");
  VERIFY_FIND(tabs.Update(a, 92, 6, -1, false));
  VERIFY_FIND(tabs.Update(a, 92, -1, 2, true));
  tabs.Forget(b);
  VERIFY_FIND(tabs.Status() == "2 / 6");
  tabs.Close();
  VERIFY_FIND(!tabs.Update(a, 93, 6, 1, true));
  tabs.Open(a);
  VERIFY_FIND(tabs.Change("one", false, true) == R::First);
  VERIFY_FIND(!tabs.Update(a, 93, 6, 1, true));
  VERIFY_FIND(tabs.Update(a, 94, 0, 0, true));
  tabs.Forget(a);
  VERIFY_FIND(tabs.Status().empty() && !tabs.Update(a, 95, 9, 9, true));
  // Reuse synthetic identities to prove no forgotten entry survived or
  // was recreated by the last callback. CEF browser IDs are unique.
  for (int browser : {a, b}) {
    tabs.Open(browser);
    VERIFY_FIND(tabs.Change("new window", false, true) == R::First);
    VERIFY_FIND(tabs.Update(browser, 0, 1, 1, true));
  }
  std::printf("PASS %d stale find sequences, per-browser isolation, close and reopen\n", checks);
  return 0;
}
