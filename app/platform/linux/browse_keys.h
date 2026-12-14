#pragma once

#include "include/internal/cef_types_wrappers.h"

namespace rooted::linux_pilot {

enum class BrowseKey {
  Pass, Consume, Location, NewTab, CloseTab, NextTab, PreviousTab, Back, Forward,
  Reload, Stop, ZoomIn, ZoomOut, ZoomReset, Bookmark, History, Bookmarks,
  NewWindow, NewPrivateWindow, Downloads, CloseWindow, SelectTab, ReopenTab,
  ToggleBar, Find, Fullscreen, MainMenu, Settings, Design, Home, Chat
};

// Mirror app/src/hotkeys.cc defaults that the Linux shell implements. CEF's
// windows_key_code is the platform-independent DOM key, not a hardware code.
// Never infer actions from produced characters, IME text or layout-specific
// scan codes. Leave AltGr, Super, composition and unrelated combinations alone.
inline BrowseKey BrowseShortcut(const CefKeyEvent& key, bool chat_fixture = false) {
  using K = BrowseKey;
  if (key.type != KEYEVENT_RAWKEYDOWN ||
      (key.modifiers & (EVENTFLAG_ALTGR_DOWN | EVENTFLAG_COMMAND_DOWN)))
    return K::Pass;
  constexpr unsigned ctrl = EVENTFLAG_CONTROL_DOWN;
  constexpr unsigned shift = EVENTFLAG_SHIFT_DOWN;
  constexpr unsigned alt = EVENTFLAG_ALT_DOWN;
  constexpr int tab = 0x09, esc = 0x1B, home = 0x24, left = 0x25, right = 0x27;
  constexpr int f4 = 0x73, f5 = 0x74, f10 = 0x79, f11 = 0x7A, plus = 0xBB, minus = 0xBD;
  constexpr int add = 0x6B, subtract = 0x6D;
  const unsigned modifiers = key.modifiers & (ctrl | shift | alt);
  const int code = key.windows_key_code;
  K action = K::Pass;
  if (modifiers == ctrl) {
    if (code >= '1' && code <= '9') action = K::SelectTab;
    switch (code) {
      case 'L': action = K::Location; break;
      case 'F': action = K::Find; break;
      case 'T': action = K::NewTab; break;
      case 'W': case f4: action = K::CloseTab; break;
      case tab: action = K::NextTab; break;
      case 'R': action = K::Reload; break;
      case plus: case add: action = K::ZoomIn; break;
      case minus: case subtract: action = K::ZoomOut; break;
      case '0': action = K::ZoomReset; break;
      case 'D': action = K::Bookmark; break;
      case 'H': action = K::History; break;
      case 'J': action = K::Downloads; break;
      case 'B': action = K::Bookmarks; break;
      case 'N': action = K::NewWindow; break;
    }
  } else if (modifiers == (ctrl | shift)) {
    if (code == tab) action = K::PreviousTab;
    if (code == plus) action = K::ZoomIn;
    if (code == 'W') action = K::CloseWindow;
    if (code == 'N') action = K::NewPrivateWindow;
    if (code == 'T') action = K::ReopenTab;
    if (code == 'B') action = K::ToggleBar;
    // Windows toggle_ai. Never reserve the accelerator (even on repeat)
    // for normal or private windows without the explicit local test mode.
    if (code == 'A' && chat_fixture) action = K::Chat;
  } else if (modifiers == alt) {
    // Keep plain and selection-modified Home in the editor or web page.
    if (code == home) action = K::Home;
    if (code == left) action = K::Back;
    if (code == right) action = K::Forward;
  } else if (modifiers == 0) {
    if (code == f5) action = K::Reload;
    // Linux keyboard access to the same strip button. Shift+F10 remains
    // the current control's context menu, never the application menu.
    if (code == f10) action = K::MainMenu;
    if (code == f11) action = K::Fullscreen;
    if (code == esc && !key.focus_on_editable_field) action = K::Stop;
  }
  // Suppress autorepeats of recognized accelerators, especially Ctrl+W.
  if (action != K::Pass && (key.modifiers & EVENTFLAG_IS_REPEAT)) return K::Consume;
  return action;
}

}  // namespace rooted::linux_pilot
