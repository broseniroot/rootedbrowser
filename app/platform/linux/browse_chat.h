#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace rooted::linux_pilot {

// Deliberately not a browser service. In this diagnostic mode one explicitly
// submitted text can be echoed. No conversation, URL, provider or API key is
// accepted here. The delayed UI task gets only a weak identity, never text.
class ChatFixture final {
 public:
  ChatFixture() = default;
  ChatFixture(const ChatFixture&) = delete;
  ChatFixture& operator=(const ChatFixture&) = delete;

  struct Request {
    const int id;
    std::string text;
  };
  using Ticket = std::weak_ptr<const Request>;

  static bool Allowed(bool requested, bool private_window, bool local_profile) {
    return requested && !private_window && !local_profile;
  }

  static bool ValidText(std::string_view text) {
    // The DOM and parser independently limit the input to 16k UTF-16 units.
    if (text.empty() || text.size() > 48000) return false;
    bool nonblank = false;
    for (unsigned char c : text) {
      if ((c < 0x20 && c != '\n' && c != '\t') || c == 0x7f) return false;
      if (c > ' ') nonblank = true;
    }
    return nonblank;
  }

  bool Open() {
    if (open_) return false;
    open_ = true;
    last_id_ = 0;
    return true;
  }

  Ticket Submit(int id, std::string text) {
    if (!open_ || pending_ || id <= last_id_ || !ValidText(text)) return {};
    last_id_ = id;
    pending_ = std::make_shared<Request>(Request{id, std::move(text)});
    return pending_;
  }

  bool Current(const Ticket& ticket) const {
    return open_ && pending_ && ticket.lock() == pending_;
  }

  bool Cancel(int id) {
    if (!open_ || !pending_ || pending_->id != id) return false;
    pending_->text.clear();
    pending_.reset();
    return true;
  }

  std::optional<std::string> Echo(const Ticket& ticket) {
    if (!Current(ticket)) return std::nullopt;
    auto result = std::move(pending_->text);
    pending_.reset();
    return result;
  }

  void Close() {
    if (pending_) Cancel(pending_->id);
    open_ = false;
  }

  bool open() const { return open_; }

 private:
  bool open_ = false;
  int last_id_ = 0;
  std::shared_ptr<Request> pending_;
};

}  // namespace rooted::linux_pilot
