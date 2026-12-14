#include "browse_find.h"

#include <cstdio>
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
  return 0;
}
