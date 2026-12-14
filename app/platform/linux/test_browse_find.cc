#include "browse_find.h"

#include <cstdio>

#define VERIFY_FIND(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed: %s\n", #expr); return 1; } } while (0)

int main() {
  using rooted::linux_pilot::FindState;
  using R = FindState::Request;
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
