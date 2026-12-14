#include "browse_keys.h"

#include <cstdio>

int main() {
  using K = rooted::linux_pilot::BrowseKey;
  constexpr unsigned c = EVENTFLAG_CONTROL_DOWN;
  constexpr unsigned s = EVENTFLAG_SHIFT_DOWN;
  constexpr unsigned a = EVENTFLAG_ALT_DOWN;
  struct Binding { unsigned mods; int code; K action; };
  constexpr Binding defaults[] = {
      {c, 'F', K::Find}, {0, 0x7A, K::Fullscreen}, {0, 0x79, K::MainMenu},
      {c, 'L', K::Location}, {c, 'T', K::NewTab}, {c, 'W', K::CloseTab},
      {c, 0x73, K::CloseTab}, {c, 9, K::NextTab}, {c|s, 9, K::PreviousTab},
      {a, 0x24, K::Home}, {a, 0x25, K::Back}, {a, 0x27, K::Forward}, {c, 'R', K::Reload},
      {0, 0x74, K::Reload}, {0, 0x1B, K::Stop}, {c, 0xBB, K::ZoomIn},
      {c|s, 0xBB, K::ZoomIn}, {c, 0x6B, K::ZoomIn}, {c, 0xBD, K::ZoomOut},
      {c, 0x6D, K::ZoomOut}, {c, '0', K::ZoomReset}, {c, 'D', K::Bookmark},
      {c, 'H', K::History}, {c, 'J', K::Downloads}, {c, 'B', K::Bookmarks}, {c, 'N', K::NewWindow},
      {c|s, 'N', K::NewPrivateWindow},
      {c|s, 'W', K::CloseWindow}, {c|s, 'B', K::ToggleBar}, {c|s, 'T', K::ReopenTab},
      {c, '1', K::SelectTab}, {c, '2', K::SelectTab}, {c, '3', K::SelectTab},
      {c, '4', K::SelectTab}, {c, '5', K::SelectTab}, {c, '6', K::SelectTab},
      {c, '7', K::SelectTab}, {c, '8', K::SelectTab}, {c, '9', K::SelectTab}};
  int checked = 0;
  const auto expect = [&](CefKeyEvent key, K expected, bool fixture = false) {
    ++checked;
    const K got = rooted::linux_pilot::BrowseShortcut(key, fixture);
    if (got == expected) return true;
    std::fprintf(stderr, "key=%x mods=%x type=%d: %d instead of %d\n",
                 key.windows_key_code, key.modifiers, int(key.type), int(got), int(expected));
    return false;
  };
  for (const auto& binding : defaults) {
    CefKeyEvent key;
    key.type = KEYEVENT_RAWKEYDOWN;
    key.windows_key_code = binding.code;
    key.native_key_code = 0xFE;
    key.unmodified_character = u'ж';
    key.modifiers = binding.mods;
    if (!expect(key, binding.action) || !expect(key, binding.action, true)) return 1;
    key.modifiers |= EVENTFLAG_NUM_LOCK_ON | EVENTFLAG_CAPS_LOCK_ON;
    if (!expect(key, binding.action)) return 1;
    key.modifiers |= EVENTFLAG_IS_REPEAT;
    if (!expect(key, K::Consume)) return 1;
    key.modifiers = binding.mods | EVENTFLAG_ALTGR_DOWN;
    if (!expect(key, K::Pass)) return 1;
    key.modifiers = binding.mods | EVENTFLAG_COMMAND_DOWN;
    if (!expect(key, K::Pass)) return 1;
    key.modifiers = binding.mods;
    for (const auto type : {KEYEVENT_KEYUP, KEYEVENT_KEYDOWN, KEYEVENT_CHAR}) {
      key.type = type;
      if (!expect(key, K::Pass)) return 1;
    }
  }
  // Do not turn IME process keys, menu shortcuts, plain text or dismissal of
  // a focused editor into browser commands.
  for (const auto& item : {Binding{c, 0xE5, K::Pass}, Binding{c|a, 'T', K::Pass},
                          Binding{c|s, 'N', K::NewPrivateWindow}, Binding{0, 'L', K::Pass},
                          Binding{0, 0x1B, K::Pass}, Binding{0, 9, K::Pass},
                          Binding{s, 0x79, K::Pass}, Binding{a, 0x79, K::Pass},
                          Binding{c, 0x79, K::Pass}, Binding{0, 0x79, K::MainMenu},
                          Binding{c, 'L', K::Location}, Binding{c, 'V', K::Pass}}) {
    CefKeyEvent key;
    key.type = KEYEVENT_RAWKEYDOWN;
    key.focus_on_editable_field = 1;
    key.windows_key_code = item.code;
    key.modifiers = item.mods;
    if (!expect(key, item.action)) return 1;
  }
  // The user may be using a non-Latin input layout. Only recognize
  // the virtual A key, not produced text, IME, AltGr or the character event.
  for (bool enabled : {false, true}) {
    for (unsigned mods : {0u, c, s, c|s, a, c|a, s|a, c|s|a}) {
      CefKeyEvent key;
      key.type = KEYEVENT_RAWKEYDOWN;
      key.windows_key_code = 'A';
      key.native_key_code = 0xFE;
      key.unmodified_character = u'ф';
      key.focus_on_editable_field = 1;
      key.modifiers = mods;
      const bool toggle = enabled && mods == (c|s);
      if (!expect(key, toggle ? K::Chat : K::Pass, enabled)) return 1;
      key.modifiers |= EVENTFLAG_CAPS_LOCK_ON | EVENTFLAG_NUM_LOCK_ON;
      if (!expect(key, toggle ? K::Chat : K::Pass, enabled)) return 1;
      key.modifiers |= EVENTFLAG_IS_REPEAT;
      if (!expect(key, toggle ? K::Consume : K::Pass, enabled)) return 1;
      key.modifiers = mods | EVENTFLAG_ALTGR_DOWN;
      if (!expect(key, K::Pass, enabled)) return 1;
      key.modifiers = mods | EVENTFLAG_COMMAND_DOWN;
      if (!expect(key, K::Pass, enabled)) return 1;
      key.modifiers = mods;
      for (auto type : {KEYEVENT_KEYUP, KEYEVENT_KEYDOWN, KEYEVENT_CHAR}) {
        key.type = type;
        if (!expect(key, K::Pass, enabled)) return 1;
      }
      key.type = KEYEVENT_RAWKEYDOWN;
      key.windows_key_code = 0xE5;
      key.unmodified_character = u'A';
      if (!expect(key, K::Pass, enabled)) return 1;
    }
  }
  // The omnibox must be able to move/select to the start of its text.
  // Only Alt+Home invokes the home action; AltGr and IME stay untouched.
  for (unsigned mods : {0u, c, s, c|s, a, c|a, s|a, c|s|a}) {
    CefKeyEvent key;
    key.type = KEYEVENT_RAWKEYDOWN;
    key.focus_on_editable_field = 1;
    key.windows_key_code = 0x24;
    key.modifiers = mods;
    if (!expect(key, mods == a ? K::Home : K::Pass)) return 1;
    key.modifiers |= EVENTFLAG_IS_REPEAT;
    if (!expect(key, mods == a ? K::Consume : K::Pass)) return 1;
    key.modifiers = mods | EVENTFLAG_ALTGR_DOWN;
    if (!expect(key, K::Pass)) return 1;
    key.modifiers = mods;
    key.windows_key_code = 0xE5;
    if (!expect(key, K::Pass)) return 1;
  }
  std::printf("%d keyboard routing checks passed\n", checked);
  return 0;
}
