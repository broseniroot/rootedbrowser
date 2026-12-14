#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace rooted::linux_pilot {

enum class ChatMode { Off, Echo, Manual };

// A native textfield is single-line. Do not let it silently drop line
// breaks, tabs or directional formatting; the network input is unchanged.
inline std::string ChatReviewLine(std::string_view text) {
  std::string line;
  for (size_t i = 0; i < text.size(); ++i) {
    const auto c = static_cast<unsigned char>(text[i]);
    if (c == '\n') line += "\\n";
    else if (c == '\t') line += "\\t";
    else if (c == '\\') line += "\\\\";
    else if (c == 0xe2 && i + 2 < text.size()) {
      const auto b = static_cast<unsigned char>(text[i + 1]);
      const auto d = static_cast<unsigned char>(text[i + 2]);
      if ((b == 0x80 && (d == 0x8e || d == 0x8f || (d >= 0xa8 && d <= 0xae))) ||
          (b == 0x81 && d >= 0xa6 && d <= 0xa9)) {
        constexpr char hex[] = "0123456789abcdef";
        line += "\\u20";
        line += hex[((b & 3) << 2) | ((d >> 4) & 3)];
        line += hex[d & 15];
        i += 2;
      } else line += text[i];
    } else line += text[i];
  }
  return line;
}

// Fixed at creation of the initial temporary window. The renderer can ask
// to review one text, cancel or close. It cannot select the mode, approve,
// supply a credential or read the address of any document in the browser.
class ChatSession final {
 public:
  explicit ChatSession(ChatMode mode) : mode_(mode) {}
  ChatSession(const ChatSession&) = delete;
  ChatSession& operator=(const ChatSession&) = delete;

  struct Request {
    const int id;
    std::string text;
    bool approved = false;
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

  bool enabled() const { return mode_ == ChatMode::Echo || manual(); }
  bool manual() const { return mode_ == ChatMode::Manual; }
  bool Open() {
    if (!enabled() || open_) return false;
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
    if (mode_ != ChatMode::Echo || !Current(ticket)) return std::nullopt;
    auto result = std::move(pending_->text);
    pending_.reset();
    return result;
  }

  // Native review is bound to this exact immutable request, not only to
  // its renderer id (which may start over after closing the panel).
  std::optional<std::string> Approve(const Ticket& ticket) {
    if (!manual() || !Current(ticket) || pending_->approved) return std::nullopt;
    pending_->approved = true;
    return std::exchange(pending_->text, {});
  }
  bool Finish(const Ticket& ticket) {
    if (!manual() || !Current(ticket) || !pending_->approved) return false;
    pending_.reset();
    return true;
  }

  void Close() {
    if (pending_) Cancel(pending_->id);
    open_ = false;
  }

  bool open() const { return open_; }

 private:
  const ChatMode mode_;
  bool open_ = false;
  int last_id_ = 0;
  std::shared_ptr<Request> pending_;
};

}  // namespace rooted::linux_pilot
