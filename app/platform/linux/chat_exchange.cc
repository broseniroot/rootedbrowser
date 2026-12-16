#include "chat_exchange.h"

#include <algorithm>
#include <string.h>

#include "include/cef_parser.h"

namespace rooted::linux_pilot {
namespace {

bool AlphaNumeric(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

bool Text(const std::string& text) {
  if (text.empty() || text.size() > 48000) return false;
  bool visible = false;
  for (unsigned char c : text) {
    if ((c < 0x20 && c != '\n' && c != '\t') || c == 0x7f) return false;
    visible |= c > ' ';
  }
  if (!visible) return false;
  const CefString value(text);
  return value.length() <= 16000 && value.ToString() == text;
}

ChatResult Failure(ChatError error) { return {error, {}}; }

bool Populated(CefRefPtr<CefDictionaryValue> object, const char* name) {
  return object->HasKey(name) && object->GetType(name) != VTYPE_NULL;
}

// Responses API wire format, not the SDK-only output_text convenience
// accessor. Never forward headers, provider diagnostic text, tool requests,
// summaries, annotations, links or metadata to the renderer.
ChatResult Decode(const std::string& body, CefRefPtr<CefRequest> post) {
  const auto invalid = Failure(ChatError::InvalidResponse);
  if (body.empty() || !post) return invalid;
  auto parsed = CefParseJSON(body.data(), body.size(), JSON_PARSER_RFC);
  if (!parsed || parsed->GetType() != VTYPE_DICTIONARY) return invalid;
  auto result = parsed->GetDictionary();
  if (!result || result->GetString("object") != "response") return invalid;
  if (result->GetString("status") == "incomplete" || Populated(result, "incomplete_details"))
    return Failure(ChatError::Incomplete);
  if (result->GetString("status") != "completed" || Populated(result, "error"))
    return Failure(ChatError::Rejected);
  auto output = result->GetList("output");
  if (!output || !output->GetSize() || output->GetSize() > 64) return invalid;
  std::string answer;
  for (size_t i = 0; i < output->GetSize(); ++i) {
    auto item = output->GetDictionary(i);
    if (!item) return invalid;
    const auto type = item->GetString("type");
    if (type == "reasoning") continue;  // not user-visible output
    if (type != "message" || item->GetString("role") != "assistant")
      return Failure(ChatError::Rejected);
    if (item->GetString("status") != "completed") return Failure(ChatError::Incomplete);
    auto content = item->GetList("content");
    if (!content || !content->GetSize() || content->GetSize() > 64) return invalid;
    for (size_t part = 0; part < content->GetSize(); ++part) {
      auto field = content->GetDictionary(part);
      if (!field) return invalid;
      if (field->GetString("type") != "output_text") return Failure(ChatError::Rejected);
      if (field->GetType("text") != VTYPE_STRING) return invalid;
      const auto words = field->GetString("text");
      if (words.length() > 16000) return Failure(ChatError::Incomplete);
      if (part == 0 && !answer.empty()) answer += '\n';
      answer += words.ToString();
      if (answer.size() > 48000) return Failure(ChatError::Incomplete);
    }
  }
  if (!Text(answer)) return invalid;
  // A reflected credential must not travel back over the local UI bridge.
  auto auth = post->GetHeaderByName("Authorization").ToString();
  const bool reflected = auth.size() <= 7 || auth.compare(0, 7, "Bearer ") != 0 ||
                         answer.find(auth.data() + 7, 0, auth.size() - 7) != std::string::npos;
  if (!auth.empty()) explicit_bzero(auth.data(), auth.size());
  if (reflected) return invalid;
  return {ChatError::None, std::move(answer)};
}

}  // namespace

bool ValidChatModel(std::string_view model) {
  return !model.empty() && model.size() <= 128 && AlphaNumeric(model.front()) &&
         std::all_of(model.begin(), model.end(), [](char c) {
           return AlphaNumeric(c) || c == '.' || c == '_' || c == ':' || c == '-';
         });
}

bool ValidChatKey(std::string_view key) {
  if (key.size() < 8 || key.size() > 512) return false;
  bool padding = false;
  size_t length = 0;
  for (char c : key) {
    if (c == '=') { padding = true; continue; }
    if (padding || (!AlphaNumeric(c) && std::string_view("._~+/-").find(c) == std::string_view::npos))
      return false;
    ++length;
  }
  return length >= 8;
}

namespace chat_detail {

CefRefPtr<CefRequest> MakePost(const std::string& model, const std::string& key,
                              const std::string& text, ChatEffort effort) {
  const auto* option = ChatEffortDetails(effort);
  if (!option || !ValidChatModel(model) || !ValidChatKey(key) || !Text(text) ||
      text.find(key) != std::string::npos || model.find(key) != std::string::npos)
    return nullptr;
  const auto fields = CefDictionaryValue::Create();
  const auto value = CefValue::Create();
  if (!fields || !value || !fields->SetString("model", model) ||
      !fields->SetString("input", text) || !fields->SetBool("store", false) ||
      !fields->SetBool("stream", false) || !fields->SetInt("max_output_tokens", kOutputTokens))
    return nullptr;
  if (effort != ChatEffort::Default) {
    const auto reasoning = CefDictionaryValue::Create();
    if (!reasoning || !reasoning->SetString("effort", option->wire) ||
        !fields->SetDictionary("reasoning", reasoning)) return nullptr;
  }
  if (!value->SetDictionary(fields)) return nullptr;
  const auto body = CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString();
  auto request = CefRequest::Create();
  auto post = CefPostData::Create();
  auto part = CefPostDataElement::Create();
  if (body.empty() || body.size() > 128 * 1024 || !request || !post || !part) return nullptr;
  part->SetToBytes(body.size(), body.data());
  if (!post->AddElement(part)) return nullptr;
  request->SetURL(kEndpoint);
  request->SetMethod("POST");
  request->SetReferrer("", REFERRER_POLICY_NO_REFERRER);
  request->SetFlags(UR_FLAG_DISABLE_CACHE | UR_FLAG_NO_RETRY_ON_5XX | UR_FLAG_STOP_ON_REDIRECT);
  request->SetHeaderByName("Content-Type", "application/json", true);
  request->SetHeaderByName("Accept", "application/json", true);
  auto auth = "Bearer " + key;
  request->SetHeaderByName("Authorization", auth, true);
  explicit_bzero(auth.data(), auth.size());
  request->SetPostData(post);
  return request;
}

CefRefPtr<CefRequest> Operation::TakePost() {
  if (!active() || started_ || !post_) return nullptr;
  started_ = true;  // one shot, including all error cases
  return post_;
}

void Operation::Attach(std::function<void()> abort) {
  if (active() && started_ && !abort_) abort_ = std::move(abort);
  else if (abort) abort();
}

void Operation::Progress(int64_t current, int64_t total) {
  constexpr auto limit = static_cast<int64_t>(kMaxReplyBytes);
  if (active() && started_ && (current > limit || total > limit))
    Finish(Failure(ChatError::Incomplete), true);
}

void Operation::Data(const void* bytes, size_t length) {
  if (!active() || !started_ || !length) return;
  if (!bytes || length > kMaxReplyBytes - body_.size()) {
    Finish(Failure(bytes ? ChatError::Incomplete : ChatError::InvalidResponse), true);
    return;
  }
  body_.append(static_cast<const char*>(bytes), length);
}

void Operation::Complete(bool success, bool cached, CefRefPtr<CefResponse> response) {
  if (!active() || !started_) return;
  const int status = response ? response->GetStatus() : 0;
  ChatResult result = Failure(ChatError::Network);
  if (cached || (response && response->GetURL() != kEndpoint))
    result = Failure(ChatError::InvalidResponse);
  else if (status == 401 || status == 403)
    result = Failure(ChatError::Auth);
  else if (status == 429)
    result = Failure(ChatError::RateLimit);
  else if (status == 408 || status == 504)
    result = Failure(ChatError::Timeout);
  else if (status && status != 200)
    result = Failure(ChatError::Rejected);
  else if (success && response && status == 200)
    result = response->GetMimeType() == "application/json" ? Decode(body_, post_)
                                                           : Failure(ChatError::InvalidResponse);
  Finish(std::move(result), false);
}

void Operation::Finish(ChatResult result, bool abort, bool notify) {
  if (!active()) return;
  auto done = std::exchange(done_, {});
  auto stop = std::exchange(abort_, {});
  post_ = nullptr;
  if (!body_.empty()) explicit_bzero(body_.data(), body_.size());
  body_.clear();
  // Reentrant completion on Cancel cannot win after the callback was detached.
  if (abort && stop) stop();
  stop = {};
  if (notify) done(std::move(result));
}

void Operation::Unavailable() { Finish(Failure(ChatError::Unavailable), true); }
void Operation::Timeout() { Finish(Failure(ChatError::Timeout), true); }
void Operation::Cancel() { Finish(Failure(ChatError::Unavailable), true, false); }

}  // namespace chat_detail
}  // namespace rooted::linux_pilot
