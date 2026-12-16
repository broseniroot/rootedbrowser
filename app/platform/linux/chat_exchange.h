#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>

#include "chat_transport.h"
#include "include/cef_request.h"
#include "include/cef_response.h"

namespace rooted::linux_pilot::chat_detail {

// These are constants, not route options. In particular there is no test
// server setting, environment lookup, provider discovery or credential file.
inline constexpr char kEndpoint[] = "https://api.openai.com/v1/responses";
inline constexpr int kOutputTokens = 2048;
inline constexpr size_t kMaxReplyBytes = 1024 * 1024;
inline constexpr int64_t kTimeoutMs = 60000;

CefRefPtr<CefRequest> MakePost(const std::string& model, const std::string& key,
                              const std::string& text, ChatEffort effort = ChatEffort::Default);

// Exactly one request and one delivery. This part is also exercised by an
// in-process test adapter; the network starter is not linked into its test.
class Operation final {
 public:
  Operation(CefRefPtr<CefRequest> post, ChatTransport::Completion done)
      : post_(std::move(post)), done_(std::move(done)) {}
  Operation(const Operation&) = delete;
  Operation& operator=(const Operation&) = delete;
  ~Operation() { Cancel(); }

  bool active() const { return !!done_; }
  CefRefPtr<CefRequest> TakePost();
  void Attach(std::function<void()> abort);
  void Progress(int64_t current, int64_t total);
  void Data(const void* bytes, size_t length);
  void Complete(bool success, bool cached, CefRefPtr<CefResponse> response);
  void Unavailable();
  void Timeout();
  void Cancel();

 private:
  void Finish(ChatResult result, bool abort, bool notify = true);

  CefRefPtr<CefRequest> post_;
  ChatTransport::Completion done_;
  std::function<void()> abort_;
  bool started_ = false;
  std::string body_;
};

}  // namespace rooted::linux_pilot::chat_detail
