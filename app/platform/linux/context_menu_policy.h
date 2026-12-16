#pragma once

#include <algorithm>
#include <string>
#include <vector>

#include "include/internal/cef_types.h"

namespace rooted::linux_pilot {

// Labels and order follow app/src/context_menu.cc. Use fixed native commands,
// not renderer-provided commands. The native caller supplies validated
// capabilities for the current link, image and selection.
struct PageMenuInput {
  bool editable;
  bool selection;
  unsigned edit_flags;
  bool back;
  bool forward;
  bool text_only;
  bool link = false;
  bool image = false;
  bool search = false;
  bool private_link = false;
};

inline constexpr int kPageOpenLink = MENU_ID_USER_FIRST + 201;
inline constexpr int kPageOpenImage = MENU_ID_USER_FIRST + 202;
inline constexpr int kPageSearchSelection = MENU_ID_USER_FIRST + 203;
inline constexpr int kPageOpenPrivateLink = MENU_ID_USER_FIRST + 204;

struct PageMenuEntry {
  int command;
  const char* label;
  bool enabled;
  bool separate = false;
};

inline std::vector<PageMenuEntry> PageMenu(const PageMenuInput& state, bool ru) {
  std::vector<PageMenuEntry> items;
  if (!state.text_only && !state.editable) {
    if (state.link) items.push_back({kPageOpenLink, ru ? "Открыть ссылку в новой вкладке" :
                                    "Open link in new tab", true});
    if (state.private_link) items.push_back({kPageOpenPrivateLink,
                                            ru ? "Открыть ссылку в приватном окне" :
                                                 "Open link in private window", true});
    if (state.image) items.push_back({kPageOpenImage, ru ? "Открыть изображение в новой вкладке" :
                                     "Open image in new tab", true});
    if (state.selection && state.search)
      items.push_back({kPageSearchSelection, ru ? "Искать выделенный текст" :
                       "Search selected text", true});
  }
  const auto edit = [&](int id, unsigned flag, const char* en, const char* russian) {
    items.push_back({id, ru ? russian : en, (state.edit_flags & flag) != 0});
  };
  if (state.editable) {
    edit(MENU_ID_UNDO, CM_EDITFLAG_CAN_UNDO, "Undo", "Отменить");
    edit(MENU_ID_REDO, CM_EDITFLAG_CAN_REDO, "Redo", "Повторить");
    edit(MENU_ID_CUT, CM_EDITFLAG_CAN_CUT, "Cut", "Вырезать");
    edit(MENU_ID_COPY, CM_EDITFLAG_CAN_COPY, "Copy", "Копировать");
    edit(MENU_ID_PASTE, CM_EDITFLAG_CAN_PASTE, "Paste", "Вставить");
    edit(MENU_ID_PASTE_MATCH_STYLE, CM_EDITFLAG_CAN_PASTE,
         "Paste as plain text", "Вставить как обычный текст");
    edit(MENU_ID_DELETE, CM_EDITFLAG_CAN_DELETE, "Delete", "Удалить");
    edit(MENU_ID_SELECT_ALL, CM_EDITFLAG_CAN_SELECT_ALL, "Select all", "Выделить всё");
  } else if (!state.text_only && state.selection) {
    items.push_back({MENU_ID_COPY, ru ? "Копировать" : "Copy", true, !items.empty()});
  }
  if (state.text_only) return items;
  items.push_back({MENU_ID_BACK, ru ? "Назад" : "Back", state.back, !items.empty()});
  items.push_back({MENU_ID_FORWARD, ru ? "Вперёд" : "Forward", state.forward});
  items.push_back({MENU_ID_RELOAD, ru ? "Перезагрузить" : "Reload", true});
  return items;
}

inline bool PageMenuAllows(const std::vector<int>& offered, int original_browser,
                           const std::string& original_frame, int browser,
                           const std::string& frame, int command,
                           const PageMenuInput& current, bool focused) {
  if (browser <= 0 || browser != original_browser || frame.empty() || frame != original_frame ||
      std::find(offered.begin(), offered.end(), command) == offered.end()) return false;
  for (const auto& item : PageMenu(current, false)) {
    if (item.command != command || !item.enabled) continue;
    const bool navigation = command == MENU_ID_BACK || command == MENU_ID_FORWARD ||
                            command == MENU_ID_RELOAD || command == kPageOpenLink ||
                            command == kPageOpenImage || command == kPageOpenPrivateLink;
    return navigation || focused;
  }
  return false;
}

}  // namespace rooted::linux_pilot
