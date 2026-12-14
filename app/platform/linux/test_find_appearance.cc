#include "find_appearance.h"

#include <cstdio>
#include <string>

namespace {
#define VERIFY_PALETTE(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed: %s\n", #expr); return 1; } } while (0)

// Deliberately color-only doubles. The production binder cannot change text,
// steal focus or move a selection while handling an OS appearance change.
struct Surface {
  cef_color_t background = 0;
  void SetBackgroundColor(cef_color_t value) { background = value; }
};
struct Field : Surface {
  cef_color_t text = 0, placeholder = 0, selection = 0, ink = 0;
  void SetTextColor(cef_color_t value) { text = value; }
  void SetPlaceholderTextColor(cef_color_t value) { placeholder = value; }
  void SetSelectionBackgroundColor(cef_color_t value) { selection = value; }
  void SetSelectionTextColor(cef_color_t value) { ink = value; }
};
struct Button : Surface {
  cef_color_t text[CEF_BUTTON_STATE_NUM_VALUES] = {};
  void SetTextColor(cef_button_state_t state, cef_color_t value) { text[state] = value; }
  void SetEnabledTextColors(cef_color_t value) {
    for (auto state : {CEF_BUTTON_STATE_NORMAL, CEF_BUTTON_STATE_HOVERED, CEF_BUTTON_STATE_PRESSED})
      text[state] = value;
  }
};
}  // namespace

int main() {
  using namespace rooted::linux_pilot;
  FindAppearance theme;
  Surface strip;
  Field field;
  Button status, previous, next, close;
  VERIFY_PALETTE(theme.Resolve(0xffffffff).accent == 0xffb6e9c7);
  for (const char* mode : {"light", "dark", "system"}) {
    for (const char* accent : {"mint", "ice", "sand", "lilac"}) {
      VERIFY_PALETTE(theme.Set(mode, accent));
      VERIFY_PALETTE(!theme.Set("unsupported", "mint"));
      VERIFY_PALETTE(!theme.Set("dark", "unknown"));
      for (bool light : {false, true}) {
        const auto palette = theme.Resolve(light ? 0xfff2f2f2 : 0xff222222);
        PaintFindBar(palette, strip, field, status, previous, next, close);
        VERIFY_PALETTE(status.background == strip.background);
        VERIFY_PALETTE(status.text[CEF_BUTTON_STATE_DISABLED] == field.placeholder);
        for (auto* control : {&previous, &next, &close}) {
          VERIFY_PALETTE(control->background == strip.background);
          VERIFY_PALETTE(control->text[CEF_BUTTON_STATE_NORMAL] == field.selection);
          VERIFY_PALETTE(control->text[CEF_BUTTON_STATE_HOVERED] == field.text);
          VERIFY_PALETTE(control->text[CEF_BUTTON_STATE_PRESSED] == field.text);
        }
        std::printf("%s %s %s %08x %08x %08x %08x %08x %08x\n",
                    mode, accent, light ? "light" : "dark", strip.background,
                    field.background, field.text, field.placeholder, field.selection, field.ink);
      }
    }
  }
  return 0;
}
