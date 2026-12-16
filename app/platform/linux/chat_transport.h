#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "chat_effort.h"
#include "include/cef_request_context.h"

namespace rooted::linux_pilot {

// No provider error body, account identifier, headers, model or prompt
// belongs in this result. The sole successful payload is assistant text.
enum class ChatError {
  None, Invalid, Unavailable, Auth, RateLimit, Timeout, Network, Rejected,
  Incomplete, InvalidResponse
};
struct ChatResult {
  ChatError error;
  std::string text;
};

bool ValidChatModel(std::string_view model);
bool ValidChatKey(std::string_view key);

namespace chat_detail {
class Operation;
}

// UI thread only. Own one transport per explicitly opted-in temporary
// window. There is no endpoint, credential store or conversation setting.
class ChatTransport final {
 public:
  using Completion = std::function<void(ChatResult)>;

  ChatTransport() = default;
  ~ChatTransport();
  ChatTransport(const ChatTransport&) = delete;
  ChatTransport& operator=(const ChatTransport&) = delete;

  // Call only from native approval, not from a renderer query. On success
  // completion runs asynchronously once, unless Cancel or destruction wins.
  // False means no request was started and completion will not be called.
  bool Send(std::string model, std::string key, std::string text, ChatEffort effort, Completion done,
            CefRefPtr<CefRequestContext> panel, CefRefPtr<CefRequestContext> local,
            CefRefPtr<CefRequestContext> network);
  void Cancel();
  bool busy() const;

 private:
  std::shared_ptr<chat_detail::Operation> pending_;
};

}  // namespace rooted::linux_pilot
