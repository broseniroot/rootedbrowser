#pragma once

#include <algorithm>

#include "tab_ledger.h"

namespace rooted::linux_pilot {

// CefKeyEvent::windows_key_code uses DOM key codes even on Linux. Ignore
// platform scan codes and text produced by a particular keyboard layout.
inline constexpr int kTabKeyCode = 0x09;
enum class TabCycle { Pass, Consumed, Switched };

inline TabCycle CycleShortcut(TabModel& model, const TabLedger& ledger, TabId source,
                              bool ready, bool owns, const CefKeyEvent& key) {
  if (key.type != KEYEVENT_RAWKEYDOWN || key.windows_key_code != kTabKeyCode ||
      !(key.modifiers & EVENTFLAG_CONTROL_DOWN) ||
      (key.modifiers & (EVENTFLAG_ALT_DOWN | EVENTFLAG_ALTGR_DOWN | EVENTFLAG_COMMAND_DOWN)) ||
      !ready || !owns || !ledger.Live(source) || model.stopping() ||
      (source && source != model.active()))
    return TabCycle::Pass;

  if (key.modifiers & EVENTFLAG_IS_REPEAT) return TabCycle::Consumed;

  // Do not hide the current content until its successor can take focus.
  // Walk the existing order at most once, committing only the final choice.
  const auto& tabs = model.tabs();
  const auto active = std::find_if(tabs.begin(), tabs.end(),
                                   [&](const Tab& tab) { return tab.id == model.active(); });
  if (active == tabs.end()) return TabCycle::Consumed;
  auto next = active;
  for (std::size_t checked = 1; checked < tabs.size(); ++checked) {
    if (key.modifiers & EVENTFLAG_SHIFT_DOWN) {
      if (next == tabs.begin()) next = tabs.end();
      --next;
    } else if (++next == tabs.end()) {
      next = tabs.begin();
    }
    if (next->phase == Phase::Ready && ledger.Live(next->id)) {
      model.Activate(next->id);
      return TabCycle::Switched;
    }
  }
  return TabCycle::Consumed;
}

}  // namespace rooted::linux_pilot
