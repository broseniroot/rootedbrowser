#pragma once

#include <functional>
#include <string>

#include "chat_effort.h"
#include "include/views/cef_browser_view.h"
#include "ui_scale.h"

namespace rooted::linux_pilot {

// A Views-only, transient, browser-modal form attached to the chat dock.
// There is no renderer in this dialog. No secret ever enters the panel's
// message router. An empty decision is cancellation, not authorization.
class ChatApproval final {
 public:
  using Decision = std::function<void(std::string, std::string&&, ChatEffort)>;

  ChatApproval();
  ~ChatApproval();
  ChatApproval(const ChatApproval&) = delete;
  ChatApproval& operator=(const ChatApproval&) = delete;

  bool Show(CefRefPtr<CefBrowserView> panel, const std::string& text,
            const UiScale& scale, bool ru, const std::string& theme,
            const std::string& accent, Decision done);
  bool visible() const;
  void Dismiss();

 private:
  class Dialog;
  CefRefPtr<Dialog> dialog_;
};

}  // namespace rooted::linux_pilot
