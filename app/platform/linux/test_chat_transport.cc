// No socket, renderer, environment, production sender or real API key.
// The local adapter consumes the same CEF bytes and feeds the same response
// state machine. An assertion only prints a line number, never the request.
#include "chat_exchange.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <set>
#include <string>
#include <vector>

#include "include/cef_api_hash.h"
#include "include/cef_parser.h"

namespace {
using namespace rooted::linux_pilot;
using namespace rooted::linux_pilot::chat_detail;
using Error = ChatError;
int checks = 0;

void Check(bool ok, int line) {
  ++checks;
  if (!ok) {
    std::cerr << "Manual chat contract mismatch at line " << line << "\n";
    std::exit(1);
  }
}
#define ASSERT_LOCAL(x) Check(bool(x), __LINE__)

const std::string model = "synthetic.v1";
const std::string synthetic(37, 'x');
const std::string prompt = "Локальный запрос:\n\"quoted\" \\ <p>😀\t";
const std::string valid =
    R"({"object":"response","status":"completed","error":null,"incomplete_details":null,)"
    R"("output":[{"type":"reasoning","summary":[{"text":"not for UI"}]},)"
    R"({"type":"message","role":"assistant","status":"completed","content":[)"
    R"({"type":"output_text","text":"Тест 😀","annotations":[{"url":"ignored"}]},)"
    R"({"type":"output_text","text":" <b>ok</b>"}]}]})";
const std::string answer = "Тест 😀 <b>ok</b>";

std::string Change(std::string from, const std::string& to) {
  auto copy = valid;
  const auto i = copy.find(from);
  ASSERT_LOCAL(i != std::string::npos);
  copy.replace(i, from.size(), to);
  return copy;
}

void RequestBytes() {
  ASSERT_LOCAL(ValidChatModel("ft:synthetic-2025_a"));
  ASSERT_LOCAL(ValidChatModel(std::string(128, 'z')));
  ASSERT_LOCAL(!ValidChatModel(std::string(129, 'z')));
  for (auto sample : {"", "-id", "synthetic/id", "x\ry", "x\ny", "x y", "x?y", "x#y", "модель"})
    ASSERT_LOCAL(!ValidChatModel(sample) && !MakePost(sample, synthetic, prompt));
  ASSERT_LOCAL(ValidChatKey(std::string(8, 'x')) && ValidChatKey(std::string(512, 'x')));
  ASSERT_LOCAL(ValidChatKey("fake_test.0~1/+==") && !ValidChatKey("fake=test"));
  ASSERT_LOCAL(!ValidChatKey(std::string(513, 'x')) && !ValidChatKey("======="));
  for (int c = 0; c < 256; ++c) {
    const char ch = static_cast<char>(c);
    const std::string allowed = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    ASSERT_LOCAL(ValidChatModel(model + ch) == ((allowed + ".:_-").find(ch) != std::string::npos));
    ASSERT_LOCAL(ValidChatKey(synthetic + ch + "y") ==
          ((allowed + "._~+/-").find(ch) != std::string::npos));
  }
  for (auto s : {"", " ", "\n\t", "x\ry", "x\x7f", "\x01", "\xFF"})
    ASSERT_LOCAL(!MakePost(model, synthetic, s));
  ASSERT_LOCAL(!MakePost(model, synthetic, "avoid copying " + synthetic));
  ASSERT_LOCAL(!MakePost(synthetic, synthetic, prompt));
  ASSERT_LOCAL(!MakePost(model, synthetic, std::string(16001, 'a')));
  ASSERT_LOCAL(MakePost(model, synthetic, std::string(16000, 'a')));
  std::string unicode;
  for (int i = 0; i < 8000; ++i) unicode += "😀";
  ASSERT_LOCAL(MakePost(model, synthetic, unicode));
  ASSERT_LOCAL(!MakePost(model, synthetic, unicode + "!"));

  auto post = MakePost(model, synthetic, prompt);
  ASSERT_LOCAL(post && post->GetURL() == "https://api.openai.com/v1/responses" && post->GetMethod() == "POST");
  ASSERT_LOCAL(post->GetFlags() == (UR_FLAG_DISABLE_CACHE | UR_FLAG_NO_RETRY_ON_5XX | UR_FLAG_STOP_ON_REDIRECT));
  ASSERT_LOCAL(!(post->GetFlags() & UR_FLAG_ALLOW_STORED_CREDENTIALS));
  ASSERT_LOCAL(post->GetReferrerURL().empty() && post->GetFirstPartyForCookies().empty());
  CefRequest::HeaderMap headers;
  post->GetHeaderMap(headers);
  ASSERT_LOCAL(headers.size() == 3);
  ASSERT_LOCAL(post->GetHeaderByName("Authorization").ToString() == "Bearer " + synthetic);
  ASSERT_LOCAL(post->GetHeaderByName("Accept") == "application/json");
  ASSERT_LOCAL(post->GetHeaderByName("Content-Type") == "application/json");
  auto payload = post->GetPostData();
  ASSERT_LOCAL(payload && !payload->HasExcludedElements() && payload->GetElementCount() == 1);
  CefPostData::ElementVector entries;
  payload->GetElements(entries);
  ASSERT_LOCAL(entries.size() == 1 && entries.front()->GetType() == PDE_TYPE_BYTES);
  std::string body(entries.front()->GetBytesCount(), '\0');
  ASSERT_LOCAL(entries.front()->GetBytes(body.size(), body.data()) == body.size());
  ASSERT_LOCAL(body.find(synthetic) == std::string::npos);
  const auto parsed = CefParseJSON(body, JSON_PARSER_RFC);
  ASSERT_LOCAL(parsed && parsed->GetType() == VTYPE_DICTIONARY);
  const auto object = parsed->GetDictionary();
  ASSERT_LOCAL(object && object->GetSize() == 5 && object->GetString("model").ToString() == model);
  ASSERT_LOCAL(object->GetString("input").ToString() == prompt);
  ASSERT_LOCAL(object->GetType("stream") == VTYPE_BOOL && !object->GetBool("stream"));
  ASSERT_LOCAL(object->GetType("store") == VTYPE_BOOL && !object->GetBool("store"));
  ASSERT_LOCAL(object->GetInt("max_output_tokens") == 2048);
  ASSERT_LOCAL(!object->HasKey("reasoning"));

  const std::vector<std::pair<ChatEffort, std::string>> explicit_efforts{
      {ChatEffort::None, "none"}, {ChatEffort::Minimal, "minimal"}, {ChatEffort::Low, "low"},
      {ChatEffort::Medium, "medium"}, {ChatEffort::High, "high"}, {ChatEffort::ExtraHigh, "xhigh"},
      {ChatEffort::Max, "max"},
  };
  ASSERT_LOCAL(kChatEfforts.size() == explicit_efforts.size() + 1);
  ASSERT_LOCAL(kChatEfforts.front().value == ChatEffort::Default);
  for (const auto& [effort, expected] : explicit_efforts) {
    const auto request = MakePost(model, synthetic, prompt, effort);
    ASSERT_LOCAL(request && request->GetURL() == kEndpoint && request->GetFlags() == post->GetFlags());
    ASSERT_LOCAL(request->GetHeaderByName("Authorization") == post->GetHeaderByName("Authorization"));
    CefPostData::ElementVector parts;
    request->GetPostData()->GetElements(parts);
    ASSERT_LOCAL(parts.size() == 1 && parts.front()->GetType() == PDE_TYPE_BYTES);
    std::string bytes(parts.front()->GetBytesCount(), '\0');
    ASSERT_LOCAL(parts.front()->GetBytes(bytes.size(), bytes.data()) == bytes.size());
    ASSERT_LOCAL(bytes.find(synthetic) == std::string::npos);
    const auto data = CefParseJSON(bytes, JSON_PARSER_RFC);
    ASSERT_LOCAL(data && data->GetType() == VTYPE_DICTIONARY);
    auto fields = data->GetDictionary()->Copy(false);
    ASSERT_LOCAL(fields && fields->GetSize() == 6);
    const auto reasoning = fields->GetDictionary("reasoning");
    ASSERT_LOCAL(reasoning && reasoning->GetSize() == 1 && reasoning->GetString("effort") == expected);
    ASSERT_LOCAL(fields->Remove("reasoning") && fields->IsEqual(object));
  }
  ASSERT_LOCAL(!MakePost(model, synthetic, prompt, static_cast<ChatEffort>(999)));
}

// One in-memory adapter per test. No URL-constructing entry point exists.
struct Local {
  int sent = 0;
  int replies = 0;
  int stopped = 0;
  ChatResult got{Error::Invalid, {}};
  Operation op{MakePost(model, synthetic, prompt),
               [this](ChatResult reply) { ++replies; got = std::move(reply); }};

