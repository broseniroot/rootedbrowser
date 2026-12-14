#pragma once

#include <string>

#include "include/cef_base.h"

namespace rooted::linux_pilot {

// Only the native in-page search strip uses these colors. Never recolor the
// whole window, a site's renderer, profile preferences or the OS. The palette
// test compares every entry to the common Windows CSS, including dark/light
// overrides, explicit selection ink and the colors used on disabled status.
struct FindPalette {
  cef_color_t surface, raised, text, muted, accent, ink;
};

class FindAppearance {
 public:
  bool Set(const std::string& theme, const std::string& accent) {
    const int value = accent == "mint" ? 0 : accent == "ice" ? 1 :
                      accent == "sand" ? 2 : accent == "lilac" ? 3 : -1;
    if (value < 0 || (theme != "dark" && theme != "light" && theme != "system"))
      return false;
    theme_ = theme;
    accent_ = value;
    return true;
  }

  FindPalette Resolve(cef_color_t background) const {
    // CEF Views reports native colors, not the media query of the web page.
    // Use only the effective native background for system mode. Keep the
    // explicit ROOTED theme when the OS palette changes.
    const bool bright = CefColorGetA(background) == 255 &&
        299 * CefColorGetR(background) + 587 * CefColorGetG(background) +
        114 * CefColorGetB(background) >= 128000;
    const bool light = theme_ == "light" || (theme_ == "system" && bright);
    constexpr cef_color_t accents[2][4] = {
        {0xffb6e9c7, 0xffb3d3ff, 0xffedc8a0, 0xffd2c3f5},
        {0xff2c6841, 0xff2c5e9d, 0xff825625, 0xff72539a}};
    constexpr cef_color_t ink[4] = {0xff172d1f, 0xff182b44, 0xff352819, 0xff302442};
    if (light)
      return {0xfffcfdf9, 0xffe5ebdf, 0xff213127, 0xff55655a, accents[1][accent_], 0xffffffff};
    return {0xff1d2521, 0xff29332d, 0xffedf1ec, 0xffa2ada5, accents[0][accent_], ink[accent_]};
  }

 private:
  std::string theme_ = "dark";
  int accent_ = 0;
};

template <typename Panel, typename Field, typename Button>
void PaintFindBar(const FindPalette& colors, Panel& strip, Field& field, Button& status,
                  Button& previous, Button& next, Button& close) {
  strip.SetBackgroundColor(colors.surface);
  field.SetBackgroundColor(colors.raised);
  field.SetTextColor(colors.text);
  field.SetPlaceholderTextColor(colors.muted);
  field.SetSelectionBackgroundColor(colors.accent);
  field.SetSelectionTextColor(colors.ink);
  status.SetBackgroundColor(colors.surface);
  status.SetTextColor(CEF_BUTTON_STATE_DISABLED, colors.muted);
  for (auto* button : {&previous, &next, &close}) {
    button->SetBackgroundColor(colors.surface);
    button->SetEnabledTextColors(colors.accent);
    button->SetTextColor(CEF_BUTTON_STATE_HOVERED, colors.text);
    button->SetTextColor(CEF_BUTTON_STATE_PRESSED, colors.text);
  }
}

}  // namespace rooted::linux_pilot
