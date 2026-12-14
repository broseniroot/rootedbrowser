// Pure window-size policy; no native window is created by this test.
#include "window_layout.h"

#include <cstdio>

int main() {
  struct Case { int width, height, expected_width, expected_height; };
  for (const auto& test : {
      Case{1920, 1040, 1080, 740}, Case{1366, 728, 1080, 680},
      Case{1280, 680, 1080, 632}, Case{960, 500, 912, 452},
      Case{800, 450, 752, 420}, Case{640, 420, 640, 420},
      Case{500, 350, 500, 350}, Case{0, 0, 1080, 740}}) {
    const auto size = rooted::linux_pilot::PilotWindowSize(
        CefRect(-1920, 24, test.width, test.height));
    if (size.width != test.expected_width || size.height != test.expected_height) {
      std::fprintf(stderr, "%dx%d: got %dx%d\n", test.width, test.height,
                   size.width, size.height);
      return 1;
    }
  }
  return 0;
}
