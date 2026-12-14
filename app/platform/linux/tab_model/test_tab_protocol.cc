// Contract + line-oriented test pipe. Real CEF JSON parser; no window or profile.
#include "tab_protocol.h"

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <utility>

#include "include/cef_api_hash.h"
#include "include/cef_parser.h"

namespace {
using namespace rooted::linux_pilot;

constexpr char kReady[] = R"({"cmd":"ready"})";
constexpr char kNew[] = R"({"cmd":"newTab","url":""})";
constexpr char kClose[] = R"({"cmd":"closeTab","id":1})";
constexpr char kActivate[] = R"({"cmd":"activateTab","id":1})";
int checks = 0;
void Require(bool ok, int line) {
  ++checks;
  if (!ok) {
    std::cerr << "Tab protocol failed at line " << line << '\n';
    std::exit(1);
  }
}
#define REQUIRE(expr) Require(static_cast<bool>(expr), __LINE__)

TabReply Accept(TabModel& model, const std::string& message) {
  auto result = DispatchTab(model, message);
  REQUIRE(result && !result->effects.exhausted && !result->effects.confirm);
  return std::move(*result);
}

void Deny(TabModel& model, const std::string& message, bool can_create = true) {
  const auto before = TabsJson(model, "en-US");
  REQUIRE(!DispatchTab(model, message, can_create));
  REQUIRE(before == TabsJson(model, "en-US"));
}

void Contract() {
  TabIds ids;
  TabModel model(ids);
  REQUIRE(Accept(model, kReady).ready && model.tabs().empty());
  model.Created(model.Open().create);
  REQUIRE(model.Open(false).create == 2 && model.active() == 1);
  for (int i = 0; i < 3; ++i) {
    const auto r = Accept(model, kReady);
    REQUIRE(r.ready && !r.focus && !r.effects.create && r.effects.defer_close.empty());
    REQUIRE(model.active() == 1 && model.tabs().size() == 2);
  }

  for (const auto* message : {
           "", "{", "null", "[]", "{}", R"({"cmd":"ready","id":1})",
           R"({"cmd":"ready","cmd":"ready"})", R"({"cmd":"ready",})",
           R"({"cmd":"newTab"})", R"({"cmd":"newTab","url":null})",
           R"({"cmd":"newTab","url":0})", R"({"cmd":"newTab","url":" "})",
           R"({"cmd":"newTab","url":"https://example.invalid/"})",
           R"({"cmd":"newTab","url":"rooted://app/newtab.html"})",
           R"({"cmd":"newTab","url":"not empty","url":""})",
           R"({"cmd":"newTab","url":"","background":false})",
           R"({"cmd":"activateTab"})", R"({"cmd":"activateTab","id":"1"})",
           R"({"cmd":"activateTab","id":false})", R"({"cmd":"activateTab","id":1.5})",
           R"({"cmd":"activateTab","id":1,"focus":0})",
           R"({"cmd":"activateTab","id":1,"unknown":true})",
           R"({"cmd":"activateTab","id":0})", R"({"cmd":"activateTab","id":-1})",
           R"({"cmd":"closeTab","id":2147483648})", R"({"cmd":"closeTab","id":3})",
           R"({"cmd":"closeTab","id":2,"id":1})", R"({"cmd":"closeTab","id":1,"focus":true})",
           R"({"cmd":"navigate","url":""})", R"({"cmd":"reorderTabs","order":[2,1]})",
           R"({"cmd":"created","id":2})", R"({"cmd":"closed","id":1})"})
    Deny(model, message);
  Deny(model, std::string(1024, ' ') + kReady);

  for (const auto* locale : {"en-US", "ru-RU"}) {
    const auto value = CefParseJSON(TabsJson(model, locale), JSON_PARSER_RFC);
    REQUIRE(value && value->GetType() == VTYPE_DICTIONARY);
    const auto event = value->GetDictionary();
    REQUIRE(event->GetString("type") == "tabs" && event->GetInt("active") == 1);
    REQUIRE(!event->GetBool("showBar") && !event->GetBool("audioViz"));
    const auto tabs = event->GetList("tabs");
    REQUIRE(tabs && tabs->GetSize() == 2);
    for (int i = 0; i < 2; ++i) {
      const auto tab = tabs->GetDictionary(i);
      REQUIRE(tab && tab->GetInt("id") == i + 1 && tab->GetBool("loading") == (i == 1));
      REQUIRE(tab->GetString("url") == "rooted://app/newtab.html");
      REQUIRE(tab->GetString("title") == (std::string(locale) == "ru-RU" ? "Новая вкладка" : "New tab"));
    }
  }

  REQUIRE(!Accept(model, kActivate).focus);
  REQUIRE(!Accept(model, R"({"cmd":"activateTab","id":2,"focus":false})").focus);
  REQUIRE(model.active() == 2);
  REQUIRE(Accept(model, R"({"focus":true, "id":2, "cmd":"activateTab"})").focus);
  const auto opened = Accept(model, kNew);
  REQUIRE(!opened.ready && opened.focus && opened.effects.create == 3 && model.active() == 3);
  const auto background = Accept(model, kClose);
  REQUIRE(!background.focus && background.effects.defer_close == std::vector<TabId>{1});
  Deny(model, kActivate);
  Deny(model, kClose);
  model.Closed(1);
  REQUIRE(model.active() == 3);
  const auto pending = Accept(model, R"({"cmd":"closeTab","id":3})");
  REQUIRE(pending.focus && pending.effects.defer_close.empty() && model.active() == 2);
  REQUIRE(model.Created(3).defer_close == std::vector<TabId>{3});
  REQUIRE(model.Created(3).defer_close.empty());
  model.Closed(3);
  model.Created(2);
  REQUIRE(model.active() == 2 && model.tabs().size() == 1);
  model.Shutdown();
  Deny(model, kReady);
  Deny(model, kNew);
  model.Closed(2);
  REQUIRE(model.drained());
}

void KeepAndRetry() {
  TabIds ids;
  TabModel model(ids);
  model.Created(model.Open().create);
  const auto before = TabsJson(model, "ru-RU");
  const auto first = Accept(model, kClose);
  REQUIRE(first.focus && first.effects.create == 2 && first.effects.defer_close.empty());
  Deny(model, kClose);
  model.Failed(2);
  REQUIRE(TabsJson(model, "ru-RU") == before);
  REQUIRE(Accept(model, kClose).effects.create == 3);
  REQUIRE(Accept(model, kNew).effects.create == 4);
  Deny(model, kClose);
  REQUIRE(model.Created(3).defer_close == std::vector<TabId>{1});
  model.Closed(1);
  REQUIRE(model.active() == 4 && model.tabs().front().id == 3);
  model.Created(4);
  REQUIRE(Accept(model, kNew).effects.create == 5);
  model.Failed(5);
  REQUIRE(model.active() == 4);
  REQUIRE(Accept(model, kNew).effects.create == 6);
  REQUIRE(!Accept(model, R"({"cmd":"activateTab","id":3})").focus);
  model.Failed(6);
  REQUIRE(model.active() == 3);
}

// A full host can still select and release views. Refuse a new tab or a
// last-tab replacement *before* reserving an ID; late creation can also fail.
void PhysicalLimit() {
  TabIds ids;
  TabModel model(ids);
  Deny(model, kNew, false);
  model.Created(model.Open().create);
  model.Created(model.Open().create);
  const auto ready = DispatchTab(model, kReady, false);
  REQUIRE(ready && ready->ready);
  Deny(model, kNew, false);
  REQUIRE(DispatchTab(model, kActivate, false) && model.active() == 1);
  const auto released = DispatchTab(model, R"({"cmd":"closeTab","id":2})", false);
  REQUIRE(released && !released->focus && released->effects.defer_close == std::vector<TabId>{2});
  for (int i = 0; i < 16; ++i) {
    Deny(model, kNew, false);
    Deny(model, kClose, false);
  }
  model.Closed(2);
  REQUIRE(Accept(model, kClose).effects.create == 3);
  model.Failed(3);
  REQUIRE(model.active() == 1 && model.tabs().size() == 1);
  REQUIRE(Accept(model, kClose).effects.create == 4);
  model.Closed(1);
  model.Failed(4);
  REQUIRE(!model.active() && model.tabs().empty());
  Deny(model, kNew, false);
  REQUIRE(Accept(model, kNew).effects.create == 5 && model.active() == 5);
}

void Limit() {
  TabIds ids;
  TabModel model(ids);
  for (std::size_t i = 0; i < kTabLimit; ++i)
    REQUIRE(Accept(model, kNew).effects.create == static_cast<TabId>(i + 1));
  REQUIRE(model.tabs().size() == 12);
  for (int i = 0; i < 32; ++i) Deny(model, kNew);
  REQUIRE(!Accept(model, kActivate).focus && model.active() == 1);
  REQUIRE(Accept(model, kClose).focus && model.active() == 2);
  REQUIRE(Accept(model, kNew).effects.create == 13);
  REQUIRE(model.Created(1).defer_close == std::vector<TabId>{1});
  model.Closed(1);
  REQUIRE(model.active() == 13 && model.tabs().size() == kTabLimit);
  Deny(model, kNew);
}

// Only the Node driver may inject view callbacks. Renderer requests are
// always prefixed with "query " and dispatched by the production adapter.
int Pipe(const std::string& locale) {
  if (locale != "en-US" && locale != "ru-RU") return 2;
  TabIds ids;
  TabModel model(ids);
  model.Created(model.Open().create);
  model.Created(model.Open(false).create);
  std::string line;
  while (std::getline(std::cin, line)) {
    TabReply reply;
    if (line.compare(0, 6, "query ") == 0) {
      const auto r = DispatchTab(model, line.substr(6));
      if (!r) {
        std::cout << "null" << std::endl;
        continue;
      }
      reply = *r;
    } else {
      std::istringstream input(line);
      std::string op;
      TabId id;
      if (!(input >> op >> id) || !input.eof()) return 3;
      if (op == "created") reply.effects = model.Created(id);
      else if (op == "closed") reply.effects = model.Closed(id);
      else if (op == "failed") model.Failed(id);
      else return 4;
    }
    std::cout << std::boolalpha << R"({"ready":)" << reply.ready << R"(,"focus":)" << reply.focus
              << R"(,"create":)" << reply.effects.create << R"(,"close":[)";
    bool first = true;
    for (const auto id : reply.effects.defer_close) {
      if (!first) std::cout << ',';
      first = false;
      std::cout << id;
    }
    std::cout << R"(],"event":)" << TabsJson(model, locale) << "}" << std::endl;
  }
  return std::cin.eof() ? 0 : 5;
}
}  // namespace

int main(int argc, char** argv) {
  const char* hash = cef_api_hash(CEF_API_VERSION, 0);
  REQUIRE(hash && std::string(hash) == CEF_API_HASH_PLATFORM);
  if (argc == 3 && std::string(argv[1]) == "--pipe") return Pipe(argv[2]);
  if (argc != 1) return 2;
  Contract();
  KeepAndRetry();
  Limit();
  PhysicalLimit();
  std::cout << "PASS " << checks << " tab protocol checks (CEF parser only; no window)\n";
}
