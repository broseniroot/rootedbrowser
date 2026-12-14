#pragma once

#include <algorithm>
#include <string>

#include "ui_scale.h"

namespace rooted::linux_pilot {

// The native find strip is outside the zoomed HTML views. Preserve a
// flexible query field on small displays; a 200% strip must not push
// Previous, Next or Close past the right edge.
struct FindMetrics {
  static constexpr int kHorizontal = 10;
  static constexpr int kVertical = 5;
  static constexpr int kGap = 6;
  static constexpr int kFixed = 2 * kHorizontal + 4 * kGap;

  int height = 0;
  int edit_font = 0;
  int status_width = 0;
  int button_width = 0;
  int status_font = 0;
  int button_font = 0;

  static FindMetrics For(const UiScale& scale, int width) {
    const int bar = scale.Dip(42);
    const int wanted = scale.Dip(80) + 3 * scale.Dip(36);
    // Width 0 is the pre-layout/hidden state. The view delegate rechecks
    // against actual DIPs when CEF shows or resizes this strip.
    const int room = width > 0 ? std::max(0, width - kFixed) : 2 * wanted;
    const int budget = std::min(wanted, room - std::min(room / 3, scale.Dip(96)));
    const int status = std::max(1, scale.Dip(80) * budget / wanted);
    const int button = std::max(1, scale.Dip(36) * budget / wanted);
    return {bar, scale.Dip(14), status, button,
            std::min(scale.Dip(13), std::max(9, status * 13 / 80)),
            std::min(scale.Dip(16), std::max(10, button / 2))};
  }

  bool operator==(const FindMetrics& b) const {
    return height == b.height && edit_font == b.edit_font && status_width == b.status_width &&
           button_width == b.button_width && status_font == b.status_font &&
           button_font == b.button_font;
  }
};

// No text, selection, focus or Find/StopFinding calls during a layout change.
// Avoid resetting the field font on each horizontal resize or while typing.
template <typename Field, typename Button>
void ApplyFindMetrics(const FindMetrics& old, const FindMetrics& next, Field& edit,
                      Button& status, Button& previous, Button& following, Button& close) {
  const auto font = [](int px) { return "sans-serif, " + std::to_string(px) + "px"; };
  if (old.edit_font != next.edit_font) edit.SetFontList(font(next.edit_font));
  const auto adjust = [&](Button& control, int width, int old_font, int new_font) {
    if (new_font != old_font) control.SetFontList(font(new_font));
    const int height = next.height - 2 * FindMetrics::kVertical;
    control.SetMaximumSize(CefSize());
    control.SetMinimumSize(CefSize(width, height - 2));
    control.SetMaximumSize(CefSize(width, height));
  };
  adjust(status, next.status_width, old.status_font, next.status_font);
  for (auto* button : {&previous, &following, &close})
    adjust(*button, next.button_width, old.button_font, next.button_font);
}

}  // namespace rooted::linux_pilot
