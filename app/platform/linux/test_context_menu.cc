#include "context_menu_policy.h"

#include <array>
#include <cstdio>
#include <string_view>

namespace {
using rooted::linux_pilot::PageMenu;
using rooted::linux_pilot::PageMenuAllows;
using rooted::linux_pilot::PageMenuInput;
using rooted::linux_pilot::kPageOpenLink;
using rooted::linux_pilot::kPageOpenImage;
using rooted::linux_pilot::kPageOpenPrivateLink;
using rooted::linux_pilot::kPageSearchSelection;
#define CHECK(test)                                                   \
  do {                                                                \
    if (!(test)) {                                                    \
      std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #test);   \
      return false;                                                   \
    }                                                                 \
  } while (false)

constexpr std::array<int, 8> edits = {
    MENU_ID_UNDO, MENU_ID_REDO, MENU_ID_CUT, MENU_ID_COPY, MENU_ID_PASTE,
    MENU_ID_PASTE_MATCH_STYLE, MENU_ID_DELETE, MENU_ID_SELECT_ALL};
constexpr std::array<unsigned, 8> flags = {
    CM_EDITFLAG_CAN_UNDO, CM_EDITFLAG_CAN_REDO, CM_EDITFLAG_CAN_CUT, CM_EDITFLAG_CAN_COPY,
    CM_EDITFLAG_CAN_PASTE, CM_EDITFLAG_CAN_PASTE, CM_EDITFLAG_CAN_DELETE, CM_EDITFLAG_CAN_SELECT_ALL};

bool Test() {
  for (const bool text_only : {false, true}) {
    for (unsigned mask = 0; mask < 128; ++mask) {
      // Translation, rich-edit or future flags cannot grant any action.
      const PageMenuInput input{true, true, mask | 0xffff0080u, false, true, text_only};
      const auto en = PageMenu(input, false);
      const auto ru = PageMenu(input, true);
      CHECK(en.size() == (text_only ? 8 : 11) && en.size() == ru.size());
      std::vector<int> enabled;
      for (size_t i = 0; i < en.size(); ++i) {
        CHECK(en[i].command == ru[i].command && en[i].enabled == ru[i].enabled);
        CHECK(en[i].label[0] && ru[i].label[0] && std::string_view(en[i].label) != ru[i].label);
        CHECK(en[i].separate == (i == edits.size()));
        if (i < edits.size()) {
          CHECK(en[i].command == edits[i] && en[i].enabled == bool(mask & flags[i]));
        }
        if (en[i].enabled) enabled.push_back(en[i].command);
      }
      for (const auto& item : en) {
        CHECK(PageMenuAllows(enabled, 4, "abc", 4, "abc", item.command, input, true) ==
              item.enabled);
        if (item.command >= MENU_ID_UNDO && item.command <= MENU_ID_SELECT_ALL)
          CHECK(!PageMenuAllows(enabled, 4, "abc", 4, "abc", item.command, input, false));
      }
      if (text_only) {
        for (const auto nav : {MENU_ID_BACK, MENU_ID_FORWARD, MENU_ID_RELOAD})
          CHECK(!PageMenuAllows({nav}, 4, "abc", 4, "abc", nav, input, true));
      }
    }
  }

  for (const bool back : {false, true}) {
    for (const bool forward : {false, true}) {
      for (const bool selection : {false, true}) {
        const PageMenuInput input{false, selection, 0xffffu, back, forward, false};
        const auto items = PageMenu(input, false);
        CHECK(items.size() == (selection ? 4 : 3));
        if (selection) CHECK(items[0].command == MENU_ID_COPY && items[0].enabled);
        const auto start = items.size() - 3;
        CHECK(items[start].command == MENU_ID_BACK && items[start].enabled == back);
        CHECK(items[start].separate == selection);
        CHECK(items[start + 1].command == MENU_ID_FORWARD && items[start + 1].enabled == forward);
        CHECK(items[start + 2].command == MENU_ID_RELOAD && items[start + 2].enabled);
        CHECK(PageMenuAllows({MENU_ID_COPY}, 4, "abc", 4, "abc", MENU_ID_COPY, input, true) ==
              selection);
        CHECK(!PageMenuAllows({MENU_ID_PASTE}, 4, "abc", 4, "abc", MENU_ID_PASTE, input, true));
      }
    }
  }
  CHECK(PageMenu({false, true, 0xffffu, true, true, true}, false).empty());
  constexpr std::array<int, 3> extras{kPageOpenLink, kPageOpenImage, kPageSearchSelection};
  const PageMenuInput links{false, true, 0, true, false, false, true, true, true};
  const auto entries = PageMenu(links, false), russian = PageMenu(links, true);
  CHECK(entries.size() == 7 && entries.size() == russian.size() && entries[3].separate);
  for (size_t i = 0; i < extras.size(); ++i) {
    const int id = extras[i];
    CHECK(entries[i].command == id && russian[i].command == id);
    CHECK(std::string_view(entries[i].label) != russian[i].label);
    CHECK(PageMenuAllows({id}, 3, "frame", 3, "frame", id, links, true));
    CHECK(PageMenuAllows({id}, 3, "frame", 3, "frame", id, links, false) ==
          (id != kPageSearchSelection));
    CHECK(!PageMenuAllows({id}, 3, "frame", 3, "different", id, links, true));
    CHECK(!PageMenuAllows({id}, 3, "frame", 3, "frame", id,
                          {true, true, 0, true, true, false, true, true, true}, true));
    CHECK(!PageMenuAllows({id}, 3, "frame", 3, "frame", id,
                          {false, true, 0, true, true, true, true, true, true}, true));
    CHECK(!PageMenuAllows({id}, 3, "frame", 3, "frame", id,
                          {false, true, 0, true, true, false}, true));
  }

  // The private window is a separate context and remains available
  // when the opener is at its ordinary tab limit.
  const PageMenuInput at_limit{false, true, 0, true, false, false, false, false, false, true};
  const auto private_entries = PageMenu(at_limit, false);
  CHECK(private_entries.front().command == kPageOpenPrivateLink && private_entries.front().enabled);
  CHECK(PageMenuAllows({kPageOpenPrivateLink}, 4, "abc", 4, "abc", kPageOpenPrivateLink, at_limit, false));
  CHECK(!PageMenuAllows({kPageOpenLink}, 4, "abc", 4, "abc", kPageOpenLink, at_limit, true));
  CHECK(!PageMenuAllows({kPageOpenPrivateLink}, 4, "abc", 5, "abc", kPageOpenPrivateLink, at_limit, true));
  CHECK(!PageMenuAllows({kPageOpenPrivateLink}, 4, "abc", 4, "abc", kPageOpenPrivateLink,
                        {true, true, 0, true, false, false, true, true, true, true}, true));
  const PageMenuInput input{true, true, 0xffffu, true, true, false};
  constexpr int back = MENU_ID_BACK;
  CHECK(PageMenuAllows({back}, 4, "abc", 4, "abc", back, input, false));
  CHECK(!PageMenuAllows({}, 4, "abc", 4, "abc", back, input, true));
  CHECK(!PageMenuAllows({back}, 4, "abc", 5, "abc", back, input, true));
  CHECK(!PageMenuAllows({back}, 4, "abc", 4, "def", back, input, true));
  CHECK(!PageMenuAllows({back}, 4, "", 4, "", back, input, true));
  CHECK(!PageMenuAllows({back}, 0, "abc", 0, "abc", back, input, true));
  CHECK(!PageMenuAllows({back}, 4, "abc", 4, "abc", back,
                        {true, true, 0xffffu, false, true, false}, true));
  CHECK(!PageMenuAllows({MENU_ID_CUT}, 4, "abc", 4, "abc", MENU_ID_CUT,
                        {true, true, 0, true, true, false}, true));
  for (const int command : std::array<int, 9>{
           MENU_ID_USER_FIRST, MENU_ID_USER_FIRST + 100, MENU_ID_USER_LAST,
           MENU_ID_VIEW_SOURCE, MENU_ID_PRINT, MENU_ID_RELOAD_NOCACHE, MENU_ID_FIND, -1, 0})
    CHECK(!PageMenuAllows({command}, 4, "abc", 4, "abc", command, input, true));
  return true;
}
}  // namespace

int main() {
  if (!Test()) return 1;
  std::puts("PASS web/omnibox menu policy: 128 edit masks, EN/RU, focus, scope and stale commands");
  return 0;
}
