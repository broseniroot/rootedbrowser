// Use the actual CEF URL/JSON parsers and UI transport. No browser, display,
// real user profile, HTTP listener or external connection is used by this test.
#include "browse_policy.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "include/cef_api_hash.h"
#include "include/cef_parser.h"
#include "offline_view.h"
#include "profile_store.h"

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

std::string ProfileJson(const std::string& history, const std::string& bookmarks = "") {
  return R"({"schema":1,"locale":"ru-RU","search":"brave","showBar":false,"history":[)" +
      history + R"(],"bookmarks":[)" + bookmarks + "]}";
}

void ProfileFormat() {
  BrowseSession temporary("en-US");
  REQUIRE(!temporary.local_profile() && !temporary.EncodeProfile());
  REQUIRE(!Ask(temporary, S::Chrome, R"({"cmd":"settingsData"})")->GetBool("localProfile"));
  for (auto page : {S::Chrome, S::Suggestions, S::History, S::Bookmarks, S::NewTab, S::Web}) {
    REQUIRE(!BrowseCommand(page, R"({"cmd":"setSetting","k":"localProfile","v":true})"));
    REQUIRE(!BrowseCommand(page, R"({"cmd":"loadProfile"})"));
    REQUIRE(!BrowseCommand(page, R"({"cmd":"profileWrite"})"));
  }
  REQUIRE(Ask(temporary, S::History, R"({"cmd":"sidebarState"})")->GetInt("scroll") == 0);
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"sidebarState"})"));

  const std::string site = R"({"u":"https://site.test/a:b","t":"Книга: \"Один\"","at":253402300799,"n":4294967295})";
  const std::string star = R"({"u":"https://site.test/a:b","t":"Книга"})";
  const auto good = ProfileJson(site, star);
  BrowseSession stored("en-US");
  REQUIRE(stored.LoadProfile(good, false));
  REQUIRE(!stored.LoadProfile("", false));
  REQUIRE(stored.locale() == "ru-RU" && stored.engine() == "brave" && !stored.show_bar());
  REQUIRE(stored.local_profile() && stored.Starred("https://site.test/a:b"));
  REQUIRE(Ask(stored, S::Chrome, R"({"cmd":"settingsData"})")->GetBool("localProfile"));
  stored.Visit("https://site.test/a:b", "Заголовок", 1337);
  auto result = Ask(stored, S::History, R"({"cmd":"historyList","q":""})");
  auto entry = result->GetList("v")->GetDictionary(0);
  REQUIRE(entry->GetDouble("n") == 4294967295.0 && entry->GetDouble("at") == 1337);
  REQUIRE(entry->GetString("t") == "Заголовок");
  stored.ToggleBar();
  auto json = stored.EncodeProfile();
  REQUIRE(json && !json->empty());
  auto data = Parse(*json);
  REQUIRE(data->GetSize() == 6 && data->GetBool("showBar") && data->GetInt("schema") == 1);
  REQUIRE(data->GetList("history")->GetDictionary(0)->GetSize() == 4);
  REQUIRE(data->GetList("bookmarks")->GetDictionary(0)->GetSize() == 2);
  BrowseSession override_locale("en-US");
  REQUIRE(override_locale.LoadProfile(*json, true));
  REQUIRE(override_locale.locale() == "en-US" && override_locale.engine() == "brave");
  REQUIRE(override_locale.show_bar() && override_locale.Starred("https://site.test/a:b"));
  REQUIRE(Parse(*override_locale.EncodeProfile())->GetString("locale") == "en-US");

  const auto invalid = [&](const std::string& input) {
    BrowseSession previous("en-US");
    previous.Visit("https://existing.test/", "Old", 1);
    REQUIRE(!previous.LoadProfile(input, false));
    REQUIRE(previous.locale() == "en-US" && previous.engine() == "ddg" && previous.show_bar());
    REQUIRE(!previous.local_profile() && !previous.Starred("https://site.test/a:b"));
    REQUIRE(!previous.EncodeProfile());
    REQUIRE(Ask(previous, S::History, R"({"cmd":"historyList","q":"Old"})")->GetList("v")->GetSize() == 1);
  };
  for (const auto* raw : {" ", "{", "null", "[]", "{}", "false", "1", "{}", "{\"schema\":1}"})
    invalid(raw);
  invalid(good + " trailing");
  invalid(std::string(ProfileStore::kMaxBytes + 1, ' '));
  invalid(ProfileJson("null"));
  invalid(ProfileJson(site + "," + site));
  invalid(ProfileJson(site, star + "," + star));
  invalid(ProfileJson(site, site));
  invalid(ProfileJson(star));
  invalid(ProfileJson("", R"({"u":"https://site.test/","t":"unsafe\ncontrol"})"));
  invalid(ProfileJson("", R"({"u":"https://site.test/","t":"abc\u202Edef"})"));
  invalid(ProfileJson("", R"({"u":"https://site.test/","t":"abc\u0000def"})"));
  invalid(ProfileJson("", "{\"u\":\"https://site.test/\",\"t\":\"" + std::string(1025, 'a') + "\"}"));
  invalid(ProfileJson("", "{\"u\":\"https://site.test/\",\"t\":\"" + std::string(1, char(0xff)) + "\"}"));
  const auto replace = [&](const std::string& before, const std::string& after) {
    auto raw = good;
    const auto pos = raw.find(before);
    REQUIRE(pos != std::string::npos);
    raw.replace(pos, before.size(), after);
    invalid(raw);
  };
  replace("\"schema\":1", "\"schema\":2");
  replace("\"schema\":1", "\"schema\":1,\"schema\":1");
  replace("\"schema\":1", "\"schema\":1,\"other\":[]");
  replace("\"schema\":1", "\"schema\":1.0");
  replace("\"schema\":1", "\"schema\":\"1\"");
  replace("ru-RU", "other");
  replace("brave", "unknown");
  replace("false", "0");
  replace("\"u\":", "\"u\":\"https://sample.test/\",\"u\":");
  replace("\"t\":", "\"other\":1,\"t\":");
  replace("253402300799", "253402300800");
  replace("253402300799", "-1");
  replace("253402300799", "1.25");
  replace("4294967295", "4294967296");
  replace("4294967295", "0");
  replace("4294967295", "false");
  replace("4294967295", "\"5\"");
  for (const char* url : {"rooted://app/index.html", "file:///tmp/local", "data:text/plain,a",
                          "https://id:pw@site.test/", "https://s.test", "https://UPPER.test/",
                          "https://example.test:443/path", "no-url"})
    replace("https://site.test/a:b", url);

  BrowseSession many("ru-RU");
  REQUIRE(many.LoadProfile("", false));
  std::string too_many_history, too_many_bookmarks;
  for (int i = 0; i < 501; ++i) {
    const std::string url = "https://site.test/" + std::to_string(i);
    const std::string basic = "{\"u\":\"" + url + "\",\"t\":\"Page\"";
    too_many_history += (i ? "," : "") + basic + ",\"at\":42,\"n\":1}";
    many.Visit(url, "Page", 42);
    if (i <= 200) {
      too_many_bookmarks += (i ? "," : "") + basic + "}";
      bool changed = false;
      const auto command = BrowseCommand(S::Chrome, "{\"cmd\":\"bookmarkToggle\",\"url\":\"" +
                                         url + "\",\"title\":\"Page\"}");
      REQUIRE(command);
      const auto response = many.Query(command, changed);
      REQUIRE(response.has_value() == (i < 200) && changed == (i < 200));
    }
  }
  invalid(ProfileJson(too_many_history));
  invalid(ProfileJson("", too_many_bookmarks));
  BrowseSession full("en-US");
  auto encoded = many.EncodeProfile();
  REQUIRE(encoded && full.LoadProfile(*encoded, false));
  REQUIRE(full.EncodeProfile() == encoded);
  auto entries = Ask(full, S::Chrome, R"({"cmd":"omniboxSources"})");
  REQUIRE(entries->GetList("history")->GetSize() == 500);
  REQUIRE(entries->GetList("bookmarks")->GetSize() == 200);
  REQUIRE(entries->GetList("history")->GetDictionary(0)->GetString("u") == "https://site.test/500");
  REQUIRE(entries->GetList("bookmarks")->GetDictionary(0)->GetString("u") == "https://site.test/199");
  REQUIRE(SafeTitle("Hello\n\tworld") == "Helloworld");
  REQUIRE(SafeTitle("Привет\u202e мир") == "Привет мир");
  REQUIRE(SafeTitle(std::string(1025, 'a')).empty());
}

// No path is taken from a real user's profile or from argv. Exercise the same
// storage/schema handoff that main uses, closing the store between launches.
void ProfileRoundTrip() {
  char base[] = "/tmp/rooted-browse-profile-XXXXXX";
  REQUIRE(mkdtemp(base));
  REQUIRE(setenv("HOME", base, 1) == 0);
  REQUIRE(setenv("XDG_STATE_HOME", (std::string(base) + "/state").c_str(), 1) == 0);
  std::string error, raw;
  {
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(raw, error) && raw.empty());
    BrowseSession first("ru-RU");
    REQUIRE(first.LoadProfile(raw, true));
    first.Visit("https://example.test/book?q=123#top", "Книга", 100);
    first.Visit("https://id:pw@example.test/", "Not saved", 101);
    first.ToggleBar();
    Ask(first, S::Chrome, R"({"cmd":"setSetting","k":"search","v":"bing"})", true);
    Ask(first, S::Chrome, R"({"cmd":"bookmarkToggle","url":"https://example.test/book?q=123#top","title":"Книга"})", true);
    auto encoded = first.EncodeProfile();
    REQUIRE(encoded && store->Write(*encoded, error));
  }
  {
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(raw, error));
    REQUIRE(raw.find("Not saved") == std::string::npos);
    BrowseSession reopened("en-US");
    REQUIRE(reopened.LoadProfile(raw, false));
    REQUIRE(reopened.engine() == "bing" && reopened.locale() == "ru-RU" && !reopened.show_bar());
    REQUIRE(reopened.Starred("https://example.test/book?q=123#top"));
    REQUIRE(Ask(reopened, S::History, R"({"cmd":"historyList","q":"книга"})")->GetList("v")->GetSize() == 1);
    Ask(reopened, S::Bookmarks, R"({"cmd":"bookmarkRemove","url":"https://example.test/book?q=123#top"})", true);
    Ask(reopened, S::History, R"({"cmd":"historyClear"})", true);
    auto encoded = reopened.EncodeProfile();
    REQUIRE(encoded && store->Write(*encoded, error));
  }
  {
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(raw, error));
    BrowseSession clean("en-US");
    REQUIRE(clean.LoadProfile(raw, true));
    REQUIRE(clean.locale() == "en-US" && clean.engine() == "bing");
    REQUIRE(raw.find("example.test") == std::string::npos);
    REQUIRE(store->Write(R"({"schema":2})", error));
  }
  {
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(raw, error));
    BrowseSession invalid("en-US");
    REQUIRE(!invalid.LoadProfile(raw, false) && !invalid.EncodeProfile());
    REQUIRE(store->Read(raw, error) && raw == R"({"schema":2})");
  }
  std::error_code ec;
  std::filesystem::remove_all(base, ec);
  REQUIRE(!ec);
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
  ProfileFormat();
  ProfileRoundTrip();
  std::cout << "PASS " << checks << " browse checks (CEF parser, no window or network)\n";
}
