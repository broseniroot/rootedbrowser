#pragma once

#include <string>
#include <vector>

#include "include/cef_context_menu_handler.h"

namespace rooted::linux_pilot {

// CEF UI thread only. Each web client owns a separate instance. The trusted
// address bar uses its own edit-only instance with no navigation commands.
// Never retain CEF references, URLs, clipboard contents or selected text.
class WebContextMenu {
 public:
  explicit WebContextMenu(bool text_only = false) : text_only_(text_only) {}
  void Prepare(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
               CefRefPtr<CefContextMenuParams> params, CefRefPtr<CefMenuModel> menu,
               bool active, bool russian);
  // The embedding callback consumes every command, including rejected ones.
  void Execute(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
               CefRefPtr<CefContextMenuParams> params, int command, bool active);
  void Clear();

 private:
  const bool text_only_;
  int browser_id_ = 0;
  std::string frame_id_;
  std::vector<int> enabled_;
};

}  // namespace rooted::linux_pilot
