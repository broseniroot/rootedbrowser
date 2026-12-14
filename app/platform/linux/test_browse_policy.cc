// Use the actual CEF URL/JSON parsers and UI transport. No browser, display,
// profile, HTTP listener or external connection is created by this test.
#include "browse_policy.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "include/cef_api_hash.h"
#include "include/cef_parser.h"
#include "offline_view.h"

namespace {
using namespace rooted::linux_pilot;
using S = Surface;
int checks = 0;
void Expect(bool ok, int line) {
  ++checks;
  if (!ok) {
    std::cerr << "Browse contract failed at line " << line << '\n';
    std::exit(1);
  }
}
#define REQUIRE(v) Expect(static_cast<bool>(v), __LINE__)

Dict Parse(const std::string& message) {
  auto value = CefParseJSON(message, JSON_PARSER_RFC);
  REQUIRE(value && value->GetType() == VTYPE_DICTIONARY);
  return value->GetDictionary();
}
Dict Ask(BrowseSession& session, S surface, const std::string& message, bool mutation = false) {
  auto request = BrowseCommand(surface, message);
  REQUIRE(request);
  bool changed = false;
  auto answer = session.Query(request, changed);
  REQUIRE(answer && changed == mutation);
  return Parse(*answer);
}

void Routes() {
  REQUIRE(HttpURL("HTTPS://Example.test:443/a?q=42#frag") == "https://example.test/a?q=42#frag");
  REQUIRE(HttpURL("http://[::1]:8000") == "http://[::1]:8000/");
  REQUIRE(HttpURL("http://127.0.0.1:33211/a@x") == "http://127.0.0.1:33211/a@x");
  REQUIRE(BrowseTarget(" localhost:8000/path ", "ddg") == "http://localhost:8000/path");
  REQUIRE(BrowseTarget("example.test", "google") == "http://example.test/");
  REQUIRE(BrowseTarget("rooted://history", "ddg") == Document(S::History));
  REQUIRE(BrowseTarget("rooted://bookmarks", "ddg") == Document(S::Bookmarks));
  REQUIRE(BrowseTarget("кафе 123", "ddg") == "https://duckduckgo.com/?q=%D0%BA%D0%B0%D1%84%D0%B5%20123");
  REQUIRE(BrowseTarget("two words", "google") == "https://www.google.com/search?q=two%20words");
  REQUIRE(BrowseTarget("two words", "bing") == "https://www.bing.com/search?q=two%20words");
  REQUIRE(BrowseTarget("two words", "brave") == "https://search.brave.com/search?q=two%20words");
  REQUIRE(!BrowseTarget("two words", "not-an-engine"));
  for (const char* url : {"", " ", "file:///tmp/local", "rooted://app/index.html", "rooted://settings",
                          "chrome://settings", "about:blank", "data:text/plain,local",
                          "mailto:test@example.test", "http://name:pass@site.test", "https://@test/",
                          "https://", "https:///path", "http://[bad", "https://bad host/",
                          "http://host:80000/", "https://host:", "http://host\\test", "host\nother",
                          "javascript:void(0)", "/tmp/file", "? private text"}) {
    REQUIRE(!HttpURL(url));
    REQUIRE(!BrowseTarget(url, "ddg"));
  }
  REQUIRE(!HttpURL("https://site.test/" + std::string(8192, 'x')));
  REQUIRE(!BrowseTarget(std::string("bad\0input", 9), "ddg"));
}

void Isolation() {
  REQUIRE(!HasOfflineViewInfo(nullptr));
  REQUIRE(!HasOfflineViewInfo(CefDictionaryValue::Create()));
  REQUIRE(HasOfflineViewInfo(OfflineViewInfo()));
  for (const auto page : {S::Chrome, S::NewTab, S::Suggestions, S::History, S::Bookmarks}) {
    REQUIRE(LocalDocument(Document(page)) == page);
    REQUIRE(CanQuery(page, true, true, false, Document(page), 64));
    REQUIRE(!CanQuery(page, false, true, false, Document(page), 64));
    REQUIRE(!CanQuery(page, true, false, false, Document(page), 64));
    REQUIRE(!CanQuery(page, true, true, true, Document(page), 64));
    REQUIRE(!CanQuery(page, true, true, false, Document(page), kMaxQuery + 1));
    REQUIRE(!CanQuery(page, true, true, false, "https://example.test/", 64));
    REQUIRE(!CanQuery(S::Web, true, true, false, Document(page), 64));
    REQUIRE(!CanQuery(page, true, true, false, std::string(Document(page)) + "#x", 64));
    for (const char* cmd : {"openDownload", "omniboxRemote", "devtools", "aiToggle", "openFolder",
                            "sessionRestore", "setSetting", "newPrivateWindow", "unknown"})
      REQUIRE(!BrowseCommand(page, std::string("{\"cmd\":\"") + cmd + "\"}"));
  }
  REQUIRE(AssetMime(S::Chrome, "omnibox.js"));
  REQUIRE(AssetMime(S::Suggestions, "omnibox-popup.js"));
  REQUIRE(!AssetMime(S::NewTab, "app.js"));
  REQUIRE(!AssetMime(S::Suggestions, "omnibox.js"));
  REQUIRE(!AssetMime(S::Chrome, "index.html"));
  REQUIRE(!AssetMime(S::Chrome, "app.css?x=1"));
  for (const auto& file : BrowseFiles()) REQUIRE(!AssetMime(S::Web, file));
  REQUIRE(!BrowseCommand(S::Web, R"({"cmd":"ready"})"));
  REQUIRE(!BrowseCommand(S::NewTab, R"({"cmd":"newTab","url":""})"));
  REQUIRE(!BrowseCommand(S::Bookmarks, R"({"cmd":"historyClear"})"));
  REQUIRE(!BrowseCommand(S::Suggestions, R"({"cmd":"navigate","url":"https://example.test/"})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"back","cmd":"forward"})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"navigate","url":"https://x/","id":2})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"navigate","url":false})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"closeTab","id":0})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"setSetting","k":"locale","v":"ru-RU"})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"setSetting","k":"search","v":"other"})"));
  REQUIRE(BrowseCommand(S::Chrome, R"({"cmd":"newTab","url":"https://site.test/?q=:"})"));
  REQUIRE(BrowseCommand(S::Chrome, R"({"cmd":"activateTab","id":1,"focus":false})"));
  REQUIRE(BrowseCommand(S::Chrome, R"({"cmd":"omniboxPresent","model":1,"rows":[{"title":"a:b"}],"selected":0,"query":"x","online":false,"x":22.2,"width":123,"bottom":30})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"omniboxPresent","model":1,"rows":[],"selected":0,"query":"x","online":false,"x":2,"width":1,"bottom":3})"));
  REQUIRE(BrowseCommand(S::Suggestions, R"({"cmd":"omniboxChoose","model":2,"index":0,"newTab":true})"));
  REQUIRE(!BrowseCommand(S::Suggestions, R"({"cmd":"omniboxChoose","model":2,"index":-1,"newTab":true})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"omniboxChoose","model":2,"index":0,"newTab":true})"));
}

void Session(const std::string& lang) {
  BrowseSession session(lang);
  auto initial = Ask(session, S::NewTab, R"({"cmd":"newtabData"})");
  REQUIRE(initial->GetList("top")->GetSize() == 0);
  REQUIRE(!initial->GetDictionary("stats")->HasKey("trackers"));
  session.Visit("rooted://app/index.html", "hidden", 1);
  session.Visit("https://site.test/one", "Книга", 10);
  session.Visit("https://site.test/two", "Second", 11);
  session.Visit("https://site.test/one", "Книга 2", 12);
  auto matches = Ask(session, S::History, R"({"cmd":"historyList","q":"книг"})");
  auto hits = matches->GetList("v");
  REQUIRE(hits->GetSize() == 1 && hits->GetDictionary(0)->GetDouble("n") == 2);
  REQUIRE(hits->GetDictionary(0)->GetDouble("at") == 12);
  auto sites = Ask(session, S::NewTab, R"({"cmd":"newtabData"})");
  REQUIRE(sites->GetDictionary("stats")->GetInt("sites") == 2);
  REQUIRE(sites->GetList("top")->GetDictionary(0)->GetString("t") == "Книга 2");
  auto mark = Ask(session, S::Chrome, R"({"cmd":"bookmarkToggle","url":"https://site.test/two","title":"Second","fav":""})", true);
  REQUIRE(mark->GetBool("starred") && session.Starred("https://site.test/two"));
  REQUIRE(Ask(session, S::Bookmarks, R"({"cmd":"bookmarksList","q":"SECOND"})")->GetList("b")->GetSize() == 1);
  Ask(session, S::Chrome, R"({"cmd":"setSetting","k":"search","v":"brave"})", true);
  auto data = Ask(session, S::Chrome, R"({"cmd":"omniboxSources"})");
  REQUIRE(data->GetString("engine") == "brave" && !data->GetBool("online"));
  REQUIRE(data->GetList("history")->GetSize() == 2 && data->GetList("bookmarks")->GetSize() == 1);

  TabIds ids;
  TabModel model(ids);
  const auto first = model.Open().create;
  model.Created(first);
  const auto second = model.Open().create;
  model.Created(second);
  std::map<TabId, WebTab> tabs;
  auto& live = tabs[second];
  live.surface = S::Web;
  live.url = "https://site.test/two";
  live.title = "Title: \"quote\" / строка\nsecond line";
  live.back = true;
  const auto message = session.Snapshot(model, tabs);
  const auto event = Parse(message);
  REQUIRE(event->GetInt("active") == second);
  REQUIRE(event->GetList("tabs")->GetSize() == 2);
  const auto site = event->GetList("tabs")->GetDictionary(1);
  REQUIRE(site->GetString("title") == live.title && site->GetBool("star") && site->GetBool("canBack"));
  REQUIRE(event->GetList("tabs")->GetDictionary(0)->GetString("title") ==
          (lang == "ru-RU" ? "Новая вкладка" : "New tab"));
  auto transport = EventScript(message);
  REQUIRE(transport.find("site.test") == std::string::npos && transport.find("quote") == std::string::npos);
  const auto pos = transport.find("atob('") + 6;
  const auto decoded = CefBase64Decode(transport.substr(pos, transport.find('\'', pos) - pos));
  std::string bytes(message.size(), ' ');
  REQUIRE(decoded && decoded->GetData(bytes.data(), bytes.size(), 0) == bytes.size() && bytes == message);
  Ask(session, S::History, R"({"cmd":"historyRemove","url":"https://site.test/one"})", true);
  REQUIRE(Ask(session, S::History, R"({"cmd":"historyList","q":""})")->GetList("v")->GetSize() == 1);
  Ask(session, S::History, R"({"cmd":"historyClear"})", true);
  REQUIRE(Ask(session, S::NewTab, R"({"cmd":"newtabData"})")->GetList("top")->GetSize() == 0);
  REQUIRE(session.Starred("https://site.test/two"));
  Ask(session, S::Chrome, R"({"cmd":"bookmarkRemove","url":"https://site.test/two"})", true);
  REQUIRE(!session.Starred("https://site.test/two"));
  BrowseSession clean(lang);
  REQUIRE(clean.engine() == "ddg");
  REQUIRE(Ask(clean, S::Chrome, R"({"cmd":"omniboxSources"})")->GetList("history")->GetSize() == 0);
  for (int i = 0; i < 504; ++i)
    session.Visit("https://site.test/" + std::to_string(i), "Entry", i + 1);
  REQUIRE(Ask(session, S::History, R"({"cmd":"historyList","q":""})")->GetList("v")->GetSize() == 500);
  REQUIRE(Ask(session, S::NewTab, R"({"cmd":"newtabData"})")->GetList("top")->GetSize() == 8);
}
}  // namespace

int main(int argc, char** argv) {
  const char* hash = cef_api_hash(CEF_API_VERSION, 0);
  REQUIRE(hash && std::string(hash) == CEF_API_HASH_PLATFORM);
  if (argc == 4) {
    Files files;
    for (const auto& name : BrowseFiles()) {
      std::ifstream in(std::string(argv[1]) + "/" + name, std::ios::binary);
      files[name] = std::string(std::istreambuf_iterator<char>(in), {});
    }
    if (!PrepareBrowseFiles(files, argv[2]) || !files.count(argv[3])) return 2;
    std::cout << files.at(argv[3]);
    return 0;
  }
  Routes();
  Isolation();
  Session("en-US");
  Session("ru-RU");
  std::cout << "PASS " << checks << " browse checks (CEF parser, no window or network)\n";
}