  void Start() {
    auto post = op.TakePost();
    ASSERT_LOCAL(post && !op.TakePost());
    ++sent;
    op.Attach([this] {
      ++stopped;
      op.Complete(false, false, nullptr);  // cancellation may call back synchronously
    });
  }
  void End(int status = 200, bool success = true, bool cached = false,
           const std::string& url = kEndpoint, const std::string& mime = "application/json") {
    auto response = CefResponse::Create();
    ASSERT_LOCAL(response);
    response->SetStatus(status);
    response->SetURL(url);
    response->SetMimeType(mime);
    op.Complete(success, cached, response);
  }
  void Expect(Error error) {
    ASSERT_LOCAL(!op.active() && !op.TakePost() && sent == 1 && replies == 1);
    ASSERT_LOCAL(got.error == error && (error == Error::None ? got.text == answer : got.text.empty()));
    op.Cancel();
    op.Timeout();
    op.Data(valid.data(), valid.size());
    End();
    ASSERT_LOCAL(replies == 1);
  }
};

void Responses() {
  for (size_t split = 0; split <= valid.size(); ++split) {
    Local l;
    l.Start();
    l.op.Progress(split, -1);
    l.op.Data(valid.data(), split);
    l.op.Data(valid.data() + split, valid.size() - split);
    l.End();
    l.Expect(Error::None);
    ASSERT_LOCAL(l.stopped == 0);
  }
  for (auto status : {201, 204, 206, 301, 302, 303, 307, 308, 400, 401, 403, 407, 408, 429,
                      500, 502, 503, 504}) {
    Local l;
    l.Start();
    l.op.Data(valid.data(), valid.size());
    l.End(status);
    l.Expect(status == 401 || status == 403 ? Error::Auth : status == 429 ? Error::RateLimit :
             status == 408 || status == 504 ? Error::Timeout : Error::Rejected);
  }
  for (const auto& input : std::vector<std::string>{
           "", "[]", "{}", "{", valid + "x", "{\"output_text\":\"shortcut\"}",
           Change("\"role\":\"assistant\"", "\"role\":\"user\""),
           Change("\"status\":\"completed\"", "\"status\":\"incomplete\""),
           Change("\"error\":null", "\"error\":{\"message\":\"private\"}"),
           Change("\"incomplete_details\":null", "\"incomplete_details\":{}"),
           Change("\"type\":\"message\"", "\"type\":\"function_call\""),
           Change("\"type\":\"reasoning\"", "\"type\":\"web_search_call\""),
           Change("\"type\":\"output_text\"", "\"type\":\"refusal\""),
           Change("Тест 😀", synthetic), Change("Тест 😀", "\\u0000"),
           Change("Тест 😀", std::string(16001, 'a'))}) {
    Local l;
    l.Start();
    l.op.Data(input.data(), input.size());
    l.End();
    ASSERT_LOCAL(!l.op.active() && l.replies == 1 && l.sent == 1);
    ASSERT_LOCAL(l.got.error != Error::None && l.got.text.empty());
  }
  for (int i = 0; i < 8; ++i) {
    Local l;
    l.Start();
    l.op.Data(valid.data(), valid.size());
    switch (i) {
      case 0: l.End(200, false); break;
      case 1: l.End(200, true, true); break;
      case 2: l.End(200, true, false, "https://example.invalid/"); break;
      case 3: l.End(200, true, false, kEndpoint, "text/html"); break;
      case 4: l.op.Data(valid.data(), std::numeric_limits<size_t>::max()); break;
      case 5: l.op.Progress(0, kMaxReplyBytes + 1); break;
      case 6: l.op.Progress(kMaxReplyBytes + 1, -1); break;
      case 7: l.op.Complete(false, false, nullptr); break;
    }
    l.Expect(i == 0 || i == 7 ? Error::Network :
             i >= 4 ? Error::Incomplete : Error::InvalidResponse);
    ASSERT_LOCAL(l.stopped == (i >= 4 && i <= 6));
  }
}

void TerminalOrder() {
  std::array<int, 5> order{0, 1, 2, 3, 4};
  do {
    Local l;
    l.Start();
    l.op.Data(valid.data(), valid.size());
    for (int action : order) {
      if (action == 0) l.op.Cancel();
      if (action == 1) l.op.Timeout();
      if (action == 2) l.End();
      if (action == 3) l.End(500);
      if (action == 4) l.op.Unavailable();
    }
    ASSERT_LOCAL(!l.op.active() && l.sent == 1 && !l.op.TakePost());
    ASSERT_LOCAL(l.replies == (order[0] != 0));
    ASSERT_LOCAL(l.stopped == (order[0] == 0 || order[0] == 1 || order[0] == 4));
    if (l.replies) l.Expect(order[0] == 1 ? Error::Timeout : order[0] == 2 ? Error::None :
                            order[0] == 3 ? Error::Rejected : Error::Unavailable);
  } while (std::next_permutation(order.begin(), order.end()));
  Local early;
  early.op.Cancel();
  ASSERT_LOCAL(!early.op.TakePost() && !early.op.active() && !early.replies && !early.stopped);
}
}  // namespace

int main() {
  const auto hash = cef_api_hash(CEF_API_VERSION, 0);
  ASSERT_LOCAL(hash && std::string(hash) == CEF_API_HASH_PLATFORM);
  RequestBytes();
  Responses();
  TerminalOrder();
  std::cout << "PASS " << checks << " manual chat checks: CEF POST + local adapter, "
            << valid.size() + 1 << " chunk boundaries, 120 terminal orders, no network\n";
}
