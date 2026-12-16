#include "browse_context_menu.h"

#include <utility>

#include "context_menu_policy.h"
#include "browse_policy.h"

namespace rooted::linux_pilot {
namespace {
using Browser = CefRefPtr<CefBrowser>;
using Frame = CefRefPtr<CefFrame>;
using Params = CefRefPtr<CefContextMenuParams>;

bool Usable(Browser browser, Frame frame, Params params, bool active, bool text_only) {
  if (!active || !browser || !browser->IsValid() || !frame || !frame->IsValid() ||
      !params || params->IsCustomMenu()) return false;
  if (text_only && (!frame->IsMain() || !params->IsEditable())) return false;
  const auto owner = frame->GetBrowser();
  return owner && owner->IsSame(browser);
}

struct Targets {
  std::optional<std::string> link, image, search;
};

Targets Available(Params params, bool text_only, bool room, const std::string& engine) {
  if (text_only || params->IsEditable()) return {};
  const auto flags = params->GetTypeFlags();
  return {
    (flags & CM_TYPEFLAG_LINK) ? HttpURL(params->GetLinkUrl()) : std::nullopt,
    room && params->GetMediaType() == CM_MEDIATYPE_IMAGE ? HttpURL(params->GetSourceUrl()) : std::nullopt,
    room && (flags & CM_TYPEFLAG_SELECTION)
        ? SearchSelectionTarget(params->GetSelectionText(), engine) : std::nullopt,
  };
}

PageMenuInput Input(Browser browser, Params params, bool text_only, bool room, const Targets& targets) {
  return {params->IsEditable(), (params->GetTypeFlags() & CM_TYPEFLAG_SELECTION) != 0,
          static_cast<unsigned>(params->GetEditStateFlags()), !text_only && browser->CanGoBack(),
          !text_only && browser->CanGoForward(), text_only,
          room && targets.link.has_value(), targets.image.has_value(), targets.search.has_value(),
          targets.link.has_value()};
}
}  // namespace

void WebContextMenu::Prepare(Browser browser, Frame frame, Params params,
                             CefRefPtr<CefMenuModel> menu, bool active, bool russian,
                             bool room, const std::string& engine) {
  Clear();
  if (!menu || !menu->Clear() || !Usable(browser, frame, params, active, text_only_)) return;
  const auto id = browser->GetIdentifier();
  auto token = frame->GetIdentifier().ToString();
  if (id <= 0 || token.empty()) return;
  std::vector<int> enabled;
  const auto targets = Available(params, text_only_, room, engine);
  for (const auto& item : PageMenu(Input(browser, params, text_only_, room, targets), russian)) {
    if ((item.separate && !menu->AddSeparator()) ||
        !menu->AddItem(item.command, item.label) ||
        (!item.enabled && !menu->SetEnabled(item.command, false))) {
      menu->Clear();
      return;
    }
    if (item.enabled) enabled.push_back(item.command);
  }
  if (!text_only_) menu->SetAccelerator(MENU_ID_RELOAD, 'R', false, true, false);
  browser_id_ = id;
  frame_id_ = std::move(token);
  enabled_ = std::move(enabled);
}

std::optional<PageMenuLaunch> WebContextMenu::Execute(Browser browser, Frame frame, Params params,
                             int command, bool active, bool room, const std::string& engine) {
  // Consume the snapshot before invoking CEF: callbacks can navigate or close
  // the tab synchronously. No command should be replayed against another frame.
  const int id = browser_id_;
  const auto token = std::move(frame_id_);
  const auto offered = std::move(enabled_);
  Clear();
  if (!Usable(browser, frame, params, active, text_only_)) return std::nullopt;
  auto targets = Available(params, text_only_, room, engine);
  if (!PageMenuAllows(offered, id, token, browser->GetIdentifier(), frame->GetIdentifier(),
                      command, Input(browser, params, text_only_, room, targets), frame->IsFocused()))
    return std::nullopt;
  if (command == kPageOpenLink)
    return PageMenuLaunch{std::move(*targets.link), PageMenuLaunchKind::Background};
  if (command == kPageOpenPrivateLink)
    return PageMenuLaunch{std::move(*targets.link), PageMenuLaunchKind::PrivateWindow};
  if (command == kPageOpenImage)
    return PageMenuLaunch{std::move(*targets.image), PageMenuLaunchKind::Background};
  if (command == kPageSearchSelection)
    return PageMenuLaunch{std::move(*targets.search), PageMenuLaunchKind::Foreground};
  // Use CEF's native editing path. The shell never reads the user's clipboard
  // or injects a script, and a missing capability never falls back to Chrome.
  switch (command) {
    case MENU_ID_UNDO: frame->Undo(); break;
    case MENU_ID_REDO: frame->Redo(); break;
    case MENU_ID_CUT: frame->Cut(); break;
    case MENU_ID_COPY: frame->Copy(); break;
    case MENU_ID_PASTE: frame->Paste(); break;
    case MENU_ID_PASTE_MATCH_STYLE: frame->PasteAndMatchStyle(); break;
    case MENU_ID_DELETE: frame->Delete(); break;
    case MENU_ID_SELECT_ALL: frame->SelectAll(); break;
    case MENU_ID_BACK: browser->GoBack(); break;
    case MENU_ID_FORWARD: browser->GoForward(); break;
    case MENU_ID_RELOAD: browser->Reload(); break;
  }
  return std::nullopt;
}

void WebContextMenu::Clear() {
  browser_id_ = 0;
  frame_id_.clear();
  enabled_.clear();
}
}  // namespace rooted::linux_pilot
