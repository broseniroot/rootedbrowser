// Use the actual CEF URL/JSON parsers and UI transport. No browser, display,
// real user profile, HTTP listener or external connection is used by this test.
#include "browse_policy.h"
#include "bookmark_html.h"
#include "bookmark_picker.h"
#include "browse_profile.h"
#include "browse_downloads.h"
#include "browse_close.h"
#include "browse_error.h"
#include "browse_tab_menu.h"

#include <sys/inotify.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>

#include "include/cef_api_hash.h"
#include "include/cef_parser.h"
#include "include/cef_request.h"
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

void ChatContract() {
  const auto role = S::Chat;
  const std::string url = Document(role);
  const auto submit = R"({"cmd":"chatSubmit","id":1,"text":"Привет\n🙂 <b>example</b>"})";
  const auto stop = R"({"cmd":"chatStop","id":1})";
  const auto close = R"({"cmd":"chatClose"})";
  const auto toggle = R"({"cmd":"aiToggle"})";
  REQUIRE(url == "rooted://app/ai.html" && LocalDocument(url) == role);
  REQUIRE(std::string(Document(role, true)).empty() && !BrowseTarget(url, "ddg"));
  REQUIRE(!BrowseTarget("rooted://ai", "ddg") && !BrowseTarget(url + "#test", "ddg"));
  REQUIRE(!MenuShortcut(Parse(toggle)));
  for (unsigned mask = 0; mask != 512; ++mask) {
    // Owner + current + explicit mode, no persistent query, URL suffix,
    // private/profile session, missing or oversized input.
    const size_t size = (mask & 128) ? 0 : ((mask & 256) ? kMaxQuery + 1 : 32);
    REQUIRE(CanQuery(role, mask & 1, mask & 2, mask & 8, (mask & 16) ? url + "?" : url,
                     size, mask & 32, mask & 64, mask & 4) == (mask == 7));
  }
  const auto& base = BrowseFiles();
  for (const auto& name : ChatFiles()) {
    REQUIRE(std::find(base.begin(), base.end(), name) == base.end());
    REQUIRE(!!AssetMime(role, name) == (name != "ai.html"));
  }
  for (const auto& name : base)
    REQUIRE(!!AssetMime(role, name) == (name == "app.css" || name == "inter-rooted.woff2"));
  for (const auto page : {S::Web, S::Chrome, S::NewTab, S::History, S::Bookmarks, S::Suggestions,
                          S::Downloads, S::DownloadCard, S::MainMenu, S::Settings, S::Design,
                          S::Welcome, S::PageError, S::CloseConfirm, S::Session, S::Import, role}) {
    for (const auto& name : ChatFiles())
      if (page != role) REQUIRE(!AssetMime(page, name));
    for (unsigned mask = 0; mask != 4; ++mask) {
      for (const auto cmd : {submit, stop, close})
        REQUIRE(!!BrowseCommand(page, cmd, mask & 1, mask & 2) == (page == role && mask == 2));
      REQUIRE(!!BrowseCommand(page, toggle, mask & 1, mask & 2) == (page == S::Chrome && mask == 2));
      REQUIRE(!BrowseCommand(page, R"({"cmd":"aiToggle","anchor":{}})", mask & 1, mask & 2));
      for (const auto command : {"chatApprove", "chatSending", "chatDispatch", "openAI",
                                 "chatReviewed", "chatAuth", "chatConfigure"}) {
        const auto body = "{\"cmd\":\"" + std::string(command) + "\",\"id\":1}";
        REQUIRE(!BrowseCommand(page, body, mask & 1, mask & 2));
      }
      for (const auto key : {"model", "key", "apiKey", "authorization", "secret", "recipient",
                             "approve", "reviewed", "manual", "context", "previous_response_id",
                             "input", "destination", "stream", "endpoint", "mode", "headers",
                             "store", "messages", "attachments", "tools", "history", "tab"}) {
        const auto body = std::string(R"({"cmd":"chatSubmit","id":1,"text":"hi",")") +
                          key + "\":\"x\"}";
        REQUIRE(!BrowseCommand(page, body, mask & 1, mask & 2));
      }
      REQUIRE(!BrowseCommand(page, R"({"cmd":"navigate","url":"rooted://app/ai.html"})", mask & 1, mask & 2));
    }
    REQUIRE(!BrowseCommand(role, R"({"cmd":"navigate","url":"https://example.test/"})", false, true));
    REQUIRE(!CanQuery(role, true, true, false, Document(page, true), 1024, true, false, true));
    if (page != role) REQUIRE(!CanQuery(page, true, true, false, url, 1024, false, true, true));
  }
  for (const auto denied : {
         R"({"cmd":"chatSubmit","id":1,"text":""})", R"({"cmd":"chatSubmit","id":1,"text":"\n \t"})",
         R"({"cmd":"chatSubmit","id":0,"text":"x"})", R"({"cmd":"chatSubmit","id":-1,"text":"x"})",
         R"({"cmd":"chatSubmit","id":1.0,"text":"x"})", R"({"cmd":"chatSubmit","id":true,"text":"x"})",
         R"({"cmd":"chatSubmit","id":1,"text":"a\u0000b"})", R"({"cmd":"chatSubmit","id":1,"text":[]})",
         R"({"cmd":"chatSubmit","id":1,"text":"x","text":"y"})",
         R"({"cmd":"chatSubmit","id":1,"text":"x","t\u0065xt":"y"})",
         R"({"cmd":"chatSubmit","id":1,"text":"x","messages":[]})",
         R"({"cmd":"chatSubmit","id":1,"text":"x","page":1})",
         R"({"cmd":"chatSubmit","id":1,"text":"x","history":[]})",
         R"({"cmd":"chatSubmit","id":1,"text":"x","files":[]})",
         R"({"cmd":"chatSubmit","id":1,"text":"x","provider":"x"})",
         R"({"cmd":"chatSubmit","id":1,"text":"x","tools":[]})",
         R"({"cmd":"chatClose","id":1})", R"({"cmd":"chatStop"})", R"({"cmd":"chatStop","id":0})",
         R"({"cmd":"chatStop","id":1,"text":"x"})", R"({"cmd":"chatStop","cmd":"chatClose"})"})
    REQUIRE(!BrowseCommand(role, denied, false, true));
  for (const auto cmd : {"ready", "designGet", "settingsData", "aiToggle", "newTab", "newWindow",
                         "newPrivateWindow", "historyList", "bookmarksList", "downloadsList", "download",
                         "importBookmarksHtml", "bookmarksClearPreview", "omniboxSources", "chatHistory",
                         "welcomeStatus", "sessionInfo", "chatSend", "chatReady", "reload", "back",
                         "chatClose ", "stop", "historyClear", "aiUnread"})
    REQUIRE(!BrowseCommand(role, "{\"cmd\":\"" + std::string(cmd) + "\"}", false, true));
  for (size_t length : {15999u, 16000u, 16001u, 64000u}) {
    const auto json = std::string(R"({"cmd":"chatSubmit","id":1,"text":")") +
                      std::string(length, 'x') + "\"}";
    REQUIRE(!!BrowseCommand(role, json, false, true) == (length <= 16000));
  }
  BrowseSession normal("en-US");
  REQUIRE(!normal.MayNotify(normal, role, LibraryChange::History));
  REQUIRE(!normal.MayNotify(normal, role, LibraryChange::Bookmarks));
  bool changed = false;
  for (const auto cmd : {submit, stop, close, toggle})
    REQUIRE(!normal.Query(Parse(cmd), changed) && !changed);
  std::cout << "PASS opt-in chat: no credentials or send authorization via renderer IPC\n";
}

void LiveLibrary() {
  BrowseSession ordinary("en-US"), separate("en-US");
  auto privacy = ordinary.NewPrivateSession(), other_private = privacy->NewPrivateSession();
  auto event = Parse(kLibraryChanged);
  REQUIRE(event->GetSize() == 1 && event->GetString("type") == "libraryChanged");
  const auto add = R"({"cmd":"bookmarkAdd","url":"https://example.test/visit"})";
  const auto remove = R"({"cmd":"bookmarkRemove","url":"https://example.test/visit"})";
  const auto toggle = R"({"cmd":"bookmarkToggle","url":"https://example.test/visit","title":"Title"})";
  const auto list = R"({"cmd":"bookmarksList","q":""})";
  for (const auto page : {S::Web, S::Chrome, S::NewTab, S::History, S::Bookmarks, S::Suggestions,
                          S::Downloads, S::DownloadCard, S::MainMenu, S::Settings, S::Design}) {
    for (const auto change : {LibraryChange::History, LibraryChange::Bookmarks}) {
      const bool recipient = page == S::NewTab || page == S::Chrome || page == S::History ||
                             (page == S::Bookmarks && change == LibraryChange::Bookmarks);
      REQUIRE(ordinary.MayNotify(ordinary, page, change) == recipient);
      REQUIRE(privacy->MayNotify(*privacy, page, change) == recipient);
      REQUIRE(!ordinary.MayNotify(separate, page, change));
      REQUIRE(!ordinary.MayNotify(*privacy, page, change));
      REQUIRE(!privacy->MayNotify(ordinary, page, change));
      REQUIRE(!privacy->MayNotify(*other_private, page, change));
    }
    REQUIRE(!BrowseCommand(page, kLibraryChanged));
    REQUIRE(!BrowseCommand(page, R"({"cmd":"libraryChanged"})"));
    REQUIRE(!!BrowseCommand(page, add) == (page == S::History));
    REQUIRE(!!BrowseCommand(page, toggle) == (page == S::Chrome));
    REQUIRE(!!BrowseCommand(page, remove) ==
            (page == S::Chrome || page == S::History || page == S::Bookmarks));
  }
  REQUIRE(!BrowseCommand(S::History, R"({"cmd":"bookmarkAdd","url":"https://example.test/visit","title":"Other"})"));
  REQUIRE(!ordinary.Visit("rooted://history", "Internal", 50));
  REQUIRE(!ordinary.Visit("https://example.test/visit", "Expired", -1));
  REQUIRE(!Ask(ordinary, S::History, add)->GetBool("starred"));
  REQUIRE(ordinary.Visit("https://example.test/visit", "A real visit", 50));
  REQUIRE(Ask(ordinary, S::History, add, true)->GetBool("starred"));
  REQUIRE(Ask(ordinary, S::History, add)->GetBool("starred"));  // duplicate add
  const auto rows = Ask(ordinary, S::Bookmarks, list);
  const auto bookmarks = rows->GetList("b");
  REQUIRE(bookmarks->GetSize() == 1 && bookmarks->GetDictionary(0)->GetString("t") == "A real visit");
  REQUIRE(!Ask(*privacy, S::History, add)->GetBool("starred"));
  REQUIRE(Ask(*privacy, S::Bookmarks, list)->GetList("b")->GetSize() == 0);
  REQUIRE(Ask(ordinary, S::Chrome, toggle, true)->GetBool("removed"));
  REQUIRE(!Ask(ordinary, S::Bookmarks, remove)->GetBool("removed"));
  REQUIRE(!Ask(ordinary, S::History, remove)->GetBool("starred"));
  REQUIRE(Ask(ordinary, S::Bookmarks, list)->GetList("b")->GetSize() == 0);
  Ask(ordinary, S::History, R"({"cmd":"historyClear"})", true);
  REQUIRE(!Ask(ordinary, S::History, add)->GetBool("starred"));  // late star after Clear
  const auto sources = Ask(ordinary, S::Chrome, R"({"cmd":"omniboxSources"})");
  REQUIRE(!sources->GetList("history")->GetSize() && !sources->GetList("bookmarks")->GetSize());
  const auto start = Ask(ordinary, S::NewTab, R"({"cmd":"newtabData"})");
  const auto stats = start->GetDictionary("stats");
  REQUIRE(!stats->GetInt("sites") && !stats->GetInt("bookmarks"));
}

void ApplicationMenu() {
  using K = BrowseKey;
  const auto page = S::MainMenu;
  REQUIRE(LocalDocument(Document(page)) == page);
  REQUIRE(!BrowseTarget(Document(page), "ddg") && !BrowseTarget("rooted://menu", "ddg"));
  REQUIRE(CanQuery(page, true, true, false, Document(page), 100));
  REQUIRE(CanQuery(page, true, true, false, Document(page), 100, true));
  REQUIRE(!CanQuery(page, false, true, false, Document(page), 100));
  REQUIRE(!CanQuery(page, true, false, false, Document(page), 100));
  REQUIRE(!CanQuery(page, true, true, true, Document(page), 100));
  REQUIRE(!CanQuery(page, true, true, false, Document(S::Chrome), 100));
  REQUIRE(!CanQuery(page, true, true, false, std::string(Document(page)) + "#x", 100));
  for (const auto& file : BrowseFiles()) {
    const bool allowed = file == "browse.js" || file == "browse.css" || file == "inter-rooted.woff2";
    REQUIRE(!!AssetMime(page, file) == allowed);
  }
  const std::pair<const char*, K> items[] = {
      {R"({"cmd":"newTab","url":""})", K::NewTab},
      {R"({"cmd":"newWindow"})", K::NewWindow},
      {R"({"cmd":"newPrivateWindow"})", K::NewPrivateWindow},
      {R"({"cmd":"navigate","url":"rooted://history"})", K::History},
      {R"({"cmd":"navigate","url":"rooted://bookmarks"})", K::Bookmarks},
      {R"({"cmd":"navigate","url":"rooted://downloads"})", K::Downloads},
      {R"({"cmd":"navigate","url":"rooted://design"})", K::Design},
      {R"({"cmd":"navigate","url":"rooted://settings"})", K::Settings}};
  for (const auto& [raw, action] : items) {
    const auto d = BrowseCommand(page, raw);
    REQUIRE(d && MenuShortcut(d) == action);
    REQUIRE(!BrowseCommand(S::Web, raw));
  }
  for (const auto raw : {R"({"cmd":"menuClose"})", R"({"cmd":"popupReady","page":"menu"})",
                         R"({"cmd":"settingsData"})", R"({"cmd":"designGet"})"}) {
    const auto d = BrowseCommand(page, raw);
    REQUIRE(d && !MenuShortcut(d));
  }
  const auto toggle = R"({"cmd":"menuToggle","anchor":{"x":318,"y":0,"w":46,"h":34}})";
  for (const auto surface : {S::Web, S::Chrome, S::NewTab, S::Downloads, S::DownloadCard,
                             S::History, S::Bookmarks, S::Suggestions, S::Settings, S::Design, page}) {
    REQUIRE(!!BrowseCommand(surface, toggle) == (surface == S::Chrome));
    REQUIRE(!!BrowseCommand(surface, R"({"cmd":"popupReady","page":"menu"})") == (surface == page));
    REQUIRE(!!BrowseCommand(surface, R"({"cmd":"menuClose"})") ==
            (surface == page || surface == S::Chrome));
  }
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"menuToggle","anchor":{"x":1}})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"menuToggle","anchor":{"x":1,"x":2,"y":3,"w":1,"h":2}})"));
  for (const auto raw : {R"({"cmd":"ready"})", R"({"cmd":"popupReady","page":"downloadsPopup"})",
                         R"({"cmd":"newTab","url":"https://site.test/"})",
                         R"({"cmd":"newWindow","url":""})", R"({"cmd":"newPrivateWindow","id":1})",
                         R"({"cmd":"newTab","url":"","url":"https://site.test/"})",
                         R"({"cmd":"navigate","url":"https://site.test/"})",
                         R"({"cmd":"navigate","url":"rooted://app/index.html"})",
                         R"({"cmd":"navigate","url":"rooted://history#jump"})",
                         R"({"cmd":"navigate","url":"rooted://bookmarks","id":3})",
                         R"({"cmd":"navigate","url":"rooted://settings#section"})",
                         R"({"cmd":"navigate","url":"rooted://automation"})",
                         R"({"cmd":"navigate","url":"rooted://passwords"})",
                         R"({"cmd":"menuToggle"})", R"({"cmd":"omniboxSources"})",
                         R"({"cmd":"historyClear"})", R"({"cmd":"historyList","q":""})",
                         R"({"cmd":"bookmarksList","q":""})", R"({"cmd":"downloadsList"})",
                         R"({"cmd":"setSetting","k":"search","v":"brave"})",
                         R"({"cmd":"closeTab","id":1})", R"({"cmd":"reload"})"})
    REQUIRE(!BrowseCommand(page, raw));
}

void TabMenus() {
  using Action = TabAction;
  using Order = std::vector<TabId>;
  const auto target = R"({"cmd":"tabContextTarget","id":2})";
  const auto reorder = R"({"cmd":"reorderTabs","order":[3,1,2]})";
  for (const auto page : {S::Chrome, S::NewTab, S::Suggestions, S::History, S::Bookmarks,
                          S::Web, S::Downloads, S::DownloadCard, S::MainMenu, S::Settings, S::Design}) {
    for (const auto raw : {target, reorder, R"({"cmd":"tabContextTarget","id":0})",
                           R"({"cmd":"reorderTabs","order":[1,2,3,4,5,6,7,8,9,10,11,12]})"})
      REQUIRE(!!BrowseCommand(page, raw) == (page == S::Chrome));
    for (const auto raw : {R"({"cmd":"moveTabOut","id":2,"x":1,"y":1})",
                           R"({"cmd":"beginTabDrag","id":2})", R"({"cmd":"cancelTabDrag"})",
                           R"({"cmd":"tabContextTarget","id":2,"command":26604})",
                           R"({"cmd":"tabContextTarget","id":-2})",
                           R"({"cmd":"tabContextTarget","id":1,"id":2})",
                           R"({"cmd":"tabContextTarget","id":true})",
                           R"({"cmd":"tabContextTarget","id":"2"})",
                           R"({"cmd":"closeOthers","id":2})", R"({"cmd":"tabMenu","id":1})",
                           R"({"cmd":"reorderTabs","order":[1,2,3,4,5,6,7,8,9,10,11,12,13]})",
                           R"({"cmd":"reorderTabs","order":[1,1]})",
                           R"({"cmd":"reorderTabs","order":[null]})",
                           R"({"cmd":"reorderTabs","order":"123"})",
                           R"({"cmd":"reorderTabs","order":[1,2],"order":[2,1]})",
                           R"({"cmd":"reorderTabs","order":[1,2],"id":2})",
                           R"({"cmd":"reorderTabs","order":[false]})",
                           R"({"cmd":"reorderTabs","order":[1.5]})",
                           R"({"cmd":"reorderTabs","order":["2"]})",
                           R"({"cmd":"reorderTabs","order":[]})",
                           R"({"cmd":"reorderTabs","order":[0,2]})",
                           R"({"cmd":"reorderTabs","order":[-1,3]})"})
      REQUIRE(!BrowseCommand(page, raw));
  }
  TabIds ids;
  TabModel model(ids), other(ids);
  const auto a = model.Open().create, b = model.Open().create, c = model.Open().create;
  const auto foreign = other.Open().create;
  REQUIRE(!DispatchTab(model, target, true) && !DispatchTab(model, reorder, true));
  StripContext menu;
  using namespace std::chrono_literals;
  const auto t = StripContext::Clock::now();
  REQUIRE(!menu.Point(model, b, t));  // no uncreated targets
  for (auto id : {a, b, c}) model.Created(id);
  other.Created(foreign);
  REQUIRE(!menu.Point(model, foreign, t) && !menu.Begin(model, t));
  REQUIRE(menu.Point(model, b, t) && menu.Point(model, 0, t) && !menu.Begin(model, t));
  REQUIRE(menu.Point(model, b, t) && !menu.Begin(model, t + 5s));
  REQUIRE(menu.Point(model, b, t) && !menu.Begin(model, t - 1ms));
  REQUIRE(menu.Point(model, b, t) && !menu.Take(model));
  REQUIRE(menu.Point(model, b, t) && menu.Begin(model, t + 4999ms) == b);
  menu.Reset();
  REQUIRE(!menu.Take(model));
  REQUIRE(menu.Point(model, b, t) && menu.Begin(model, t) == b);
  REQUIRE(!menu.Begin(model, t) && !menu.Take(model));
  REQUIRE(menu.Point(model, b, t) && menu.Begin(model, t) == b);
  REQUIRE(model.Reorder({c, a, b}) && !menu.Take(model));
  REQUIRE(menu.Point(model, a, t) && menu.Begin(model, t) == a);
  REQUIRE(model.Activate(b));  // right-click did not mutate selection
  auto selection = menu.Take(model);
  REQUIRE(selection && selection->target == a && selection->Matches(model));
  REQUIRE(!menu.Take(model));  // not replayable
  REQUIRE(selection->ToClose(Action::Close) == Order{a});
  REQUIRE(selection->ToClose(Action::CloseRight) == Order{b});
  REQUIRE(selection->ToClose(Action::CloseOthers) == (Order{c, b}));
  REQUIRE(selection->ToClose(Action::Duplicate).empty());
  REQUIRE(model.Reorder({b, c, a}) && !selection->Matches(model));
  REQUIRE(menu.Point(model, a, t) && menu.Begin(model, t) == a);
  const auto d = model.OpenAfter(a).create;
  REQUIRE(d && !menu.Take(model));
  model.Failed(d);
  REQUIRE(menu.Point(model, a, t));
  model.Close(a);
  REQUIRE(!menu.Begin(model, t) && !menu.Point(model, a, t));
  REQUIRE(menu.Point(model, c, t) && menu.Begin(model, t) == c);
  model.Shutdown();
  REQUIRE(!menu.Take(model) && !menu.Point(model, c, t));
  REQUIRE(menu.Point(other, foreign, t) && menu.Begin(other, t) == foreign);
  const auto replacement = other.Close(foreign, LastTab::Keep).create;
  REQUIRE(replacement && !menu.Take(other) && !menu.Point(other, foreign, t));
  other.Failed(replacement);
  REQUIRE(menu.Point(other, foreign, t));

  for (const bool ru : {true, false}) {
    const auto items = TabOptions({true, true, true, true, true, true, true}, ru);
    REQUIRE(items.size() == 8);
    for (const auto& item : items) REQUIRE(item.enabled && item.label && item.label[0]);
    REQUIRE(items[3].action == Action::Mute && std::string(items[3].label) ==
            (ru ? "Включить звук на вкладке" : "Unmute tab"));
    const auto alone = TabOptions({false, false, true, true, false, false, false}, ru);
    for (const auto& item : alone)
      REQUIRE(item.enabled == (item.action == Action::NewRight || item.action == Action::Reload ||
                               item.action == Action::Duplicate || item.action == Action::Close));
    const auto full = TabOptions({true, false, true, false, true, false, true}, ru);
    for (const auto& item : full)
      REQUIRE(item.enabled == (item.action == Action::Reload || item.action == Action::Mute ||
                               item.action == Action::Close || item.action == Action::CloseOthers));
    const auto no_replacement = TabOptions({false, false, false, true, false, false, true, false}, ru);
    for (const auto& item : no_replacement)
      REQUIRE(item.enabled == (item.action == Action::Reload || item.action == Action::Close));
    const auto busy = TabOptions({false, false, false, true, false, false, true}, ru);
    for (const auto& item : busy) REQUIRE(item.enabled == (item.action == Action::Reload));
  }
}

void SearchConfirmation() {
  BrowseSession regular("en-US");
  REQUIRE(regular.LoadProfile("", false));
  const auto isolated = regular.NewPrivateSession();
  Ask(regular, S::Settings, R"({"cmd":"setSetting","k":"search","v":"bing"})", true);
  constexpr auto literal = "https://fixture.test/?q=already-a-url";
  for (const auto* cmd : {"navigate", "newTab"}) {
    const auto command = std::string("{\"cmd\":\"") + cmd + "\",\"url\":\"";
    for (const auto* name : {"ddg", "google", "bing", "brave"}) {
      const auto url = BrowseTarget("two words", name);
      REQUIRE(url);
      const auto message = command + *url + "\",\"engine\":\"" + name + "\"}";
      for (const auto page : {S::Chrome, S::Web, S::Settings, S::Suggestions, S::NewTab,
                              S::MainMenu, S::Bookmarks, S::Downloads, S::DownloadCard, S::History})
        REQUIRE(!!BrowseCommand(page, message) == (page == S::Chrome));
      for (const auto* current : {"ddg", "google", "bing", "brave"}) {
        const bool valid = std::string(name) == current;
        REQUIRE(!!BrowseTarget(*url, current, name) == valid);
        REQUIRE(!!BrowseTarget(*url, current, current) == valid);
        REQUIRE(BrowseTarget(literal, current) == literal && !BrowseTarget(literal, current, name));
      }
      REQUIRE(!!BrowseTarget(*url, regular.engine(), name) == (std::string(name) == "bing"));
      REQUIRE(!!BrowseTarget(*url, isolated->engine(), name) == (std::string(name) == "ddg"));
    }
    for (auto invalid : {"\"\"", "\"other\"", "true", "null", "\"bing\",\"extra\":1"})
      REQUIRE(!BrowseCommand(S::Chrome, command + literal + "\",\"engine\":" + invalid + "}"));
    REQUIRE(!BrowseCommand(S::Chrome, command + "\",\"engine\":\"ddg\"}"));
    REQUIRE(BrowseCommand(S::Chrome, command + literal + "\"}"));
  }
  REQUIRE(!BrowseTarget("https://www.bing.com/search?q=", "bing", "bing"));
  REQUIRE(!BrowseTarget("https://fixture.test/?q=text", "other", "other"));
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
  for (const char* url : {"", " ", "file:///tmp/local", "rooted://app/index.html", "rooted://passwords",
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

void ClearContract() {
  for (auto page : {S::Web,S::Chrome,S::NewTab,S::History,S::Bookmarks,S::Suggestions,S::Downloads,
       S::DownloadCard,S::MainMenu,S::Settings,S::Design,S::PageError,S::CloseConfirm,S::Welcome,
       S::Session,S::Import}) {
    for (bool local : {false,true}) {
      for (auto message : {R"({"cmd":"bookmarksClearPreview"})",R"({"cmd":"bookmarksClearShown","ticket":8})",
                           R"({"cmd":"bookmarksClearCancel","ticket":8})",R"({"cmd":"bookmarksClearConfirm","ticket":8})"})
        REQUIRE(!!BrowseCommand(page,message,local) == (page == S::Settings));
      REQUIRE(!!BrowseCommand(page,R"({"cmd":"historyClear"})",local) == (page == S::History));
      REQUIRE(!BrowseCommand(page,R"({"cmd":"bookmarksClear"})",local));
    }
  }
  for (const auto* msg : {R"({"cmd":"bookmarksClearPreview","ticket":1})",
       R"({"cmd":"bookmarksClearConfirm"})",R"({"cmd":"bookmarksClearConfirm","ticket":0})",
       R"({"cmd":"bookmarksClearConfirm","ticket":1.0})",R"({"cmd":"bookmarksClearConfirm","ticket":"1"})",
       R"({"cmd":"bookmarksClearConfirm","ticket":1,"ticket":1})",
       R"({"cmd":"bookmarksClearConfirm","ticket":1,"url":"https://test.example/"})",
       R"({"cmd":"bookmarksClearShown","ticket":1,"count":1})",R"({"cmd":"bookmarksClearCancel","ticket":false})",
       R"({"cmd":"bookmarksList","q":""})",R"({"cmd":"bookmarkRemove","url":"https://example.test/"})"})
    REQUIRE(!BrowseCommand(S::Settings,msg,true));
  REQUIRE(BrowseCommand(S::Settings,R"({"cmd":"navigate","url":"rooted://history"})"));
  REQUIRE(!BrowseCommand(S::Settings, std::string(110,' ') + R"({"cmd":"bookmarksClearPreview"})"));
}

void ClearSnapshot() {
  using namespace std::chrono_literals;
  const auto now = ClearTime{} + 1h;
  const LocalSource owner{1,"frame-A"}, other{2,"frame-B"};
  const auto toggle = R"({"cmd":"bookmarkToggle","url":"https://sample.test/","title":"Same"})";
  const auto add = R"({"cmd":"bookmarkAdd","url":"https://visit.test/"})";
  const auto remove = R"({"cmd":"bookmarkRemove","url":"https://visit.test/"})";
  const auto history = R"({"cmd":"historyList","q":""})";
  const auto count = [](BrowseSession& session) {
    return Ask(session,S::Bookmarks,R"({"cmd":"bookmarksList","q":""})")->GetList("b")->GetSize();
  };
  for (const auto* lang : {"en-US","ru-RU"}) {
    BrowseSession ordinary(lang), temporary(lang);
    REQUIRE(ordinary.LoadProfile("",false));
    auto isolated = ordinary.NewPrivateSession();
    auto sibling = isolated->NewPrivateSession();
    const std::vector<BrowseSession*> scopes{&ordinary,&temporary,isolated.get(),sibling.get()};
    std::vector<ClearRequest> approvals;
    for (auto* s : scopes) {
      REQUIRE(!s->BeginBookmarkClear({0,"no"},now) && !s->BeginBookmarkClear({1,""},now));
      auto empty = s->BeginBookmarkClear(owner,now);
      REQUIRE(empty && !empty->number && !empty->count && !s->PresentBookmarkClear(empty,now));
      REQUIRE(!s->ConfirmBookmarkClear(empty,now) && !s->CancelBookmarkClear(empty));
      REQUIRE(s->Visit("https://visit.test/","Visit",7));
      Ask(*s,S::Chrome,toggle,true);
      auto ticket = s->BeginBookmarkClear(owner,now);
      REQUIRE(ticket && ticket->number == 1 && ticket->count == 1 && ticket->source.Is(owner));
      REQUIRE(!s->BeginBookmarkClear(other,now) && !s->BeginBookmarkClear(owner,now));
      REQUIRE(!s->ConfirmBookmarkClear(ticket,now));
      REQUIRE(s->PresentBookmarkClear(ticket,now) && !s->PresentBookmarkClear(ticket,now));
      approvals.push_back(ticket);
    }
    // Identical frame, tab, number and collection in every scope. Ownership
    // still follows the actual request object retained by the native window.
    for (size_t i=0;i<scopes.size();++i) {
      auto& s = *scopes[i];
      for (size_t j=0;j<scopes.size();++j) {
        auto foreign = i==j ? std::make_shared<const BookmarkClearTicket>(*approvals[j]) : approvals[j];
        REQUIRE(!s.PendingBookmarkClear(foreign,now) && !s.PresentBookmarkClear(foreign,now));
        REQUIRE(!s.ConfirmBookmarkClear(foreign,now) && !s.CancelBookmarkClear(foreign));
      }
      REQUIRE(s.PendingBookmarkClear(approvals[i],now) && count(s)==1);
    }
    REQUIRE(isolated->ConfirmBookmarkClear(approvals[2],now));
    REQUIRE(count(*isolated)==0 && count(*sibling)==1 && count(ordinary)==1 && count(temporary)==1);
    for (size_t i=0;i<scopes.size();++i) {
      auto& s = *scopes[i];
      REQUIRE(s.CancelBookmarkClear(approvals[i]) == (i!=2));
      REQUIRE(!s.CancelBookmarkClear(approvals[i]) && !s.ConfirmBookmarkClear(approvals[i],now));
      if (i==2) Ask(s,S::Chrome,toggle,true);
      auto stale=s.BeginBookmarkClear(owner,now);
      REQUIRE(stale && !s.PresentBookmarkClear(stale,now-1ms) && s.PresentBookmarkClear(stale,now));
      REQUIRE(!s.ConfirmBookmarkClear(stale,now+60s));
      auto fresh=s.BeginBookmarkClear(other,now+60s);
      REQUIRE(fresh && fresh->number>stale->number && !s.CancelBookmarkClear(stale));
      REQUIRE(!s.PresentBookmarkClear(stale,now+60s) && s.CancelBookmarkClear(fresh));
      for (bool shown : {false,true}) {
        for (bool history_add : {false,true}) {
          auto token=s.BeginBookmarkClear(owner,now);
          REQUIRE(token && (!shown || s.PresentBookmarkClear(token,now)));
          const auto saved=s.EncodeProfile();
          // Add->remove or remove->add restores the same visible data.
          if (history_add) {
            Ask(s,S::History,add,true);
            Ask(s,S::Bookmarks,remove,true);
          } else {
            Ask(s,S::Chrome,toggle,true);
            Ask(s,S::Chrome,toggle,true);
          }
          REQUIRE(saved == s.EncodeProfile() && count(s)==1);
          REQUIRE(!s.PendingBookmarkClear(token,now) && !s.ConfirmBookmarkClear(token,now));
        }
      }
      auto final=s.BeginBookmarkClear(owner,now);
      REQUIRE(final && final->count==1 && s.PresentBookmarkClear(final,now));
      REQUIRE(s.ConfirmBookmarkClear(final,now+59999ms) && !s.ConfirmBookmarkClear(final,now+59999ms));
      REQUIRE(count(s)==0 && Ask(s,S::History,history)->GetList("v")->GetSize()==1);
    }

    // A completed import revokes an earlier deletion, and an approved
    // deletion revokes a pending export preview. Neither touches history.
    const BookmarkInput data{{{"https://additional.test/","Imported"}},0};
    Ask(ordinary,S::Chrome,toggle,true);
    const auto erase = ordinary.BeginBookmarkClear(owner,now);
    REQUIRE(ordinary.PresentBookmarkClear(erase,now));
    auto importing=*ordinary.BeginImport(other);
    REQUIRE(ordinary.BeginRead(importing) && ordinary.PreviewImport(importing,&data) && ordinary.ImportStatus(other));
    REQUIRE(ordinary.ConfirmImport(importing)==1 && !ordinary.ConfirmBookmarkClear(erase,now));
    const BookmarkInput another{{{"https://more.test/","More"}},0};
    importing=*ordinary.BeginImport(other);
    REQUIRE(ordinary.BeginRead(importing) && ordinary.PreviewImport(importing,&another) && ordinary.ImportStatus(other));
    auto clear=ordinary.BeginBookmarkClear(owner,now);
    REQUIRE(clear && clear->count==2 && ordinary.PresentBookmarkClear(clear,now));
    REQUIRE(ordinary.ConfirmBookmarkClear(clear,now) && !ordinary.ConfirmImport(importing));
    REQUIRE(count(ordinary)==0 && Ask(ordinary,S::History,history)->GetList("v")->GetSize()==1);
  }
}

void ClearRoundTrip() {
  using namespace std::chrono_literals;
  namespace fs = std::filesystem;
  char root[] = "/tmp/rooted-test-clear-XXXXXX";
  REQUIRE(mkdtemp(root));
  const auto dir = fs::path(root);
  REQUIRE(setenv("HOME",root,1)==0 && setenv("XDG_STATE_HOME",(dir/"state").c_str(),1)==0);
  const LocalSource owner{9,"frame"};
  const auto now=ClearTime{}+1h;
  std::string original,error,data;
  std::ostringstream errors;
  for (int i=0;i<4;++i) {
    auto store=ProfileStore::Open(error);
    BrowseSession s("en-US");
    REQUIRE(store && store->Read(data,error) && s.LoadProfile(data,false));
    if (!i) {
      REQUIRE(s.Visit("https://preserved.test/","History",81));
      Ask(s,S::Settings,R"({"cmd":"setSetting","k":"search","v":"bing"})",true);
      for (int n=0;n<200;++n)
        Ask(s,S::Chrome,R"({"cmd":"bookmarkToggle","title":"Entry","url":"https://item.test/)" +
            std::to_string(n) + R"("})",true);
      original=*s.EncodeProfile();
    } else {
      REQUIRE(s.engine()=="bing" && Ask(s,S::History,R"({"cmd":"historyList","q":""})")->GetList("v")->GetSize()==1);
      const auto receipt=Parse(data);
      REQUIRE(receipt->GetList("bookmarks")->GetSize()==(i==3?0u:200u));
      if (i==3) {
        REQUIRE(data.find("item.test")==std::string::npos && data.find("preserved.test")!=std::string::npos);
        break;
      }
      REQUIRE(data==original);
      auto clear=s.BeginBookmarkClear(owner,now);
      REQUIRE(clear && clear->count==200 && s.PresentBookmarkClear(clear,now));
      REQUIRE(s.EncodeProfile()==original);
      if (i==1) REQUIRE(s.CancelBookmarkClear(clear) && s.EncodeProfile()==original);
      else REQUIRE(s.ConfirmBookmarkClear(clear,now));
    }
    REQUIRE(PendingProfile(s).Commit(*store,errors) && errors.str().empty());
  }
  fs::remove_all(dir);
  std::cout << "PASS bookmark collection: isolated snapshots, cancel, expiry, atomic clear and 200-entry reopen\n";
}

void ImportContract() {
  constexpr auto role = S::Import;
  const std::string route = Document(role);
  REQUIRE(route == "rooted://app/import.html" && LocalDocument(route) == role);
  REQUIRE(std::string(Document(role, true)).empty() && !BrowseTarget("rooted://import", "ddg"));
  REQUIRE(!BrowseTarget(route, "ddg") && !BrowseTarget("rooted://import/", "ddg"));
  for (int bits = 0; bits < 128; ++bits) {
    const bool ok = CanQuery(role, !(bits & 1), !(bits & 2), !!(bits & 4),
        (bits & 8) ? Document(S::Settings) : route, (bits & 16) ? 1025 : 1024,
        !!(bits & 32), !(bits & 64));
    REQUIRE(ok == !bits);
  }
  for (const auto& file : BrowseFiles())
    REQUIRE(!!AssetMime(role, file) == (file == "common.js" || file == "browse.js" ||
                                      file == "browse.css" || file == "inter-rooted.woff2"));
  const std::string link = R"({"cmd":"navigate","url":"rooted://import"})";
  const std::string direct = R"({"cmd":"navigate","url":"rooted://app/import.html"})";
  for (const auto surface : {S::Chrome, S::NewTab, S::Web, S::History, S::Bookmarks, S::Downloads,
                           S::Settings, S::Import, S::Welcome, S::Session, S::Suggestions, S::PageError,
                           S::CloseConfirm, S::MainMenu, S::Design, S::DownloadCard}) {
    REQUIRE(!BrowseCommand(surface, link) && !BrowseCommand(surface, direct, true));
    REQUIRE(!!BrowseCommand(surface, link, true) == (surface == S::Settings));
    for (const auto* message : {R"({"cmd":"importBookmarksHtml"})", R"({"cmd":"importStatus"})",
                          R"({"cmd":"importConfirm","ticket":5})", R"({"cmd":"importCancel","ticket":5})"}) {
      REQUIRE(!BrowseCommand(surface, message));
      REQUIRE(!!BrowseCommand(surface, message, true) == (surface == role));
    }
  }
  for (const auto* message : {R"({"cmd":"importConfirm"})", R"({"cmd":"importCancel","ticket":-1})",
           R"({"cmd":"importConfirm","ticket":"1"})",R"({"cmd":"importConfirm","ticket":0})",
           R"({"cmd":"importConfirm","ticket":1,"rows":[]})",R"({"cmd":"importConfirm","ticket":1,"ticket":2})",
           R"({"cmd":"importBookmarksHtml","path":"/home/test/bookmarks.html"})",
           R"({"cmd":"importBookmarksHtml","url":"https://test.example/"})",
           R"({"cmd":"importBookmarksHtml","html":"<A>"})", R"({"cmd":"importStatus","ticket":1})",
           R"({"cmd":"importCookieTransfer"})", R"({"cmd":"importPasswordsCsv"})", R"({"cmd":"importScan"})",
           R"({"cmd":"importRun"})", R"({"cmd":"welcomeDone"})", R"({"cmd":"historyList"})",
           R"({"cmd":"newWindow"})", R"({"cmd":"bookmarksList"})", R"({"cmd":"bookmarkToggle"})",
           R"({"cmd":"newTab","url":""})", R"({"cmd":"navigate","url":"https://test.example/"})",
           R"({"cmd":"setSetting","k":"search","v":"ddg"})",R"({"cmd":"historyClear"})"})
    REQUIRE(!BrowseCommand(role, message, true));
  for (const auto* key : {"settings","design","history","bookmarks","downloads","shields"})
    REQUIRE(BrowseCommand(role, std::string(R"({"cmd":"navigate","url":"rooted://)") + key + "\"}",true));
  WebTab tab;
  tab.surface = role;
  REQUIRE(!tab.SnapshotTarget(route, false));
}

void ImportPreview() {
  const ImportSource a{1, "frame-A"}, b{2, "frame-B"};
  const BookmarkInput data{{
      {"https://ONE.test:443/a", "First & only"},
      {"https://one.test/a", "Duplicate"},
      {"https://old.test/", "Keep original"},
      {"http://two.test/", ""},
      {"https://three.test/safe?x=1&y=2", "<img src='example'>"},
      {"http://name:pass@forbidden.test/", "Credential"},
      {"file:///tmp/no", "Local"}, {"rooted://settings", "Private"},
      {"https://no.test/", "Bidi\xe2\x80\xae"}, {"https://bad.test/", std::string(1025, 'T')},
      {"https://bad.test/\n", "Control"}, {"javascript:void(0)", "Wrong scheme"}}, 2};
  for (const auto* lang : {"en-US", "ru-RU"}) {
    BrowseSession session(lang);
    REQUIRE(!session.BeginImport(a) && !session.ImportStatus(a));
    REQUIRE(session.LoadProfile("", false));
    REQUIRE(!session.BeginImport({0, a.frame}) && !session.BeginImport({a.tab, ""}));
    auto privacy = session.NewPrivateSession();
    REQUIRE(!privacy->BeginImport(a) && !privacy->ImportStatus(a));
    Ask(session, S::Chrome, R"({"cmd":"bookmarkToggle","url":"https://old.test/","title":"Original"})", true);
    const auto old = session.EncodeProfile();
    REQUIRE(old && !session.PickerAllowed(a));
    const auto first = *session.BeginImport(a);
    REQUIRE(session.PickerAllowed(a) && session.PickerAllowed(a));  // same chooser, MIME expansion
    // Reproduce both native callbacks, including the directory hint that
    // previously caused an unconditional cancel on Linux before GTK opened.
    const int id = first.number;
    const bool ru = session.locale() == "ru-RU";
    const CefString title = ru ? "ROOTED · Выбрать HTML-закладки" : "ROOTED · Choose HTML bookmarks";
    const std::vector<CefString> html = {".html", ".htm"};
    for (const auto* directory : {"", "/home/test/Downloads", "/home/test/Закладки"}) {
      BookmarkPicker picker;
      REQUIRE(!picker.Accept(id, FILE_DIALOG_OPEN, title, "", html));
      REQUIRE(title == picker.Arm(id, ru));
      REQUIRE(!picker.Accept(id, FILE_DIALOG_OPEN, title, "/home/test/Downloads", html));
      REQUIRE(picker.Accept(id, FILE_DIALOG_OPEN, title, "", html));
      REQUIRE(!picker.Accept(id + 1, FILE_DIALOG_OPEN, title, directory, html));
      REQUIRE(!picker.Accept(id, FILE_DIALOG_OPEN, "", directory, html));
      REQUIRE(!picker.Accept(id, FILE_DIALOG_OPEN, title, "relative", html));
      for (const auto mode : {FILE_DIALOG_SAVE, FILE_DIALOG_OPEN_FOLDER, FILE_DIALOG_OPEN_MULTIPLE})
        REQUIRE(!picker.Accept(id, mode, title, directory, html));
      for (const std::vector<CefString>& filters : std::vector<std::vector<CefString>>{
          {}, {".html"}, {".htm", ".html"}, {".html", ".pdf"}, {".html", ".htm", ".txt"}})
        REQUIRE(!picker.Accept(id, FILE_DIALOG_OPEN, title, directory, filters));
      REQUIRE(picker.Accept(id, FILE_DIALOG_OPEN, title, directory, html));
      REQUIRE(!picker.Accept(id, FILE_DIALOG_OPEN, title, directory, html));
      picker.Arm(id + 1, ru);
      REQUIRE(!picker.Accept(id, FILE_DIALOG_OPEN, title, "", html));
      REQUIRE(picker.Accept(id + 1, FILE_DIALOG_OPEN, title, "", html));
    }
    REQUIRE(!session.PickerAllowed(b) && !session.BeginImport(b) && !session.BeginImport(a));
    REQUIRE(!privacy->BeginRead(first) && !privacy->ImportPending(first));
    REQUIRE(Parse(*session.ImportStatus(a))->GetString("phase") == "choosing");
    REQUIRE(Parse(*session.ImportStatus(b))->GetString("phase") == "busy");
    REQUIRE(!session.ConfirmImport(first) && !session.PreviewImport(first, &data));
    REQUIRE(session.BeginRead(first) && !session.BeginRead(first) && !session.PickerAllowed(a));
    REQUIRE(!session.ConfirmImport(first) && Parse(*session.ImportStatus(a))->GetString("phase") == "reading");
    REQUIRE(session.PreviewImport(first, &data) && !session.PreviewImport(first, &data));
    REQUIRE(!session.ConfirmImport(first));  // cannot confirm an undelivered preview
    REQUIRE(session.ImportStatus(b)->find("one.test") == std::string::npos);
    const auto preview = *session.ImportStatus(a);
    auto shown = Parse(preview);
    REQUIRE(shown->GetString("phase") == "preview" && shown->GetInt("ticket") == first.number);
    REQUIRE(shown->GetInt("skipped") == 9 && shown->GetInt("duplicates") == 2 && !shown->GetInt("excess"));
    for (const auto* secret : {"Credential","pass@","file:", "forbidden", "rooted:", "Duplicate", "Original"})
      REQUIRE(preview.find(secret) == std::string::npos);
    const auto rows = shown->GetList("rows");
    REQUIRE(rows && rows->GetSize() == 3);
    REQUIRE(rows->GetDictionary(0)->GetString("url") == "https://one.test/a" &&
            rows->GetDictionary(0)->GetString("title") == "First & only");
    REQUIRE(rows->GetDictionary(1)->GetString("title") == "http://two.test/");
    REQUIRE(rows->GetDictionary(2)->GetString("title") == "<img src='example'>");
    REQUIRE(old == session.EncodeProfile() && !privacy->ConfirmImport(first));
    for (const auto& stale : {ImportTicket{b,first.number}, ImportTicket{a,first.number+1},
              ImportTicket{{a.tab,b.frame},first.number},ImportTicket{{b.tab,a.frame},first.number}}) {
      REQUIRE(!session.BeginRead(stale) && !session.PreviewImport(stale, &data));
      REQUIRE(!session.ConfirmImport(stale) && !session.CancelImport(stale));
    }
    REQUIRE(session.CancelImport(first) && !session.CancelImport(first) && !session.ConfirmImport(first));
    REQUIRE(session.EncodeProfile() == old);
    for (int phase = 0; phase < 5; ++phase) {
      auto ticket = *session.BeginImport(a);
      if (phase) REQUIRE(session.BeginRead(ticket));
      if (phase > 1) REQUIRE(session.PreviewImport(ticket, &data));
      if (phase > 2) REQUIRE(session.ImportStatus(a));
      if (phase == 4) {
        Ask(session, S::Chrome, R"({"cmd":"bookmarkToggle","url":"https://other.test/","title":"Other"})", true);
        Ask(session, S::Chrome, R"({"cmd":"bookmarkToggle","url":"https://other.test/","title":"Other"})", true);
      } else {
        session.LeaveImport(b.tab);
        REQUIRE(session.ImportPending(ticket));
        session.LeaveImport(a.tab);
      }
      REQUIRE(!session.ImportPending(ticket) && !session.BeginRead(ticket) &&
              !session.PreviewImport(ticket, &data) && !session.ConfirmImport(ticket));
      REQUIRE(session.EncodeProfile() == old);
    }
    const auto current = *session.BeginImport(b);
    REQUIRE(current.number > first.number && session.BeginRead(current));
    REQUIRE(!session.PreviewImport(first,&data) && session.PreviewImport(current,&data));
    REQUIRE(!session.ConfirmImport(first) && session.ImportStatus(b));
    REQUIRE(session.ConfirmImport(current) == 3 && !session.ConfirmImport(current));
    const auto stored = Parse(*session.EncodeProfile());
    const auto marks = stored->GetList("bookmarks");
    REQUIRE(marks && marks->GetSize() == 4 && !stored->GetList("history")->GetSize());
    REQUIRE(marks->GetDictionary(0)->GetString("t") == "Original");
    for (size_t i = 0; i < 3; ++i) {
      REQUIRE(marks->GetDictionary(i+1)->GetString("u") == rows->GetDictionary(i)->GetString("url"));
      REQUIRE(marks->GetDictionary(i+1)->GetString("t") == rows->GetDictionary(i)->GetString("title"));
    }
    REQUIRE(!privacy->Starred("https://one.test/a") && !privacy->EncodeProfile());
  }
}

void ImportCapacity() {
  const ImportSource source{5,"current"};
  for (size_t existing : {0, 1, 99, 197, 198, 199, 200}) {
    BrowseSession session("en-US");
    REQUIRE(session.LoadProfile("",false));
    for (size_t i = 0; i < existing; ++i)
      Ask(session, S::Chrome, R"({"cmd":"bookmarkToggle","url":"https://old.test/)" +
          std::to_string(i) + R"(","title":"existing"})", true);
    const auto old = session.EncodeProfile();
    for (int mode = 0; mode < 4; ++mode) {
      BookmarkInput export_data;
      const auto ticket = *session.BeginImport(source);
      REQUIRE(session.BeginRead(ticket));
      const int count = mode == 1 ? 1001 : 1000;
      for (int n = 0; n < count; ++n)
        export_data.entries.push_back({"https://new.test/" + std::to_string(n),"existing"});
      if (mode == 2) export_data.skipped = 1;
      REQUIRE(session.PreviewImport(ticket, mode ? &export_data : nullptr));
      auto receipt = Parse(*session.ImportStatus(source));
      REQUIRE(session.EncodeProfile() == old);
      if (mode != 3) {
        REQUIRE(receipt->GetString("phase") == "failed" && !session.ConfirmImport(ticket));
        REQUIRE(!session.ImportPending(ticket));
        continue;
      }
      const auto room = 200 - existing;
      REQUIRE(receipt->GetList("rows")->GetSize() == room);
      REQUIRE(receipt->GetInt("excess") == static_cast<int>(1000 - room));
      if (!room) {
        REQUIRE(!session.ConfirmImport(ticket) && session.CancelImport(ticket));
        REQUIRE(session.EncodeProfile() == old);
      } else {
        REQUIRE(session.ConfirmImport(ticket) == room);
        const auto stored = Parse(*session.EncodeProfile());
        const auto saved = stored->GetList("bookmarks");
        REQUIRE(saved->GetSize() == 200);
        for (size_t n = 0; n < room; ++n)
          REQUIRE(saved->GetDictionary(existing+n)->GetString("u") ==
                  "https://new.test/" + std::to_string(n));
      }
    }
  }
}

void ImportRoundTrip() {
  // Synthetic files under this test process's disposable HOME only.
  namespace fs = std::filesystem;
  char root[] = "/tmp/rooted-test-bookmarks-XXXXXX";
  REQUIRE(mkdtemp(root));
  const auto dir = fs::path(root);
  REQUIRE(setenv("HOME", root, 1) == 0 && setenv("XDG_STATE_HOME",(dir/"state").c_str(),1) == 0);
  const auto source = dir / "selected.html";
  const std::string file = R"BOOKMARKS(<!DOCTYPE NETSCAPE-Bookmark-file-1>
<DL><p>
  <DT><A HREF="https://one.test/a?x=1&amp;y=2" ICON="https://unused.test/">Привет &amp; мир</A>
  <DT><A HREF="https://ONE.test:443/a?x=1&amp;y=2">Duplicate</A>
  <DT><A HREF="http://two.test/">Second</A>
  <DT><A HREF="file:///ignored">Unsupported</A>
  <DT><A HREF="https://name:secret@forbidden.test/">Credential</A>
</DL><p>
)BOOKMARKS";
  std::ofstream(source) << file;
  fs::permissions(source, fs::perms::owner_read | fs::perms::owner_write);
  const ImportSource owner{17, "test-frame"};
  std::string state, error;
  std::ostringstream errors;
  for (int turn = 0; turn < 3; ++turn) {
    BrowseSession session("en-US");
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(state,error) && session.LoadProfile(state,false));
    const auto baseline = session.EncodeProfile();
    if (turn == 2) {
      const auto loaded = Parse(state);
      const auto marks = loaded->GetList("bookmarks");
      REQUIRE(marks->GetSize() == 2 && marks->GetDictionary(0)->GetString("t") == "Привет & мир" &&
              marks->GetDictionary(0)->GetString("u") == "https://one.test/a?x=1&y=2" &&
              marks->GetDictionary(1)->GetString("u") == "http://two.test/");
      for (const auto* excluded : {"selected.html", "unused.test", "Duplicate", "forbidden",
                                   "Credential", "secret", "file:", "test-frame"})
        REQUIRE(state.find(excluded) == std::string::npos);
      REQUIRE(!Parse(state)->GetList("history")->GetSize());
      break;
    }
    REQUIRE(!Parse(*baseline)->GetList("bookmarks")->GetSize());
    const auto ticket = *session.BeginImport(owner);
    REQUIRE(session.BeginRead(ticket));
    const auto parsed = ReadBookmarkHtml(source);
    REQUIRE(parsed && session.PreviewImport(ticket, &*parsed));
    auto receipt = Parse(*session.ImportStatus(owner));
    REQUIRE(receipt->GetList("rows")->GetSize() == 2 && receipt->GetInt("skipped") == 2 &&
            receipt->GetInt("duplicates") == 1 && !receipt->GetInt("excess"));
    REQUIRE(session.EncodeProfile() == baseline);
    if (!turn) {
      REQUIRE(session.CancelImport(ticket) && session.EncodeProfile() == baseline);
    } else {
      // Confirmation applies only the exact sanitized rows just shown, not a
      // fresh read of a path which may no longer describe the same file.
      std::ofstream(source) << "<!DOCTYPE NETSCAPE-Bookmark-file-1><A HREF=\"https://replacement.test/\">Changed</A>";
      REQUIRE(session.ConfirmImport(ticket) == 2 && !session.Starred("https://replacement.test/"));
    }
    REQUIRE(PendingProfile(session).Commit(*store, errors) && errors.str().empty());
  }
  fs::remove_all(dir);
  std::cout << "PASS HTML bookmarks: selected test file, CEF preview, cancel, confirm, independent reopen\n";
}

void RestoreContract() {
  const auto role = S::Session;
  const std::string route = Document(role);
  REQUIRE(route == "rooted://app/session.html" && LocalDocument(route) == role);
  REQUIRE(std::string(Document(role, true)).empty());
  REQUIRE(!CanQuery(role, true, true, false, route, 10, true));
  REQUIRE(!CanQuery(role, true, true, false, "", 10, true));
  REQUIRE(!CanQuery(role, true, true, false, route, 1025));
  REQUIRE(!BrowseTarget(route, "ddg") && !BrowseTarget("rooted://session", "ddg"));
  for (const auto& name : BrowseFiles())
    REQUIRE(!!AssetMime(role, name) == (name == "common.js" || name == "inter-rooted.woff2" ||
                                       name == "browse.js" || name == "browse.css"));
  for (const auto* cmd : {"sessionInfo", "restoreSession", "discardSession", "openSavedTab", "closeSavedTab"}) {
    const auto prefix = std::string("{\"cmd\":\"") + cmd + "\"";
    const auto raw = prefix + (std::string(cmd) == "sessionInfo" ? "}" : ",\"ticket\":1}");
    REQUIRE(BrowseCommand(role, raw));
    for (const auto other : {S::Web, S::Chrome, S::NewTab, S::History, S::Bookmarks, S::Downloads,
                             S::DownloadCard, S::Suggestions, S::MainMenu, S::Settings, S::Design,
                             S::PageError, S::CloseConfirm, S::Welcome}) REQUIRE(!BrowseCommand(other, raw));
    for (const auto* suffix : {R"(,"ticket":0})", R"(,"ticket":true})", R"(,"ticket":1,"ticket":1})",
                               R"(,"ticket":1,"url":"https://user.test/"})", R"(,"ticket":"1"})"})
      REQUIRE(!BrowseCommand(role, prefix + suffix));
  }
  for (const auto* raw : {R"({"cmd":"restoreSession"})", R"({"cmd":"sessionInfo","ticket":1})",
                           R"({"cmd":"navigate","url":"https://site.test/"})", R"({"cmd":"ready"})",
                           R"({"cmd":"newWindow"})", R"({"cmd":"historyList"})",
                           R"({"cmd":"bookmarksList"})", R"({"cmd":"newtabData"})",
                           R"({"cmd":"omniboxSources"})", R"({"cmd":"downloadsList"})"})
    REQUIRE(!BrowseCommand(role, raw));

  WebTab tab;
  for (auto surface : {S::Chrome, S::NewTab, S::History, S::Bookmarks, S::Downloads, S::Settings,
                       S::Design, S::Welcome, S::Session, S::Import, S::PageError, S::CloseConfirm, S::DownloadCard,
                       S::Suggestions, S::MainMenu}) {
    tab.surface = surface;
    tab.previous_get = "https://example.test/return";
    const bool restorable = surface == S::History || surface == S::Bookmarks ||
        surface == S::Downloads || surface == S::Settings || surface == S::Design;
    REQUIRE(!!tab.SnapshotTarget(Document(surface), false) == restorable);
    REQUIRE(!tab.SnapshotTarget(Document(surface), true));
    REQUIRE(!tab.SnapshotTarget("https://example.test/", false));
  }
  const std::string url = "https://test.example/secret-path";
  tab.surface = S::Web;
  tab.url = url;
  tab.direct_get = tab.secure = true;
  for (int code = -1; code <= 600; ++code)
    REQUIRE(!!tab.SnapshotTarget(url, false, url, url, code, false) == (code == 200));
  for (int bits = 0; bits < 512; ++bits) {
    tab.direct_get = !(bits & 1);
    tab.secure = !(bits & 2);
    tab.failed = bits & 4;
    tab.loading = bits & 8;
    REQUIRE(!!tab.SnapshotTarget((bits & 16) ? "" : url, bits & 32,
        (bits & 64) ? url + "/mismatch" : url, (bits & 128) ? url + "/redirect" : url,
        200, bits & 256) == !bits);
  }
  tab.failed = tab.loading = false;
  tab.direct_get = tab.secure = true;
  for (const auto* address : {"http://a.test/?", "http://a.test/#", "https://a.test/search?q=input",
                        "https://a.test/path#auth", "https://user@a.test/", "http://A.TEST/",
                        "file:///tmp/example", "rooted://app/newtab.html"}) {
    tab.url = address;
    REQUIRE(!tab.SnapshotTarget(address, false, address, address, 200, false));
  }
}

void RestoreFormat() {
  const std::string url = "https://test.example/secret-path";
  const std::string valid = R"({"schema":1,"tabs":[{"get":"https://test.example/secret-path","at":104,"n":1},{"local":"bookmarks"}]})";
  const std::vector<std::string> targets{url, Document(S::Bookmarks)};
  const std::string local = R"({"local":"history"})";
  std::string twelve = R"({"schema":1,"tabs":[)" + local;
  for (size_t i = 1; i < kTabLimit; ++i) twelve += "," + local;
  const std::vector<std::string> invalid = {
    " ", "{", "null", "[]", "{}", R"({"tabs":[]})", R"({"schema":2,"tabs":[]})",
    R"({"schema":1,"tabs":null})", R"({"schema":1,"tabs":[null]})",
    R"({"schema":1,"tabs":[],"tabs":[]})", R"({"schema":1,"schema":1,"tabs":[]})",
    R"({"schema":1,"tabs":[{"local":"history","local":"history"}]})",
    R"({"schema":1,"tabs":[{"local":"newtab"}]})", R"({"schema":1,"tabs":[{"local":"welcome"}]})",
    R"({"schema":1,"tabs":[{"local":"session"}]})", R"({"schema":1,"tabs":[{"local":"menu"}]})",
    R"({"schema":1,"tabs":[{"local":"rooted://app/history.html"}]})",
    R"({"schema":1,"tabs":[{"get":"https://a.test/","at":0,"n":1}]})",
    R"({"schema":1,"tabs":[{"get":"https://a.test/","at":1,"n":0}]})",
    R"({"schema":1,"tabs":[{"get":"https://a.test/","at":1,"n":1,"n":2}]})",
    R"({"schema":1,"tabs":[{"get":"https://a.test/","at":1,"n":1,"method":"POST"}]})",
    R"({"schema":1,"tabs":[{"get":"https://a.test/?q=search","at":1,"n":1}]})",
    R"({"schema":1,"tabs":[{"get":"https://a.test/#key","at":1,"n":1}]})",
    R"({"schema":1,"tabs":[{"get":"https://u:p@a.test/","at":1,"n":1}]})",
    R"({"schema":1,"tabs":[{"get":"rooted://app/history.html","at":1,"n":1}]})",
    R"({"schema":1,"tabs":[{"get":"file:///tmp/test","at":1,"n":1}]})",
    R"({"schema":1,"tabs":[{"local":"history"},{"local":"unknown"}]})",
    twelve + "," + local + "]}", std::string(ProfileStore::kMaxSessionBytes + 1, ' ')};
  for (const auto& data : invalid) {
    BrowseSession session("en-US");
    REQUIRE(session.LoadProfile("", false) && !session.LoadSession(data));
    REQUIRE(!session.restore().Claim(1) && !session.restore().Capture(targets));
    REQUIRE(!session.EncodeSession() && session.EncodeProfile());
  }
  BrowseSession ephemeral("en-US");
  REQUIRE(!ephemeral.LoadSession(valid));
  auto isolated = ephemeral.NewPrivateSession();
  REQUIRE(!isolated->LoadSession(valid) && !isolated->SessionInfo(1));
  BrowseSession full("en-US");
  REQUIRE(full.LoadProfile("", false) && full.LoadSession(twelve + "]}"));
  REQUIRE(full.restore().Claim(1) && full.restore().Accept(1).size() == kTabLimit);
  BrowseSession normal("ru-RU");
  REQUIRE(normal.LoadProfile("", false) && !normal.restore().Capture(targets));
  REQUIRE(normal.Visit(url, "Unexposed title", 104) && normal.LoadSession(valid));
  REQUIRE(!normal.LoadSession("") && !normal.SessionInfo(1));
  auto& plan = normal.restore();
  REQUIRE(!plan.Claim(0) && plan.Claim(1) && !plan.Claim(2));
  REQUIRE(!plan.Decline(2) && plan.Accept(2).empty() && !plan.Complete(1));
  auto info = normal.SessionInfo(1);
  REQUIRE(info && info->find("secret-path") == std::string::npos &&
          info->find("Unexposed") == std::string::npos && info->find("https") == std::string::npos);
  REQUIRE(Parse(*info)->GetList("sites")->GetDictionary(0)->GetString("host") == "test.example");
  REQUIRE(Parse(*info)->GetInt("count") == 2 && !Parse(*info)->GetBool("placeholder"));
  REQUIRE(plan.Accept(1) == targets);
  REQUIRE(plan.Accept(1).empty() && !plan.Decline(1) && !plan.Complete(2));
  REQUIRE(!normal.SessionInfo(1) && !plan.Capture(targets) && !normal.EncodeSession());
  REQUIRE(plan.Complete(1) && !plan.Complete(1));
  WebTab tab;
  tab.surface = S::Session;
  tab.deferred_get = url;
  REQUIRE(tab.SnapshotTarget(Document(S::Session), false) == url);
  info = normal.SessionInfo(2, &tab);
  REQUIRE(info && Parse(*info)->GetBool("placeholder") && Parse(*info)->GetBool("available"));
  REQUIRE(info->find("secret-path") == std::string::npos && info->find("Unexposed") == std::string::npos);
  TabIds ids;
  TabModel model(ids);
  const auto id = model.Open().create;
  model.Created(id);
  const auto strip = normal.Snapshot(model, {{id, tab}});
  REQUIRE(strip.find("test.example") != std::string::npos && strip.find("secret-path") == std::string::npos);
  for (int bits = 0; bits < 64; ++bits)
    for (auto gesture : {SavedGesture::None, SavedGesture::Click, SavedGesture::Shortcut, SavedGesture::Button}) {
      const SavedSelection action{2, (bits & 1) ? 3 : 2, (bits & 2) ? 2 : -2, gesture,
                                  !(bits & 4), !(bits & 8), !(bits & 16), !!(bits & 32)};
      REQUIRE(!!normal.SelectSaved(action, tab) == (!bits && gesture != SavedGesture::None));
      REQUIRE(!isolated->SelectSaved(action, tab));
    }
  const SavedSelection picked{2, 2, -2, SavedGesture::Click, true, true, true, false};
  REQUIRE(normal.SelectSaved(picked, tab) == url);
  Ask(normal, S::History, R"({"cmd":"historyClear"})", true);
  REQUIRE(!normal.SelectSaved(picked, tab) && !Parse(*normal.SessionInfo(2, &tab))->GetBool("available"));
  REQUIRE(!tab.ForgetDeferred("https://other.test/") && tab.ForgetDeferred(url));
  REQUIRE(!tab.SnapshotTarget(Document(S::Session), false) && !normal.SelectSaved(picked, tab));
  REQUIRE(plan.Capture(targets) && !plan.Capture({}));
  auto encoded = normal.EncodeSession();
  REQUIRE(encoded && Parse(*encoded)->GetList("tabs")->GetSize() == 1 &&
          encoded->find("test.example") == std::string::npos);

  // A duplicate of an open saved page may be selected later as a second
  // tab. Removing/evicting the address must instead revoke its card, even
  // when the very same timestamp/address is subsequently visited again.
  for (int mode = 0; mode < 3; ++mode) {
    BrowseSession source("en-US");
    REQUIRE(source.LoadProfile("", false) && source.Visit(url, "Stored", 104));
    REQUIRE(source.LoadSession(valid) && source.restore().Claim(1));
    REQUIRE(source.restore().Accept(1) == targets && source.restore().Complete(1));
    tab.deferred_get = url;
    REQUIRE(source.SelectSaved(picked, tab) == url);
    REQUIRE(source.Visit(url, "Second tab", 105) && source.SelectSaved(picked, tab) == url);
    if (mode == 0) Ask(source, S::History, R"({"cmd":"historyClear"})", true);
    if (mode == 1)
      Ask(source, S::History, "{\"cmd\":\"historyRemove\",\"url\":\"" + url + "\"}", true);
    if (mode == 2) {
      for (int n = 0; n < 500; ++n)
        REQUIRE(source.Visit("https://replacement.test/" + std::to_string(n), "", 105 + n));
    }
    REQUIRE(!source.DeferredAvailable(tab) && source.Visit(url, "Revisited", 104));
    REQUIRE(!source.SelectSaved(picked, tab) && !Parse(*source.SessionInfo(2, &tab))->GetBool("available"));
    REQUIRE(source.Snapshot(model, {{id, tab}}).find("test.example") == std::string::npos);
    REQUIRE(source.restore().Capture({}) && source.WillSaveSession());
    REQUIRE(Parse(*source.EncodeSession())->GetList("tabs")->GetSize() == 0);
  }

  for (int mismatch : {0,1,2}) {
    BrowseSession old("en-US");
    REQUIRE(old.LoadProfile("", false));
    if (mismatch) old.Visit(url, "Old", 103);
    if (mismatch == 2) old.Visit(url, "Old", 104);
    REQUIRE(old.LoadSession(valid) && old.restore().Claim(1));
    REQUIRE(old.restore().Accept(1) == std::vector<std::string>{Document(S::Bookmarks)});
  }
}

void RestoreRoundTrip() {
  namespace fs = std::filesystem;
  char base[] = "/tmp/rooted-test-restore-XXXXXX";
  REQUIRE(mkdtemp(base));
  const auto path = fs::path(base) / "state";
  REQUIRE(setenv("HOME", base, 1) == 0 && setenv("XDG_STATE_HOME", path.c_str(), 1) == 0);
  const auto file = path / "rooted-linux-pilot/profile-v1/session-v1.json";
  const std::string url = "http://fixture.test/normal";
  const std::vector<std::string> targets{url, Document(S::History), Document(S::Design),
      Document(S::Downloads), Document(S::Settings), Document(S::Bookmarks), url};
  std::string error, state, snapshot, original;
  std::ostringstream errors;
  const std::string unknown = R"({"schema":2,"tabs":[]})";
  for (int turn = 0; turn < 9; ++turn) {
    auto store = ProfileStore::Open(error);
    BrowseSession session("en-US");
    REQUIRE(store && store->Read(state, error) && session.LoadProfile(state, false));
    struct stat before{}, after{};
    if (turn >= 2) REQUIRE(stat(file.c_str(), &before) == 0);
    if (turn != 2) {
      REQUIRE(store->ReadSession(snapshot, error));
      REQUIRE(session.LoadSession(snapshot) == (turn < 7));
    }
    auto privacy = session.NewPrivateSession();
    REQUIRE(!privacy->LoadSession(snapshot) && !privacy->restore().Capture(targets));
    auto& plan = session.restore();
    if (turn == 0) {
      REQUIRE(!plan.Claim(1) && session.Visit(url, "Forgotten", 100));
      Ask(session, S::History, R"({"cmd":"historyClear"})", true);
      REQUIRE(plan.Capture({url}) && !session.WillSaveSession() && !session.EncodeSession());
    } else if (turn == 1) {
      REQUIRE(session.Visit(url, "Normal title", 123));
      REQUIRE(plan.Capture(targets) && session.EncodeSession());
      original = *session.EncodeSession();
      REQUIRE(original.find("Normal title") == std::string::npos && original.find("private") == std::string::npos);
    } else if (turn == 2) {
      // No flag: even the in-memory model has no saved list or writer.
      REQUIRE(!plan.Claim(1) && !plan.Capture(targets));
    } else if (turn == 3 || turn == 4) {
      REQUIRE(snapshot == original && plan.Claim(1));
      if (turn == 3) REQUIRE(plan.Decline(1) && !plan.Decline(1));
      REQUIRE(!plan.Capture(targets) && !session.EncodeSession());
    } else if (turn == 5) {
      REQUIRE(snapshot == original && plan.Claim(1) && plan.Accept(1) == targets);
      REQUIRE(plan.Complete(1) && plan.Capture({Document(S::Settings)}));
    } else if (turn == 6) {
      REQUIRE(plan.Claim(1) && plan.Accept(1) == std::vector<std::string>{Document(S::Settings)});
    } else {
      REQUIRE(snapshot == unknown && !plan.Claim(1) && !plan.Capture(targets));
    }
    REQUIRE(PendingProfile(session).Commit(*store, errors) && errors.str().empty());
    if (turn == 0) REQUIRE(!fs::exists(file));
    if (turn == 2 || turn == 3 || turn == 4 || turn == 7 || turn == 8)
      REQUIRE(stat(file.c_str(), &after) == 0 && before.st_ino == after.st_ino);
    if (turn == 6) REQUIRE(store->WriteSession(unknown, error));
  }
  fs::remove_all(base);
  std::cout << "PASS saved tabs: opt-in, no write on decline, unresolved or unknown version\n";
}

void RestoreCloseOrder() {
  // OnWindowClosing and OnBeforeClose are asynchronous; the last normal
  // window to start closing wins even if a private window drains later.
  std::array<int,4> order{0,1,2,3};
  do {
    std::array<int,4> drain{0,1,2,3};
    do {
      bool opened = false;
      WindowLifetime lifetime(opened);
      std::array<WindowLifetime::Id,4> ids{lifetime.Register(false), lifetime.Register(true),
                                         lifetime.Register(false), lifetime.Register(true)};
      for (auto id : ids) lifetime.Ready(id);
      int left = 2;
      for (int index : order) {
        const bool last = index % 2 == 0 && --left == 0;
        REQUIRE(lifetime.BeginClose(ids[index]) == last);
        REQUIRE(!lifetime.BeginClose(ids[index]));
      }
      for (int i = 0; i < 4; ++i)
        REQUIRE(lifetime.Drained(ids[drain[i]]) == (i == 3));
      REQUIRE(opened && !lifetime.BeginClose(ids[0]));
    } while (std::next_permutation(drain.begin(), drain.end()));
  } while (std::next_permutation(order.begin(), order.end()));
}

void WelcomeContract() {
  constexpr auto page = S::Welcome;
  constexpr char status[] = R"({"cmd":"welcomeStatus"})";
  constexpr char next[] = R"({"cmd":"welcomeNext","locale":"ru-RU","revision":1})";
  constexpr char back[] = R"({"cmd":"welcomeBack","revision":2})";
  constexpr char done[] = R"({"cmd":"welcomeDone","theme":"light","revision":2})";
  constexpr char cancel[] = R"({"cmd":"welcomeCancel","revision":1})";
  const std::string route = "rooted://app/first-run.html";
  REQUIRE(Document(page) == route && LocalDocument(route) == page);
  REQUIRE(std::string(Document(page, true)).empty());
  REQUIRE(CanQuery(page, true, true, false, route, 1024));
  REQUIRE(!CanQuery(page, true, true, false, route, 1025));
  REQUIRE(!CanQuery(page, true, true, false, route, 64, true));
  REQUIRE(!CanQuery(page, true, true, false, "", 64, true));
  for (const auto& file : BrowseFiles())
    REQUIRE(!!AssetMime(page, file) == (file == "common.js" || file == "browse.js" ||
              file == "browse.css" || file == "inter-rooted.woff2"));
  for (const auto* url : {"rooted://app/first-run.html", "rooted://welcome", "rooted://first-run",
                           "rooted://app/welcome.html", "rooted://app/first-run.html?skip=1"})
    REQUIRE(!BrowseTarget(url, "ddg"));
  for (const auto* cmd : {status, next, back, done, cancel}) {
    REQUIRE(BrowseCommand(page, cmd));
    for (const auto other : {S::Web, S::Chrome, S::NewTab, S::History, S::Bookmarks,
                             S::Downloads, S::DownloadCard, S::Suggestions, S::MainMenu,
                             S::Settings, S::Design, S::PageError, S::CloseConfirm})
      REQUIRE(!BrowseCommand(other, cmd));
  }
  for (const auto* raw : {
      R"({"cmd":"setSetting","k":"locale","v":"ru-RU"})",
      R"({"cmd":"appearanceSet","k":"theme","v":"dark"})",
      R"({"cmd":"welcomeDone","action":"skip"})",
      R"({"cmd":"welcomeDone","revision":2,"theme":"system","action":"import"})",
      R"({"cmd":"welcomeDone","revision":2,"theme":"auto"})",
      R"({"cmd":"welcomeDone","revision":2,"theme":"dark","theme":"light"})",
      R"({"cmd":"welcomeNext","revision":1,"locale":"de-DE"})",
      R"({"cmd":"welcomeNext","revision":1,"locale":"ru-RU","locale":"en-US"})",
      R"({"cmd":"welcomeNext","revision":1.5,"locale":"ru-RU"})",
      R"({"cmd":"welcomeNext","revision":"1","locale":"ru-RU"})",
      R"({"cmd":"welcomeBack","revision":0})", R"({"cmd":"welcomeCancel","revision":true})",
      R"({"cmd":"welcomeCancel","revision":1,"revision":2})", R"({"cmd":"welcomeStatus","id":0})",
      R"({"cmd":"historyList"})", R"({"cmd":"bookmarksList"})", R"({"cmd":"newtabData"})",
      R"({"cmd":"newPrivateWindow"})", R"({"cmd":"welcomeTheme","theme":"light"})",
      R"({"cmd":"import"})", R"({"cmd":"makeDefault"})", R"({"cmd":"ready"})",
      R"({"cmd":"navigate","url":"rooted://settings"})"})
    REQUIRE(!BrowseCommand(page, raw));
  REQUIRE(!BrowseCommand(page, std::string(1024, ' ') + status));

  for (bool profile : {false, true}) for (bool fresh : {false, true})
    for (bool explicit_locale : {false, true}) for (bool requested : {false, true}) {
      BrowseSession session("en-US");
      if (profile) {
        REQUIRE(session.LoadProfile("", explicit_locale));
        REQUIRE(session.LoadAppearance("") && session.LoadUiPrefs(""));
      }
      auto isolated = session.NewPrivateSession();
      REQUIRE(!isolated->BeginWelcome(requested, fresh, explicit_locale));
      REQUIRE(!isolated->WelcomeQuery(status, true) && !isolated->WelcomeQuery(next, true));
      const bool offer = requested || (profile && fresh && !explicit_locale);
      REQUIRE(!session.WelcomeQuery(status, true));
      REQUIRE(session.BeginWelcome(requested, fresh, explicit_locale) == offer);
      REQUIRE(session.pending_welcome() == offer);
      if (!offer) continue;
      REQUIRE(!session.BeginWelcome(true, true, false));
      REQUIRE(!session.EncodeProfile());
      auto initial = Parse(*session.WelcomeQuery(status, false));
      REQUIRE(initial->GetInt("revision") == 1 && initial->GetString("step") == "language");
      REQUIRE(initial->GetBool("localProfile") == profile && initial->GetBool("localAppearance") == profile);
      bool changed = true;
      REQUIRE(!session.Query(BrowseCommand(S::Chrome, R"({"cmd":"settingsData"})"), changed) && !changed);
      for (const auto* raw : {next, cancel}) REQUIRE(!session.WelcomeQuery(raw, false));
      REQUIRE(!session.WelcomeQuery(R"({"cmd":"welcomeDone","theme":"light","revision":1})", true));
      auto theme = Parse(*session.WelcomeQuery(next, true));
      REQUIRE(theme->GetInt("revision") == 2 && theme->GetString("step") == "theme");
      REQUIRE(theme->GetString("locale") == "ru-RU" && session.locale() == "en-US");
      for (const auto* raw : {next, cancel, done, back}) REQUIRE(!session.WelcomeQuery(raw, false));
      REQUIRE(!session.WelcomeQuery(next, true) && !session.WelcomeQuery(cancel, true));
      REQUIRE(session.WelcomeQuery(back, true));
      REQUIRE(!session.WelcomeQuery(done, true) && !session.WelcomeQuery(back, true));
      REQUIRE(session.WelcomeQuery(R"({"cmd":"welcomeNext","revision":3,"locale":"ru-RU"})", true));
      REQUIRE(!session.WelcomeQuery(done, true));
      REQUIRE(session.WelcomeQuery(R"({"cmd":"welcomeDone","revision":4,"theme":"system"})", true));
      REQUIRE(!session.pending_welcome() && !session.cancelled_welcome());
      REQUIRE(session.locale() == "ru-RU" && session.theme() == "system");
      REQUIRE(!!session.EncodeProfile() == profile && !!session.EncodeAppearance() == profile);
      REQUIRE(isolated->locale() == "en-US" && isolated->theme() == "dark");
      auto child = session.NewPrivateSession();
      REQUIRE(child->locale() == "ru-RU" && child->theme() == "dark");
      REQUIRE(!child->BeginWelcome(true, true, true) && !child->EncodeProfile());
      session.CancelWelcome();
      REQUIRE(!session.cancelled_welcome() && !session.BeginWelcome(true, true, true));
      for (const auto* cmd : {status, next, back, done, cancel}) REQUIRE(!session.WelcomeQuery(cmd, true));
    }

  for (const auto* locale : {"en-US", "ru-RU"})
    for (const auto* theme : {"light", "system", "dark"}) {
      BrowseSession saved("en-US");
      REQUIRE(saved.LoadProfile("", false));
      saved.Visit("https://sample.test/old", "History", 101);
      Ask(saved, S::Chrome, R"({"cmd":"bookmarkToggle","url":"https://sample.test/star","title":"Private data"})", true);
      REQUIRE(saved.LoadUiPrefs(R"({"schema":1,"uiScale":"175","lastTabClose":"keep"})"));
      REQUIRE(saved.LoadAppearance(R"({"schema":1,"theme":"light","accent":"ice"})"));
      REQUIRE(saved.BeginWelcome(true, false, false));
      for (const auto* raw : {status, R"({"cmd":"designGet"})", R"({"cmd":"settingsData"})"}) {
        auto json = saved.WelcomeQuery(raw, false);
        REQUIRE(json && json->find("sample.test") == std::string::npos &&
                json->find("Private data") == std::string::npos && json->find("search") == std::string::npos &&
                json->find("uiScale") == std::string::npos && json->find("lastTabClose") == std::string::npos);
      }
      REQUIRE(saved.WelcomeQuery(std::string(R"({"cmd":"welcomeNext","revision":1,"locale":")") + locale + "\"}", true));
      REQUIRE(saved.WelcomeQuery(std::string(R"({"cmd":"welcomeDone","revision":2,"theme":")") + theme + "\"}", true));
      REQUIRE(saved.locale() == locale && saved.theme() == theme && saved.accent() == "ice");
      REQUIRE(saved.ui_scale() == "175" && saved.last_tab_close() == LastTab::Keep && !saved.EncodeUiPrefs());
      REQUIRE(saved.Starred("https://sample.test/star") && saved.EncodeProfile()->find("sample.test/old") != std::string::npos);
    }
}

void WelcomeRoundTrip() {
  namespace fs = std::filesystem;
  char base[] = "/tmp/rooted-test-first-XXXXXX";
  REQUIRE(mkdtemp(base));
  const fs::path path = fs::path(base) / "state";
  REQUIRE(setenv("HOME", base, 1) == 0 && setenv("XDG_STATE_HOME", path.c_str(), 1) == 0);
  const auto dir = path / "rooted-linux-pilot/profile-v1";
  std::string error, raw, colours, prefs, original, palette;
  for (int turn = 0; turn < 6; ++turn) {
    const bool fresh = turn < 3;
    auto store = ProfileStore::Open(error);
    BrowseSession session("en-US");
    REQUIRE(store && store->Read(raw, error) && session.LoadProfile(raw, false));
    REQUIRE(store->ReadAppearance(colours, error) && session.LoadAppearance(colours));
    REQUIRE(store->ReadUiPrefs(prefs, error) && session.LoadUiPrefs(prefs));
    REQUIRE(store->Fresh() == fresh && prefs.empty());
    if (!fresh) {
      REQUIRE(raw == original && colours == palette);
      REQUIRE(session.locale() == "ru-RU" && session.theme() == "light");
      REQUIRE(!session.BeginWelcome(false, store->Fresh(), false));
      if (turn == 5) break;
    }
    REQUIRE(session.BeginWelcome(!fresh, store->Fresh(), false));
    std::ostringstream errors;
    if (turn == 2) {
      REQUIRE(session.WelcomeQuery(R"({"cmd":"welcomeNext","revision":1,"locale":"ru-RU"})", true));
      REQUIRE(session.WelcomeQuery(R"({"cmd":"welcomeDone","revision":2,"theme":"light"})", true));
      REQUIRE(fs::is_empty(dir));
      original = *session.EncodeProfile();
      palette = *session.EncodeAppearance();
      REQUIRE(PendingProfile(session).Commit(*store, errors) && errors.str().empty());
      REQUIRE(!fs::exists(dir / "ui-prefs-v1.json"));
      continue;
    }
    if (turn == 0 || turn == 3) {
      REQUIRE(session.WelcomeQuery(R"({"cmd":"welcomeCancel","revision":1})", true));
    } else {
      REQUIRE(session.WelcomeQuery(R"({"cmd":"welcomeNext","revision":1,"locale":"en-US"})", true));
      session.CancelWelcome();  // closing the window on the theme step
    }
    REQUIRE(session.cancelled_welcome() && !session.pending_welcome());
    REQUIRE(session.locale() == (fresh ? "en-US" : "ru-RU") && !session.appearance_changed());
    REQUIRE(!session.EncodeProfile() && !session.EncodeUiPrefs() && !session.EncodeAppearance());
    REQUIRE(!session.WelcomeQuery(R"({"cmd":"welcomeDone","revision":2,"theme":"light"})", true));
    // Even an accidental commit attempt cannot create or rewrite a profile.
    REQUIRE(!PendingProfile(session).Commit(*store, errors) && !errors.str().empty());
    REQUIRE(fs::is_empty(dir) == fresh);
  }
  fs::remove_all(base);
  std::cout << "PASS first run: cancellation is write-free, completion reopens without a marker\n";
}

void Confirmation() {
  constexpr auto page = S::CloseConfirm;
  REQUIRE(std::string(Document(page)) == "rooted://app/confirm.html");
  REQUIRE(!BrowseTarget("rooted://confirm", "ddg"));
  REQUIRE(!BrowseTarget(Document(page), "ddg"));
  REQUIRE(!BrowseTarget(std::string(Document(page)) + "?ticket=1", "ddg"));
  REQUIRE(CanQuery(page, true, true, false, Document(page), 64, true));
  for (const auto& file : BrowseFiles()) {
    const bool expected = file == "browse.js" || file == "browse.css" ||
                          file == "common.js" || file == "inter-rooted.woff2";
    REQUIRE(bool(AssetMime(page, file)) == expected);
  }
  for (const auto* name : {"confirmPresented", "closeNo", "closeYes"}) {
    const std::string prefix = std::string(R"({"cmd":")") + name + R"(","ticket":)";
    REQUIRE(BrowseCommand(page, prefix + "1}"));
    REQUIRE(BrowseCommand(page, prefix + "2147483647}"));
    for (const auto* bad : {"0}", "-1}", "1.5}", "true}", "null}", "2147483648}",
                            R"("1"})", R"(1,"ticket":1})", R"(1,"id":2})", R"(1,"count":1})",
                            R"(1,"downloads":0})", R"(1,"url":"https://other.test/"})"})
      REQUIRE(!BrowseCommand(page, prefix + bad));
    for (const auto other : {S::Web, S::Chrome, S::NewTab, S::History, S::Bookmarks,
                             S::Suggestions, S::Downloads, S::DownloadCard, S::MainMenu,
                             S::Settings, S::Design, S::PageError}) {
      REQUIRE(!BrowseCommand(other, prefix + "1}"));
      REQUIRE(!CanQuery(other, true, true, false, Document(page), 8));
    }
  }
  for (const auto* cmd : {R"({"cmd":"closeYes"})", R"({"cmd":"closeNo"})",
                          R"({"cmd":"confirmPresented"})", R"({"cmd":"closeWindow"})",
                          R"({"cmd":"errorRetry","ticket":1})", R"({"cmd":"downloadsList"})",
                          R"({"cmd":"closeTab","id":1})", R"({"cmd":"historyList","q":""})",
                          R"({"cmd":"navigate","url":"https://example.test/"})"})
    REQUIRE(!BrowseCommand(page, cmd));
}

void HomeNavigation() {
  const auto back = R"({"cmd":"back","id":8})";
  for (const auto role : {S::Web, S::Chrome, S::NewTab, S::History, S::Bookmarks, S::Suggestions,
                          S::Downloads, S::DownloadCard, S::MainMenu, S::Settings, S::Design,
                          S::PageError, S::CloseConfirm}) {
    REQUIRE(!!BrowseCommand(role, back) == (role == S::Chrome));
    for (auto raw : {R"({"cmd":"home"})", R"({"cmd":"homeUnavailable"})",
                     R"({"cmd":"back"})", R"({"cmd":"back","id":0})",
                     R"({"cmd":"back","id":-1})", R"({"cmd":"back","id":"8"})",
                     R"({"cmd":"back","id":8,"url":"https://example.test/"})"})
      REQUIRE(!BrowseCommand(role, raw));
  }
  const std::string url = "https://example.test/previous?q=home-test";
  const std::string alt = "http://example.test/next";
  WebTab page;
  page.url = url;
  page.surface = S::Web;
  page.secure = true;
  for (const auto method : {"POST", "GET", "PUT", "HEAD"}) {
    for (const bool redirect : {false, true}) {
      for (const bool body : {false, true}) {
        PageErrors requests;
        requests.Begin(8, url, method, body, redirect);
        REQUIRE(!requests.Finish(9, url));
        page.direct_get = requests.Finish(8, url);
        REQUIRE(page.CanGoHome(url, url, url, 200, false) ==
                (std::string(method) == "GET" && !body && !redirect));
        REQUIRE(!requests.Finish(8, url));
      }
    }
  }
  PageErrors overlap;
  overlap.Begin(8, url, "POST", true, false);
  overlap.Begin(8, url, "GET", false, false);
  REQUIRE(!overlap.Finish(8, url) && !overlap.Finish(8, url));
  overlap.Begin(8, alt, "GET", false, false);
  overlap.Fail(8, ERR_CONNECTION_REFUSED, alt);
  REQUIRE(!overlap.Finish(8, alt));
  page.direct_get = true;
  REQUIRE(page.CanGoHome(url, url, url, 200, false));
  REQUIRE(!page.CanGoHome(url, url, url, 200, true));
  for (auto code : {0, 100, 199, 201, 204, 205, 206, 299, 300, 302, 403, 500})
    REQUIRE(!page.CanGoHome(url, url, url, code, false));
  REQUIRE(!page.CanGoHome(alt, url, url, 200, false));
  REQUIRE(!page.CanGoHome(url, alt, url, 200, false));
  REQUIRE(!page.CanGoHome(url, url, alt, 200, false));
  page.loading = true;
  REQUIRE(!page.CanGoHome(url, url, url, 200, false));
  page.loading = false;
  page.failed = true;
  REQUIRE(!page.CanGoHome(url, url, url, 200, false));
  page.failed = false;
  page.secure = false;
  REQUIRE(!page.CanGoHome(url, url, url, 200, false));
  page.url = alt;
  REQUIRE(page.CanGoHome(alt, alt, alt, 200, false));
  for (const auto* address : {"rooted://app/newtab.html", "file:///tmp/test",
                              "https://user:pass@example.test/", "about:blank", "http://invalid:/"}) {
    page.url = address;
    REQUIRE(!page.CanGoHome(address, address, address, 200, false));
    WebTab start;
    start.back = true;
    start.previous_get = address;
    REQUIRE(!start.TakeReturn() && start.previous_get.empty() && !start.back);
  }
  BrowseSession normal("en-US");
  REQUIRE(normal.LoadProfile("", true));
  auto isolated = normal.NewPrivateSession();
  TabIds ids;
  for (auto* session : {&normal, isolated.get()}) {
    TabModel model(ids);
    const auto old = model.Open().create;
    model.Created(old);
    REQUIRE(session->Visit(url, "Do not send", 42));
    REQUIRE(session->Visit(alt, "Other site", 47));
    const auto original = normal.EncodeProfile();
    const auto next = model.ReplaceActive(old).create;
    REQUIRE(next && !model.ReplaceActive(old).create);
    std::map<TabId, WebTab> pages;
    auto& start = pages[next];
    start.back = true;
    start.previous_get = url;
    REQUIRE(model.Created(next).defer_close == std::vector<TabId>{old});
    REQUIRE(model.tabs().size() == 1 && model.active() == next);
    const auto snapshot = session->Snapshot(model, pages);
    REQUIRE(snapshot.find("home-test") == std::string::npos);
    const auto state = Parse(snapshot);
    const auto tab = state->GetList("tabs")->GetDictionary(0);
    REQUIRE(tab->GetBool("canBack") && tab->GetString("url") == Document(S::NewTab));
    const auto request = BrowseCommand(S::NewTab, R"({"cmd":"newtabData"})");
    bool changed = false;
    auto cards = session->Query(request, changed, start.previous_get);
    REQUIRE(cards && !changed && cards->find("home-test") == std::string::npos);
    REQUIRE(cards->find("Do not send") == std::string::npos);
    REQUIRE(Parse(*cards)->GetList("top")->GetSize() == 1);
    REQUIRE(Parse(*session->Query(request, changed))->GetList("top")->GetSize() == 2);
    REQUIRE(normal.EncodeProfile() == original && !isolated->EncodeProfile());
    REQUIRE(!start.ForgetReturn(alt) && start.previous_get == url);
    // No automatic request: only the consuming action obtains an address.
    REQUIRE(start.TakeReturn() == url && !start.TakeReturn() && !start.back);
    for (const auto& removed : {url, std::string()}) {
      start.previous_get = url;
      start.back = true;
      REQUIRE(start.ForgetReturn(removed) && !start.back && !start.TakeReturn());
    }
    start.previous_get = url;
    start.back = true;
    start.surface = S::Web;
    REQUIRE(!start.TakeReturn());
    REQUIRE(start.ForgetReturn() && start.back);  // native web history is unrelated
  }
}

void NetworkErrors() {
  using Result = PageErrors::Result;
  constexpr auto page = S::PageError;
  REQUIRE(!BrowseTarget("rooted://error", "ddg"));
  REQUIRE(!BrowseTarget(Document(page), "ddg"));
  REQUIRE(!BrowseTarget(std::string(Document(page)) + "?ticket=1", "ddg"));
  for (const auto& file : BrowseFiles()) {
    const bool expected = file == "browse.js" || file == "browse.css" ||
                          file == "common.js" || file == "inter-rooted.woff2";
    REQUIRE(bool(AssetMime(page, file)) == expected);
  }
  const auto retry = R"({"cmd":"errorRetry","ticket":1})";
  const auto shown = R"({"cmd":"errorPresented","ticket":1})";
  REQUIRE(BrowseCommand(page, retry));
  REQUIRE(BrowseCommand(page, shown));
  REQUIRE(BrowseCommand(page, R"({"cmd":"designGet"})"));
  REQUIRE(BrowseCommand(page, R"({"cmd":"settingsData"})"));
  for (const auto other : {S::Web, S::Chrome, S::NewTab, S::History, S::Bookmarks,
                           S::Suggestions, S::Downloads, S::DownloadCard, S::MainMenu,
                           S::Settings, S::Design}) {
    REQUIRE(!BrowseCommand(other, retry));
    REQUIRE(!BrowseCommand(other, shown));
    REQUIRE(!CanQuery(other, true, true, false, Document(page), 8));
  }
  for (auto cmd : {R"({"cmd":"errorRetry"})", R"({"cmd":"errorRetry","ticket":0})",
                   R"({"cmd":"errorRetry","ticket":1.5})", R"({"cmd":"errorRetry","ticket":true})",
                   R"({"cmd":"errorRetry","ticket":-1})", R"({"cmd":"errorRetry","ticket":"1"})",
                   R"({"cmd":"errorRetry","ticket":1,"ticket":1})",
                   R"({"cmd":"errorRetry","ticket":1,"url":"https://other.test/"})",
                   R"({"cmd":"errorPresented","ticket":1,"id":1})",
                   R"({"cmd":"errorPresented","ticket":1,"method":"GET"})",
                   R"({"cmd":"appearanceSet","k":"theme","v":"light"})",
                   R"({"cmd":"setSetting","k":"uiScale","v":"125"})",
                   R"({"cmd":"navigate","url":"https://example.test/"})",
                   R"({"cmd":"newTab","url":"https://example.test/"})",
                   R"({"cmd":"historyList","q":""})", R"({"cmd":"historyClear"})",
                   R"({"cmd":"bookmarksList","q":""})", R"({"cmd":"downloadsList"})",
                   R"({"cmd":"downloadsToggle"})", R"({"cmd":"newPrivateWindow"})",
                   R"({"cmd":"reload"})", R"({"cmd":"pageError"})"})
    REQUIRE(!BrowseCommand(page, cmd));

  PageErrors cards;
  const std::string a = "http://127.0.0.1:8080/example-path?local-value=sample#fragment";
  const std::string b = "https://other.test/another";
  const auto get = [&](TabId id, const std::string& address) {
    cards.Begin(id, address, "GET", false, false);
  };
  const auto present = [&](TabId tab, int code, const char* kind) {
    const auto msg = cards.Select(tab);
    REQUIRE(msg && msg->find("http") == std::string::npos && msg->find("sample") == std::string::npos);
    auto d = Parse(*msg);
    REQUIRE(d->GetSize() == 4 && d->GetString("type") == "pageError" && d->GetString("kind") == kind);
    REQUIRE(d->GetInt("code") == code && d->GetInt("ticket") > 0);
    REQUIRE(!cards.Select(tab));
    const int ticket = d->GetInt("ticket");
    REQUIRE(!cards.Visible(tab) && !cards.Take(tab, ticket));
    return ticket;
  };
  const std::map<int, const char*> kinds = {
    {-7, "timeout"}, {-100, "connection"}, {-101, "connection"}, {-102, "connection"},
    {-103, "connection"}, {-104, "connection"}, {-105, "dns"}, {-106, "offline"},
    {-109, "connection"}, {-118, "timeout"}, {-324, "connection"}};
  // Closed set: includes all certificate errors, aborted requests, HTTP
  // responses and unknown codes on the denial side of the boundary.
  for (int code = -999; code <= 599; ++code) {
    get(1, a);
    const auto result = cards.Fail(1, code, a);
    if (!kinds.count(code)) {
      REQUIRE(result == (code >= 0 || code == ERR_ABORTED ? Result::Ignore : Result::Browser));
      REQUIRE(!cards.Failed(1) && !cards.Select(1) && !cards.Take(1, 1));
      continue;
    }
    REQUIRE(result == Result::Card && cards.Failed(1));
    int ticket = present(1, code, kinds.at(code));
    REQUIRE(!cards.Acknowledge(1, ticket + 1));
    REQUIRE(cards.Acknowledge(1, ticket) && !cards.Acknowledge(1, ticket));
    REQUIRE(cards.Visible(1) && cards.TicketFor(1) == ticket);
    REQUIRE(!cards.Take(1, ticket - 1));
    REQUIRE(cards.Take(1, ticket) == a);
    REQUIRE(!cards.Visible(1) && !cards.Take(1, ticket));
    REQUIRE(cards.Fail(1, code, a) == Result::Ignore);
  }
  for (const auto method : {"GET", "POST", "HEAD", "PUT", "PATCH", "DELETE", "", "get"})
    for (const bool body : {true, false})
      for (const bool redirect : {true, false}) {
        if (std::string(method) == "GET" && !body && !redirect) continue;
        cards.Begin(1, a, method, body, redirect);
        REQUIRE(cards.Fail(1, ERR_CONNECTION_CLOSED, a) == Result::Browser);
        REQUIRE(!cards.Select(1) && !cards.Failed(1));
      }
  for (const auto target : {"", "file:///tmp/test", "rooted://app/error.html", "about:blank",
                            "https://name@example.test/", "javascript:void(0)"}) {
    get(1, target);
    REQUIRE(cards.Fail(1, ERR_TIMED_OUT, target) == Result::Ignore);
    REQUIRE(!cards.Select(1));
  }
  for (const int id : {-10, 0}) {
    get(id, a);
    REQUIRE(cards.Fail(id, ERR_TIMED_OUT, a) == Result::Ignore);
  }

  // Repeat the actual callback's metadata reads against CEF objects;
  // constructing these in memory does not start a request.
  for (const auto method : {"GET", "POST", "HEAD", "PUT"})
    for (const bool body : {false, true})
      for (const bool redirect : {false, true}) {
        auto request = CefRequest::Create();
        request->SetURL(a);
        if (body) {
          auto data = CefPostData::Create();
          auto element = CefPostDataElement::Create();
          element->SetToBytes(4, "test");
          REQUIRE(data->AddElement(element));
          request->SetPostData(data);
        }
        request->SetMethod(method);
        const auto url = HttpURL(request->GetURL());
        REQUIRE(url && *url == a);
        cards.Begin(1, *url, request->GetMethod(), !!request->GetPostData(), redirect);
        const bool retryable = std::string(method) == "GET" && !body && !redirect;
        REQUIRE(cards.Fail(1, ERR_EMPTY_RESPONSE, a) == (retryable ? Result::Card : Result::Browser));
        cards.Forget(1);
      }

  // Late CEF events after a superseding navigation or a committed load,
  // including an ambiguous second request to the very same URL.
  get(1, a); get(1, b);
  REQUIRE(cards.Fail(1, ERR_CONNECTION_CLOSED, a) == Result::Ignore);
  cards.Finish(1, a);
  REQUIRE(cards.Fail(1, ERR_NAME_NOT_RESOLVED, b) == Result::Card);
  cards.Finish(1, b);  // Chromium can finish its own error document
  REQUIRE(cards.Failed(1));
  int first = present(1, -105, "dns");
  get(1, a);
  REQUIRE(!cards.Acknowledge(1, first) && !cards.Take(1, first));
  cards.Finish(1, a);
  REQUIRE(cards.Fail(1, ERR_CONNECTION_RESET, a) == Result::Ignore);
  get(1, a); get(1, a);
  REQUIRE(cards.Fail(1, ERR_CONNECTION_RESET, a) == Result::Browser);
  REQUIRE(!cards.Select(1));
  cards.Forget(1);
  get(1, a); get(1, b); get(1, a);
  REQUIRE(cards.Fail(1, -105, a) == Result::Browser && !cards.Failed(1));
  REQUIRE(cards.Fail(1, -105, a) == Result::Ignore);
  REQUIRE(cards.Fail(1, -105, b) == Result::Ignore);
  for (int n = 0; n < 100; ++n) get(3, b + std::to_string(n));
  REQUIRE(cards.Fail(3, -105, b + "99") == Result::Browser && !cards.Select(3));
  cards.Forget(3);
  get(1, a); cards.Finish(1, a);  // handoff to the download client
  REQUIRE(cards.Fail(1, ERR_EMPTY_RESPONSE, a) == Result::Ignore);

  // Never rebind a click or a late presentation ack to a different tab.
  get(1, a); get(2, b);
  REQUIRE(cards.Fail(1, -324, a) == Result::Card);
  REQUIRE(!cards.Select(2));
  int old = present(1, -324, "connection");
  REQUIRE(cards.Fail(2, -7, b) == Result::Card);
  int fresh = present(2, -7, "timeout");
  REQUIRE(!cards.Acknowledge(1, old) && !cards.Acknowledge(2, old));
  REQUIRE(cards.Acknowledge(2, fresh));
  REQUIRE(!cards.Take(1, fresh) && !cards.Take(2, old));
  REQUIRE(!cards.Select(-3) && !cards.Visible(2));
  REQUIRE(!cards.Take(2, fresh));
  int back = present(2, -7, "timeout");
  REQUIRE(back > fresh && cards.Acknowledge(2, back));
  REQUIRE(!cards.Take(2, fresh) && cards.Take(2, back) == b);
  int last = present(1, -324, "connection");
  REQUIRE(cards.Acknowledge(1, last));
  PageErrors separate;
  REQUIRE(!separate.Take(1, last));
  cards.Forget(1);
  REQUIRE(!cards.Take(1, last) && !cards.Failed(1));
  REQUIRE(cards.Fail(1, ERR_CONNECTION_REFUSED, a) == Result::Ignore);
}

void Isolation() {
  REQUIRE(!HasOfflineViewInfo(nullptr));
  REQUIRE(!HasOfflineViewInfo(CefDictionaryValue::Create()));
  REQUIRE(HasOfflineViewInfo(OfflineViewInfo()));
  for (const auto page : {S::Chrome, S::NewTab, S::Suggestions, S::History, S::Bookmarks, S::Settings,
                          S::PageError, S::CloseConfirm, S::Welcome, S::Session}) {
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
                            "sessionRestore", "setSetting", "unknown"})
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

void Appearance() {
  REQUIRE(LocalDocument(Document(S::Design)) == S::Design);
  for (auto url : {"rooted://design", "rooted://design/", Document(S::Design)})
    REQUIRE(BrowseTarget(url, "brave") == Document(S::Design));
  for (auto url : {"rooted://design#custom", "rooted://design?file=x", "rooted://app/design.html?x"})
    REQUIRE(!BrowseTarget(url, "brave"));
  for (const auto& file : BrowseFiles())
    REQUIRE(!!AssetMime(S::Design, file) == !!AssetMime(S::Settings, file));
  REQUIRE(CanQuery(S::Design, true, true, false, Document(S::Design), 100));
  REQUIRE(!CanQuery(S::Design, true, false, false, Document(S::Design), 100));
  REQUIRE(!CanQuery(S::Design, false, true, false, Document(S::Design), 100));
  REQUIRE(!CanQuery(S::Design, true, true, false, Document(S::Settings), 100));
  for (auto route : {"settings", "design", "history", "bookmarks", "downloads", "shields"})
    REQUIRE(BrowseCommand(S::Design, std::string(R"({"cmd":"navigate","url":"rooted://)") +
                                  route + R"("})"));
  REQUIRE(BrowseCommand(S::Downloads, R"({"cmd":"navigate","url":"rooted://design"})"));
  REQUIRE(!BrowseCommand(S::DownloadCard, R"({"cmd":"navigate","url":"rooted://design"})"));
  REQUIRE(BrowseCommand(S::Design, R"({"cmd":"sidebarState"})"));
  for (auto bad : {R"({"cmd":"navigate","url":"https://site.test/"})",
                   R"({"cmd":"navigate","url":"rooted://design#custom"})",
                   R"({"cmd":"setSetting","k":"search","v":"brave"})",
                   R"({"cmd":"setSetting","k":"theme","v":"light"})",
                   R"({"cmd":"newWindow"})", R"({"cmd":"historyList","q":""})",
                   R"({"cmd":"bookmarkToggle","url":"https://site.test/","title":"x"})",
                   R"({"cmd":"downloadsList"})", R"({"cmd":"omniboxSources"})"})
    REQUIRE(!BrowseCommand(S::Design, bad));
  const std::string get = R"({"cmd":"designGet"})";
  const std::string reset = R"({"cmd":"appearanceSet","k":"reset","v":"default"})";
  const auto pick = [](const std::string& kind, const std::string& value) {
    return R"({"cmd":"appearanceSet","k":")" + kind + R"(","v":")" + value + R"("})";
  };
  for (auto page : {S::Web, S::Chrome, S::NewTab, S::History, S::Bookmarks, S::Suggestions,
                    S::Downloads, S::DownloadCard, S::MainMenu, S::Settings, S::Design}) {
    const bool writer = page == S::Design || page == S::NewTab;
    REQUIRE(!!BrowseCommand(page, get) == (page != S::Web));
    REQUIRE(!!BrowseCommand(page, pick("theme", "light")) == writer);
    REQUIRE(!!BrowseCommand(page, pick("accent", "ice")) == writer);
    REQUIRE(!!BrowseCommand(page, reset) == writer);
    for (auto bad : {R"({"cmd":"designSet","design":{}})", R"({"cmd":"designReset"})",
                     R"({"cmd":"designProfileSave"})", R"({"cmd":"designGet","extra":1})",
                     R"({"cmd":"appearanceSet","theme":"light","accent":"ice"})",
                     R"({"cmd":"appearanceSet","k":"theme","v":"system","css":""})",
                     R"({"cmd":"appearanceSet","k":"theme","v":"dark","v":"light"})",
                     R"({"cmd":"appearanceSet","k":"accent","v":"custom"})",
                     R"({"cmd":"appearanceSet","k":"theme","v":"mint"})",
                     R"({"cmd":"appearanceSet","k":"accent","v":1})",
                     R"({"cmd":"appearanceSet","k":"reset","v":true})",
                     R"({"cmd":"appearanceSet","k":"layout","v":"top"})"})
      REQUIRE(!BrowseCommand(page, bad));
  }
  for (const auto* lang : {"en-US", "ru-RU"}) {
    BrowseSession normal(lang);
    REQUIRE(normal.LoadProfile("", false));
    const auto before = normal.EncodeProfile();
    REQUIRE(before);
    bool changed = true;
    REQUIRE(!normal.Query(Parse(pick("theme", "custom")), changed) && !changed);
    int revision = 1;
    auto check = [&](Dict data) {
      REQUIRE(data && data->GetSize() == 4 && data->GetString("api") == "rooted.design/v1");
      REQUIRE(data->GetInt("revision") == revision);
      REQUIRE(data->GetDictionary("layout")->GetString("tabsPosition") == "top");
      const auto colors = data->GetDictionary("appearance");
      REQUIRE(colors && colors->GetSize() == 2);
      REQUIRE(colors->GetString("theme") == normal.theme());
      REQUIRE(colors->GetString("accent") == normal.accent());
    };
    check(Ask(normal, S::Design, get));
    auto isolated = normal.NewPrivateSession();
    for (const auto* theme : {"dark", "light", "system"}) {
      const bool alter = normal.theme() != theme;
      revision += alter;
      check(Ask(normal, S::Design, pick("theme", theme), alter));
      for (const auto* accent : {"mint", "ice", "sand", "lilac"}) {
        const bool update = normal.accent() != accent;
        revision += update;
        check(Ask(normal, S::NewTab, pick("accent", accent), update));
        check(Ask(normal, S::Design, pick("accent", accent)));  // no-op
        check(Ask(normal, S::MainMenu, get));
        check(Parse(normal.Settings(true))->GetDictionary("design"));
        REQUIRE(normal.theme() == theme && normal.accent() == accent);
        REQUIRE(normal.EncodeProfile() == before && normal.locale() == lang);
        REQUIRE(isolated->theme() == "dark" && isolated->accent() == "mint");
      }
    }
    auto later = normal.NewPrivateSession();
    Ask(*isolated, S::Design, pick("theme", "light"), true);
    Ask(*isolated, S::NewTab, pick("accent", "sand"), true);
    REQUIRE(!isolated->EncodeProfile() && later->theme() == "dark" && later->accent() == "mint");
    REQUIRE(normal.theme() == "system" && normal.accent() == "lilac");
    BrowseSession reopened(lang);
    REQUIRE(reopened.LoadProfile(*normal.EncodeProfile(), false));
    REQUIRE(reopened.theme() == "dark" && reopened.accent() == "mint");
    ++revision;
    check(Ask(normal, S::NewTab, reset, true));
    REQUIRE(normal.theme() == "dark" && normal.accent() == "mint");
    REQUIRE(isolated->theme() == "light" && isolated->accent() == "sand");
  }
}

void ChromeDockPolicy() {
  const auto set = [](const char* dock) {
    return std::string(R"({"cmd":"tabDockSet","position":")") + dock + R"("})";
  };
  const auto status = [](BrowseSession& session) {
    const auto design = Ask(session, S::Design, R"({"cmd":"designGet"})");
    return design->GetDictionary("layout")->Copy(false);
  };
  const auto* raw = R"({"schema":1,"tabsPosition":"left"})";
  BrowseSession normal("en-US");
  REQUIRE(!normal.LoadChromeDock(raw));
  REQUIRE(normal.LoadProfile("", false) && normal.LoadChromeDock(""));
  REQUIRE(normal.local_chrome_dock() && !normal.chrome_dock_changed());
  REQUIRE(!normal.LoadChromeDock(raw) && !normal.EncodeChromeDock());
  REQUIRE(status(normal)->GetString("tabsPosition") == "top");
  for (auto page : {S::Web, S::Chrome, S::NewTab, S::Settings, S::Suggestions, S::Chat,
                    S::History, S::MainMenu, S::Design}) {
    for (auto dock : {"top", "bottom", "left", "right"})
      REQUIRE(!!BrowseCommand(page, set(dock)) == (page == S::Design));
    for (auto bad : {R"({"cmd":"tabDockSet","position":"top","file":"x"})",
                     R"({"cmd":"tabDockSet","position":"top","position":"left"})",
                     R"({"cmd":"tabDockSet","position":true})",
                     R"({"cmd":"tabDockSet","position":"top "})",
                     R"({"cmd":"tabDockSet","position":"hidden"})"})
      REQUIRE(!BrowseCommand(page, bad));
  }
  for (auto dock : {"bottom", "left", "right", "top", "left"}) {
    auto before = Ask(normal, S::Design, R"({"cmd":"designGet"})");
    auto data = Ask(normal, S::Design, set(dock), true);
    REQUIRE(data->GetInt("revision") == before->GetInt("revision") + 1);
    REQUIRE(data->GetDictionary("layout")->GetString("tabsPosition") == dock);
    REQUIRE(Ask(normal, S::Design, set(dock))->GetInt("revision") == data->GetInt("revision"));
    auto priv = normal.NewPrivateSession();
    REQUIRE(!priv->local_chrome_dock() && !priv->LoadChromeDock(raw));
    REQUIRE(status(*priv)->GetString("tabsPosition") == "top");
    Ask(*priv, S::Design, set("right"), true);
    REQUIRE(status(*priv)->GetString("tabsPosition") == "right" && !priv->EncodeChromeDock());
    REQUIRE(status(normal)->GetString("tabsPosition") == dock);
  }
  const auto encoded = normal.EncodeChromeDock();
  const auto profile = normal.EncodeProfile();
  REQUIRE(encoded && profile);
  BrowseSession reopened("ru-RU");
  REQUIRE(reopened.LoadProfile(*profile, false) && reopened.LoadChromeDock(*encoded));
  REQUIRE(status(reopened)->GetString("tabsPosition") == "left" && !reopened.EncodeChromeDock());
  for (auto invalid : {R"({"schema":2,"tabsPosition":"left"})", R"({"schema":1,"tabsPosition":"Left"})",
                       R"({"schema":1,"tabsPosition":"left","tabsPosition":"right"})",
                       R"({"schema":1,"tabsPosition":"left","css":"x"})"}) {
    BrowseSession newer("en-US");
    REQUIRE(newer.LoadProfile(*profile, false) && !newer.LoadChromeDock(invalid));
    Ask(newer, S::Design, set("bottom"), true);
    REQUIRE(!newer.local_chrome_dock() && !newer.EncodeChromeDock() &&
            newer.EncodeProfile() == profile);
  }
}

void DesignRecipePolicy() {
  const auto command = [](const std::string& raw) {
    auto request = CefDictionaryValue::Create();
    request->SetString("cmd", "designRecipeApply");
    request->SetString("document", raw);
    return Json(request);
  };
  const auto good = R"({"api":"rooted.design/v1","appearance":{"theme":"light","accent":"ice"},
                        "layout":{"tabsPosition":"right"}})";
  const auto apply = command(good);
  for (auto page : {S::Web, S::NewTab, S::Chrome, S::History, S::Settings, S::Chat, S::Design})
    REQUIRE(!!BrowseCommand(page, apply) == (page == S::Design));
  BrowseSession session("en-US");
  REQUIRE(session.LoadProfile("", false) && session.LoadAppearance("") && session.LoadChromeDock(""));
  const auto original = session.EncodeProfile();
  auto private_window = session.NewPrivateSession();
  const auto data = Ask(session, S::Design, apply, true);
  REQUIRE(data->GetInt("revision") == 2 && session.theme() == "light" && session.accent() == "ice" &&
          session.chrome_dock() == ChromeDock::Right);
  REQUIRE(session.EncodeProfile() == original && session.EncodeAppearance() && session.EncodeChromeDock());
  REQUIRE(private_window->chrome_dock() == ChromeDock::Top && private_window->theme() == "dark");
  for (auto raw : {"", "{}", R"({"api":"rooted.design/v2","appearance":{"theme":"light","accent":"ice"},
                                "layout":{"tabsPosition":"right"}})",
                   R"JSON({"api":"rooted.design/v1","appearance":{"theme":"light","accent":"url(x)"},
                       "layout":{"tabsPosition":"right"}})JSON",
                   R"({"api":"rooted.design/v1","appearance":{"theme":"light","accent":"mint"},
                       "layout":{"tabsPosition":"right","tabsPosition":"left"}})",
                   R"({"api":"rooted.design/v1","appearance":{"theme":"light","accent":"mint","theme":"dark"},
                       "layout":{"tabsPosition":"right"}})",
                   R"({"api":"rooted.design/v1","appearance":{"theme":"light","accent":"mint"},
                       "layout":{"tabsPosition":"right"},"customCSS":"body{}"})",
                   R"({"api":"rooted.design/v1","appearance":{"theme":"light","accent":"mint"},
                       "layout":{"tabsPosition":"right"},"revision":0})"}) {
    const auto rejected = command(raw);
    bool changed = true;
    REQUIRE(!BrowseCommand(S::Design, rejected) &&
            !session.Query(Parse(rejected), changed) && !changed);
  }
  REQUIRE(!BrowseCommand(S::Design, command(std::string(512, ' ') + good)));
  REQUIRE(Ask(session, S::Design, apply)->GetInt("revision") == 2);
  REQUIRE(session.theme() == "light" && session.accent() == "ice" && session.chrome_dock() == ChromeDock::Right);
}

void LastTabSettings() {
  const auto command = [](const std::string& v) {
    return R"({"cmd":"setSetting","k":"lastTabClose","v":")" + v + R"("})";
  };
  for (const auto& key : {"", "yes", "Keep", "stop", "ask", "1", "keep ", "closeWindow"})
    REQUIRE(!BrowseCommand(S::Settings, command(key)));
  for (const auto* raw : {R"({"cmd":"setSetting","k":"lastTabClose","v":1})",
                          R"({"cmd":"setSetting","k":"lastTabClose","v":true})",
                          R"({"cmd":"setSetting","k":"lastTabClose","v":null})",
                          R"({"cmd":"setSetting","k":"lastTabClose","v":"close","v":"keep"})",
                          R"({"cmd":"setSetting","k":"lastTabClose","v":"close","id":2})"})
    REQUIRE(!BrowseCommand(S::Settings, raw));
  for (const auto* lang : {"en-US", "ru-RU"}) {
    BrowseSession normal(lang);
    REQUIRE(normal.LoadProfile("", false) && normal.LoadAppearance(""));
    const auto saved = normal.EncodeProfile();
    REQUIRE(saved && saved->find("lastTabClose") == std::string::npos);
    auto other = normal.NewPrivateSession();
    REQUIRE(normal.last_tab_close() == LastTab::Confirm);
    REQUIRE(other->last_tab_close() == LastTab::Confirm);
    for (const auto& [choice, mode] : std::vector<std::pair<std::string, LastTab>>{
             {"keep", LastTab::Keep}, {"close", LastTab::CloseWindow}, {"confirm", LastTab::Confirm}}) {
      const auto raw = command(choice);
      for (const auto page : {S::Chrome, S::NewTab, S::History, S::Bookmarks, S::Web, S::Suggestions,
                              S::Downloads, S::DownloadCard, S::MainMenu, S::Settings, S::Design,
                              S::PageError, S::CloseConfirm})
        REQUIRE(bool(BrowseCommand(page, raw)) == (page == S::Settings));
      const auto changed = Ask(normal, S::Settings, raw, true);
      REQUIRE(normal.last_tab_close() == mode && changed->GetString("lastTabClose") == choice);
      REQUIRE(Parse(normal.Settings(true))->GetString("lastTabClose") == choice);
      Ask(normal, S::Settings, raw);  // idempotent
      REQUIRE(normal.NewPrivateSession()->last_tab_close() == LastTab::Confirm);
      REQUIRE(other->last_tab_close() == LastTab::Confirm);
      REQUIRE(normal.EncodeProfile() == saved && !normal.appearance_changed());
      BrowseSession restarted(lang);
      REQUIRE(restarted.LoadProfile(*saved, false));
      REQUIRE(restarted.last_tab_close() == LastTab::Confirm);
    }
    Ask(*other, S::Settings, command("close"), true);
    REQUIRE(other->last_tab_close() == LastTab::CloseWindow && !other->EncodeProfile());
    REQUIRE(normal.last_tab_close() == LastTab::Confirm);
    REQUIRE(other->NewPrivateSession()->last_tab_close() == LastTab::Confirm);
  }
}

void InterfaceScale() {
  BrowseSession normal("en-US");
  REQUIRE(normal.LoadProfile("", false) && normal.LoadAppearance(""));
  const auto baseline = normal.EncodeProfile();
  REQUIRE(baseline && !normal.appearance_changed());
  const auto command = [](const std::string& value) {
    return R"({"cmd":"setSetting","k":"uiScale","v":")" + value + R"("})";
  };
  auto private_window = normal.NewPrivateSession();
  for (const auto* v : {"auto", "80", "90", "100", "110", "125", "150", "175", "200"}) {
    for (const auto page : {S::Web, S::Chrome, S::NewTab, S::History, S::Bookmarks, S::Suggestions,
                            S::Downloads, S::DownloadCard, S::MainMenu, S::Settings, S::Design})
      REQUIRE(!!BrowseCommand(page, command(v)) == (page == S::Settings));
    const std::string value = std::string(v) == "100" ? "auto" : v;
    const bool change = normal.ui_scale() != value;
    const auto answer = Ask(normal, S::Settings, command(v), change);
    REQUIRE(answer->GetString("uiScale") == value && normal.ui_scale() == value);
    REQUIRE(Parse(normal.Settings(true))->GetString("uiScale") == value);
    Ask(normal, S::Settings, command(v));  // a repeat must not reflow the workspace
    REQUIRE(private_window->ui_scale() == "auto" && normal.NewPrivateSession()->ui_scale() == "auto");
    REQUIRE(normal.EncodeProfile() == baseline && !normal.appearance_changed());
    REQUIRE(Ask(normal, S::Chrome, R"({"cmd":"omniboxSources"})")->GetString("engine") == "ddg");
  }
  Ask(*private_window, S::Settings, command("110"), true);
  REQUIRE(normal.ui_scale() == "200" && private_window->ui_scale() == "110");
  REQUIRE(private_window->NewPrivateSession()->ui_scale() == "auto");
  REQUIRE(!private_window->EncodeProfile() && !private_window->EncodeAppearance());
  for (const auto* invalid : {"", "0", "AUTO", "+80", "080", "100.0", " 125", "125%", "180", "201"}) {
    REQUIRE(!BrowseCommand(S::Settings, command(invalid)));
    bool changed = true;
    REQUIRE(!normal.Query(Parse(command(invalid)), changed) && !changed);
  }
  for (const auto* bad : {R"({"cmd":"setSetting","k":"uiScale","v":100})",
                          R"({"cmd":"setSetting","k":"uiScale","v":null})",
                          R"({"cmd":"setSetting","k":"uiScale","v":"125","v":"80"})",
                          R"({"cmd":"setSetting","k":"uiScale","v":"125","save":true})"})
    REQUIRE(!BrowseCommand(S::Settings, bad));
  REQUIRE(normal.ui_scale() == "200" && normal.EncodeProfile() == baseline);
  BrowseSession next("en-US");
  REQUIRE(next.LoadProfile(*baseline, false) && next.ui_scale() == "auto");
  Ask(normal, S::Settings, command("100"), true);
  Ask(normal, S::Settings, command("auto"));
  REQUIRE(normal.ui_scale() == "auto" && normal.engine() == "ddg" && normal.show_bar());
}

void Settings() {
  REQUIRE(LocalDocument(Document(S::Settings)) == S::Settings);
  for (auto url : {"rooted://settings", "rooted://settings/", Document(S::Settings)})
    REQUIRE(BrowseTarget(url, "ddg") == Document(S::Settings));
  for (auto url : {"rooted://settings#s-main", "rooted://settings?tab=x", "rooted://app/settings.html?x"})
    REQUIRE(!BrowseTarget(url, "ddg"));
  for (const auto& file : BrowseFiles()) {
    const bool allowed = file == "common.js" || file == "browse.js" || file == "browse.css" ||
                         file == "inter-rooted.woff2";
    REQUIRE(!!AssetMime(S::Settings, file) == allowed);
  }
  constexpr auto locale = R"({"cmd":"setSetting","k":"locale","v":"ru-RU"})";
  constexpr auto search = R"({"cmd":"setSetting","k":"search","v":"brave"})";
  constexpr auto bar = R"({"cmd":"setSetting","k":"showBar","v":"0"})";
  for (auto page : {S::Web, S::Chrome, S::NewTab, S::History, S::Bookmarks, S::Suggestions,
                    S::Downloads, S::DownloadCard, S::MainMenu, S::Settings, S::Design}) {
    REQUIRE(!!BrowseCommand(page, locale) == (page == S::Settings));
    REQUIRE(!!BrowseCommand(page, bar) == (page == S::Settings));
    REQUIRE(!!BrowseCommand(page, search) == (page == S::Chrome || page == S::Settings));
  }
  for (auto route : {"settings", "design", "history", "bookmarks", "downloads", "shields"})
    REQUIRE(BrowseCommand(S::Settings, std::string(R"({"cmd":"navigate","url":"rooted://)") +
                                    route + R"("})"));
  REQUIRE(BrowseCommand(S::Downloads, R"({"cmd":"navigate","url":"rooted://settings"})"));
  REQUIRE(!BrowseCommand(S::DownloadCard, R"({"cmd":"navigate","url":"rooted://settings"})"));
  REQUIRE(BrowseCommand(S::Settings, R"({"cmd":"sidebarState","scroll":10})"));
  for (auto bad : {R"({"cmd":"navigate","url":"https://site.test/"})",
                   R"({"cmd":"navigate","url":"rooted://modules"})",
                   R"({"cmd":"navigate","url":"rooted://settings#s-main"})",
                   R"({"cmd":"newWindow"})", R"({"cmd":"newTab","url":""})",
                   R"({"cmd":"bookmarkRemove","url":"https://site.test/"})",
                   R"({"cmd":"bookmarksList","q":""})", R"({"cmd":"historyList","q":""})",
                   R"({"cmd":"historyClear"})", R"({"cmd":"downloadsList"})",
                   R"({"cmd":"omniboxSources"})", R"({"cmd":"settingsData","locale":"ru-RU"})",
                   R"({"cmd":"setSetting","k":"locale","v":"de-DE"})",
                   R"({"cmd":"setSetting","k":"locale","v":"en-US","v":"ru-RU"})",
                   R"({"cmd":"setSetting","k":"showBar","v":true})",
                   R"({"cmd":"setSetting","k":"showBar","v":"true"})",
                   R"({"cmd":"setSetting","k":"showBar","v":1})",
                   R"({"cmd":"setSetting","k":"search","v":"google","x":1})",
                   R"({"cmd":"setSetting","k":"search","v":"custom"})",
                   R"({"cmd":"setSetting","k":"search","v":["brave"]})",
                   R"({"cmd":"setSetting","k":"localProfile","v":"1"})",
                   R"({"cmd":"setSetting","k":"keepSiteData","v":"1"})",
                   R"({"cmd":"setSetting","k":"downloadAsk","v":"0"})",
                   R"({"cmd":"setSetting","k":"codecGpu","v":"1"})",
                   R"({"cmd":"setSetting","k":"privateWindow","v":"0"})"})
    REQUIRE(!BrowseCommand(S::Settings, bad));

  BrowseSession normal("en-US");
  REQUIRE(normal.LoadProfile("", false));
  const auto private_window = normal.NewPrivateSession();
  const auto isolated = private_window->Settings();
  TabIds ids;
  TabModel first(ids), second(ids);
  std::map<TabId, WebTab> tabs;
  for (auto model : {&first, &second}) {
    const auto id = model->Open().create;
    model->Created(id);
    tabs[id].surface = S::Settings;
    const auto baseline = Parse(normal.Snapshot(*model, tabs));
    REQUIRE(baseline->GetBool("showBar"));
    REQUIRE(baseline->GetList("tabs")->GetDictionary(0)->GetString("title") == "Settings");
  }
  normal.Visit("https://site.test/private-title", "Not a preference", 42);
  const auto saved = Ask(normal, S::Settings, locale, true);
  REQUIRE(saved->GetString("locale") == "ru-RU" && !saved->HasKey("type"));
  Ask(normal, S::Settings, locale);  // no-op: no second broadcast
  Ask(normal, S::Settings, search, true);
  Ask(normal, S::Settings, bar, true);
  const auto update = Parse(normal.Settings(true));
  REQUIRE(update->GetSize() == 13 && update->GetString("type") == "settingsChanged");
  REQUIRE(update->GetType("keepSiteData") == VTYPE_BOOL && !update->GetBool("keepSiteData"));
  BrowseSession persistent("en-US");
  REQUIRE(persistent.LoadProfile("", false, true) && persistent.keep_site_data());
  REQUIRE(Parse(persistent.Settings())->GetBool("keepSiteData"));
  const auto private_child = persistent.NewPrivateSession();
  REQUIRE(!private_child->keep_site_data() && !Parse(private_child->Settings())->GetBool("keepSiteData"));
  REQUIRE(!private_child->LoadProfile("", false, true));
  const auto plain = persistent.EncodeProfile();
  REQUIRE(plain && !Parse(*plain)->HasKey("keepSiteData"));
  BrowseSession temporary("en-US");
  REQUIRE(temporary.LoadProfile(*plain, false) && !temporary.keep_site_data());
  REQUIRE(update->GetType("localTabDock") == VTYPE_BOOL && !update->GetBool("localTabDock"));
  REQUIRE(update->GetString("lastTabClose") == "confirm");
  REQUIRE(update->GetString("uiScale") == "auto");
  REQUIRE(update->GetString("locale") == "ru-RU" && update->GetString("search") == "brave");
  REQUIRE(update->GetString("showBar") == "0" && update->GetBool("localProfile"));
  REQUIRE(!update->GetBool("privateWindow") && !update->HasKey("history") && !update->HasKey("bookmarks"));
  for (auto model : {&first, &second}) {
    const auto current = Parse(normal.Snapshot(*model, tabs));
    REQUIRE(!current->GetBool("showBar"));
    REQUIRE(current->GetList("tabs")->GetDictionary(0)->GetString("title") == "Настройки");
    REQUIRE(Ask(normal, S::Chrome, R"({"cmd":"omniboxSources"})")->GetString("engine") == "brave");
  }
  REQUIRE(private_window->Settings() == isolated);
  const auto profile = normal.EncodeProfile();
  REQUIRE(profile);
  BrowseSession reopened("en-US");
  REQUIRE(reopened.LoadProfile(*profile, false) && reopened.Settings() == normal.Settings());
  Ask(*private_window, S::Settings, R"({"cmd":"setSetting","k":"search","v":"bing"})", true);
  REQUIRE(!private_window->EncodeProfile() && normal.EncodeProfile() == profile);
  for (auto engine : {"google", "ddg", "bing", "brave"}) {
    const auto response = Ask(normal, S::Settings,
        std::string(R"({"cmd":"setSetting","k":"search","v":")") + engine + R"("})", true);
    REQUIRE(response->GetString("search") == engine && normal.engine() == engine);
  }
  normal.ToggleBar();
  REQUIRE(Ask(normal, S::Settings, R"({"cmd":"settingsData"})")->GetString("showBar") == "1");
  const auto current = normal.Settings();
  bool changed = true;
  REQUIRE(!normal.Query(Parse(R"({"cmd":"setSetting","k":"downloadAsk","v":"0"})"), changed));
  REQUIRE(!changed && current == normal.Settings());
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
  REQUIRE(model.Reorder({second, first}));
  const auto reordered = Parse(session.Snapshot(model, tabs));
  REQUIRE(reordered->GetInt("active") == second);
  REQUIRE(reordered->GetList("tabs")->GetDictionary(0)->GetString("title") == live.title);
  REQUIRE(reordered->GetList("tabs")->GetDictionary(1)->GetInt("id") == first);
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

void UiPrefsFormat() {
  const std::string profile = ProfileJson(R"({"u":"https://site.test/h","t":"History","at":55,"n":2})",
                                          R"({"u":"https://site.test/b","t":"Starred"})");
  const auto prefs = [](const std::string& scale, const std::string& mode) {
    return R"({"schema":1,"uiScale":")" + scale + R"(","lastTabClose":")" + mode + R"("})";
  };
  const auto change = [](const std::string& key, const std::string& value) {
    return R"({"cmd":"setSetting","k":")" + key + R"(","v":")" + value + R"("})";
  };
  const auto good = prefs("200", "close");
  BrowseSession temporary("en-US");
  REQUIRE(!temporary.LoadUiPrefs(good) && !temporary.LoadUiPrefs(""));
  Ask(temporary, S::Settings, change("lastTabClose", "keep"), true);
  REQUIRE(!temporary.local_ui_prefs() && !temporary.EncodeUiPrefs());
  for (auto page : {S::Web, S::Chrome, S::NewTab, S::History, S::Bookmarks, S::Suggestions,
                    S::Downloads, S::DownloadCard, S::MainMenu, S::Settings, S::Design,
                    S::PageError, S::CloseConfirm}) {
    REQUIRE(!BrowseCommand(page, R"({"cmd":"loadUiPrefs"})"));
    REQUIRE(!BrowseCommand(page, R"({"cmd":"writeUiPrefs"})"));
    REQUIRE(!BrowseCommand(page, change("localUiPrefs", "1")));
    REQUIRE(!BrowseCommand(page, change("uiScale", "ui-prefs-v1.json")));
  }
  BrowseSession initial("en-US");
  REQUIRE(initial.LoadProfile(profile, false));
  const auto original = initial.EncodeProfile();
  REQUIRE(original && !initial.local_ui_prefs());
  REQUIRE(initial.LoadUiPrefs("") && initial.local_ui_prefs() && !initial.LoadUiPrefs(good));
  REQUIRE(!initial.ui_prefs_changed() && !initial.EncodeUiPrefs());
  Ask(initial, S::Settings, change("uiScale", "100"));
  Ask(initial, S::Settings, change("lastTabClose", "keep"), true);
  REQUIRE(initial.ui_prefs_changed() && initial.EncodeUiPrefs());
  Ask(initial, S::Settings, change("lastTabClose", "confirm"), true);
  REQUIRE(!initial.ui_prefs_changed() && !initial.EncodeUiPrefs());

  for (const auto& scale : std::vector<std::string>{"auto", "80", "90", "100", "110", "125", "150", "175", "200"}) {
    for (const auto& [name, mode] : std::vector<std::pair<std::string, LastTab>>{
             {"confirm", LastTab::Confirm}, {"close", LastTab::CloseWindow}, {"keep", LastTab::Keep}}) {
      BrowseSession loaded("ru-RU");
      REQUIRE(loaded.LoadProfile(*original, false) && loaded.LoadAppearance(""));
      auto raw = prefs(scale, name);
      REQUIRE(loaded.LoadUiPrefs(raw) && loaded.local_ui_prefs() && !loaded.LoadUiPrefs(""));
      const auto expected = scale == "100" ? "auto" : scale;
      REQUIRE(loaded.ui_scale() == expected && loaded.last_tab_close() == mode);
      const auto settings = Parse(loaded.Settings(true));
      REQUIRE(settings->GetBool("localUiPrefs") && settings->GetString("lastTabClose") == name);
      REQUIRE(!loaded.ui_prefs_changed() && !loaded.EncodeUiPrefs());
      const auto isolated = loaded.NewPrivateSession();
      REQUIRE(!isolated->local_ui_prefs() && !isolated->LoadUiPrefs(raw));
      REQUIRE(!Parse(isolated->Settings())->GetBool("localUiPrefs"));
      REQUIRE(isolated->ui_scale() == "auto" && isolated->last_tab_close() == LastTab::Confirm);
      const auto next = name == "close" ? "keep" : "close";
      Ask(loaded, S::Settings, change("lastTabClose", next), true);
      const auto encoded = loaded.EncodeUiPrefs();
      REQUIRE(encoded && encoded->size() <= ProfileStore::kMaxUiPrefsBytes);
      const auto decoded = Parse(*encoded);
      REQUIRE(decoded->GetSize() == 3 && decoded->GetInt("schema") == 1);
      REQUIRE(decoded->GetString("uiScale") == expected && decoded->GetString("lastTabClose") == next);
      REQUIRE(loaded.EncodeProfile() == original && !loaded.EncodeAppearance());
      BrowseSession restarted("en-US");
      REQUIRE(restarted.LoadProfile(*original, false) && restarted.LoadUiPrefs(*encoded));
      REQUIRE(restarted.ui_scale() == expected && restarted.last_tab_close() == loaded.last_tab_close());
      Ask(loaded, S::Settings, change("lastTabClose", name), true);
      REQUIRE(!loaded.ui_prefs_changed() && !loaded.EncodeUiPrefs());
    }
  }
  const std::vector<std::string> malformed{
      " ", "[]", "null", "42", "{}", good + "{}", good + std::string(1, '\0'),
      std::string(1, '\xff') + good, std::string(ProfileStore::kMaxUiPrefsBytes, ' ') + good,
      prefs("101", "close"), prefs("", "close"), prefs("125", "unknown"), prefs("125", "Close"),
      prefs("200", "close "), prefs("80", ""), prefs("80", R"(close\u0000x)"),
      R"({"schema":2,"uiScale":"200","lastTabClose":"close"})",
      R"({"schema":1.0,"uiScale":"200","lastTabClose":"close"})",
      R"({"schema":1,"uiScale":100,"lastTabClose":"close"})",
      R"({"schema":1,"uiScale":"200","lastTabClose":true})",
      R"({"schema":1,"uiScale":"200","lastTabClose":null})",
      R"({"schema":1,"uiScale":"200","lastTabClose":"close","extra":0})",
      R"({"schema":1,"uiScale":"200","lastTabClose":"close","lastTabClose":"close"})",
      R"({"schema":1,"uiScale":"200","lastTabClose":"keep","lastTab\u0043lose":"close"})",
      R"({"schema":1,"uiScale":"80","uiScale":"200","lastTabClose":"close"})",
      R"({"schema":2,"schema":1,"uiScale":"100","lastTabClose":"close"})",
      R"({"schema":1,"uiScale":"200"})", R"({"schema":1,"lastTabClose":"keep"})",
      R"({"schema":1,"theme":"light","accent":"ice"})", *original};
  for (const auto& input : malformed) {
    BrowseSession fallback("en-US");
    REQUIRE(fallback.LoadProfile(*original, false));
    REQUIRE(!fallback.LoadUiPrefs(input) && !fallback.LoadUiPrefs(good));
    REQUIRE(!fallback.local_ui_prefs() && fallback.LoadAppearance(""));
    REQUIRE(fallback.ui_scale() == "auto" && fallback.last_tab_close() == LastTab::Confirm);
    REQUIRE(!Parse(fallback.Settings())->GetBool("localUiPrefs"));
    Ask(fallback, S::Settings, change("lastTabClose", "close"), true);
    Ask(fallback, S::Settings, change("uiScale", "150"), true);
    REQUIRE(!fallback.ui_prefs_changed() && !fallback.EncodeUiPrefs());
    REQUIRE(fallback.EncodeProfile() == original && fallback.local_appearance());
  }
}

void AppearanceFormat() {
  const std::string normal = ProfileJson(R"({"u":"https://site.test/s","t":"Saved","at":42,"n":3})",
                                         R"({"u":"https://site.test/b","t":"Starred"})");
  const std::string good = R"({"schema":1,"theme":"system","accent":"ice"})";
  const auto reset = R"({"cmd":"appearanceSet","k":"reset","v":"default"})";
  const auto light = R"({"cmd":"appearanceSet","k":"theme","v":"light"})";
  BrowseSession temporary("en-US");
  REQUIRE(!temporary.LoadAppearance(good) && !temporary.LoadAppearance(""));
  Ask(temporary, S::Design, light, true);
  REQUIRE(!temporary.local_appearance() && !temporary.EncodeAppearance());
  for (auto page : {S::Web, S::Chrome, S::NewTab, S::History, S::Bookmarks, S::Suggestions,
                    S::Downloads, S::DownloadCard, S::MainMenu, S::Settings, S::Design}) {
    REQUIRE(!BrowseCommand(page, R"({"cmd":"loadAppearance"})"));
    REQUIRE(!BrowseCommand(page, R"({"cmd":"writeAppearance"})"));
    REQUIRE(!BrowseCommand(page, R"({"cmd":"setSetting","k":"localAppearance","v":"1"})"));
    REQUIRE(!BrowseCommand(page, R"({"cmd":"appearanceSet","k":"file","v":"appearance-v1.json"})"));
  }
  BrowseSession baseline("en-US");
  REQUIRE(baseline.LoadProfile(normal, false));
  const auto original = baseline.EncodeProfile();
  REQUIRE(original && !baseline.local_appearance());
  REQUIRE(baseline.LoadAppearance("") && baseline.local_appearance());
  REQUIRE(!baseline.LoadAppearance(good) && !baseline.EncodeAppearance());
  REQUIRE(Ask(baseline, S::NewTab, R"({"cmd":"settingsData"})")->GetBool("localAppearance"));
  REQUIRE(Parse(baseline.Settings(true))->GetBool("localAppearance"));
  Ask(baseline, S::NewTab, reset);
  REQUIRE(!baseline.appearance_changed());
  Ask(baseline, S::Design, light, true);
  REQUIRE(baseline.appearance_changed() && baseline.EncodeAppearance());
  Ask(baseline, S::NewTab, reset, true);
  REQUIRE(!baseline.appearance_changed() && !baseline.EncodeAppearance());  // reverted
  for (const std::string theme : {"dark", "light", "system"}) {
    for (const std::string accent : {"mint", "ice", "sand", "lilac"}) {
      BrowseSession loaded("en-US");
      REQUIRE(loaded.LoadProfile(normal, false));
      const auto raw = R"({"theme":")" + theme + R"(","accent":")" + accent + R"(","schema":1})";
      REQUIRE(loaded.LoadAppearance(raw));
      REQUIRE(loaded.local_appearance() && !loaded.appearance_changed() && !loaded.EncodeAppearance());
      REQUIRE(loaded.theme() == theme && loaded.accent() == accent && loaded.EncodeProfile() == original);
      const auto boot = Ask(loaded, S::Chrome, R"({"cmd":"designGet"})");
      REQUIRE(boot->GetInt("revision") == 1 && boot->GetDictionary("appearance")->GetString("theme") == theme);
      const auto isolated = loaded.NewPrivateSession();
      REQUIRE(isolated->theme() == "dark" && isolated->accent() == "mint");
      REQUIRE(!isolated->LoadAppearance(raw) && !isolated->local_appearance());
      REQUIRE(!Parse(isolated->Settings(true))->GetBool("localAppearance"));
      Ask(*isolated, S::Design, light, true);
      REQUIRE(!isolated->EncodeAppearance() && !loaded.appearance_changed());
      Ask(loaded, S::Design, theme == "light" ? R"({"cmd":"appearanceSet","k":"theme","v":"dark"})" :
                                               light, true);
      const auto encoded = loaded.EncodeAppearance();
      REQUIRE(encoded && encoded->size() < ProfileStore::kMaxAppearanceBytes);
      const auto data = Parse(*encoded);
      REQUIRE(data->GetSize() == 3 && data->GetInt("schema") == 1);
      REQUIRE(data->GetString("theme") == loaded.theme() && data->GetString("accent") == accent);
      REQUIRE(!loaded.LoadAppearance(raw) && loaded.EncodeProfile() == original);
      BrowseSession second("en-US");
      REQUIRE(second.LoadProfile(*original, false) && second.LoadAppearance(*encoded));
      REQUIRE(second.theme() == loaded.theme() && second.accent() == accent && !second.EncodeAppearance());
    }
  }
  auto refuse = [&](const std::string& input) {
    BrowseSession bad("en-US");
    REQUIRE(bad.LoadProfile(normal, false) && !bad.LoadAppearance(input));
    REQUIRE(!bad.local_appearance() && !bad.appearance_changed());
    REQUIRE(bad.theme() == "dark" && bad.accent() == "mint");
    Ask(bad, S::NewTab, light, true);
    REQUIRE(!bad.LoadAppearance(good));  // cannot change policy after a selection
    REQUIRE(!bad.EncodeAppearance() && bad.EncodeProfile() == original);
  };
  for (auto input : {" ", "{}", "false", "null", "[]", "{\"schema\":1}",
        R"({"schema":1,"theme":"dark"})",
        R"({"schema":1.0,"theme":"light","accent":"mint"})",
        R"({"schema":2,"theme":"light","accent":"mint"})",
        R"({"schema":"1","theme":"light","accent":"mint"})",
        R"({"schema":1,"theme":"light","accent":"mint","css":""})",
        R"({"schema":1,"theme":"light","accent":"mint","theme":"dark"})",
        R"({"schema":1,"schema":1,"theme":"dark","accent":"mint"})",
        R"({"schema":1,"theme":"dark","accent":"ice","\u0061ccent":"ice"})",
        R"({"schema":1,"theme":"dark","accent":["ice"]})",
        R"({"schema":1,"theme":"custom","accent":"mint"})",
        R"({"schema":1,"theme":"light","accent":"#00ff00"})",
        R"({"schema":1,"theme":"light","accent":"mint\u0000"})"})
    refuse(input);
  refuse(normal);
  refuse(good + '\0');
  refuse(good + std::string(ProfileStore::kMaxAppearanceBytes, ' '));
  refuse(good + std::string(1, static_cast<char>(0xff)));
}

void UiPrefsRoundTrip() {
  namespace fs = std::filesystem;
  char base[] = "/tmp/rooted-test-ui-XXXXXX";
  REQUIRE(mkdtemp(base));
  const fs::path path = fs::path(base) / "state";
  REQUIRE(setenv("HOME", base, 1) == 0 && setenv("XDG_STATE_HOME", path.c_str(), 1) == 0);
  const auto dir = path / "rooted-linux-pilot/profile-v1";
  const auto file = dir / "ui-prefs-v1.json";
  const auto colour_file = dir / "appearance-v1.json";
  const std::string future = R"({"schema":2,"uiScale":"200","lastTabClose":"close"})";
  std::string error, raw, colours, prefs, original, canonical, palette;
  std::ostringstream errors;
  const auto change = [](BrowseSession& session) {
    Ask(session, S::Settings, R"({"cmd":"setSetting","k":"uiScale","v":"200"})", true);
    Ask(session, S::Settings, R"({"cmd":"setSetting","k":"lastTabClose","v":"close"})", true);
    Ask(session, S::Design, R"({"cmd":"appearanceSet","k":"accent","v":"ice"})", true);
  };
  {
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(raw, error) && raw.empty());
    BrowseSession first("en-US");
    REQUIRE(first.LoadProfile(raw, false));
    REQUIRE(store->ReadAppearance(colours, error) && colours.empty() && first.LoadAppearance(colours));
    REQUIRE(store->ReadUiPrefs(prefs, error) && prefs.empty() && first.LoadUiPrefs(prefs));
    first.Visit("https://site.test/history", "Test history", 101);
    Ask(first, S::Chrome, R"({"cmd":"bookmarkToggle","url":"https://site.test/star","title":"Test"})", true);
    original = *first.EncodeProfile();
    REQUIRE(PendingProfile(first).Commit(*store, errors) && errors.str().empty());
    REQUIRE(!fs::exists(file) && !fs::exists(colour_file));
  }
  {
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(raw, error) && raw == original);
    BrowseSession upgraded("ru-RU");
    REQUIRE(upgraded.LoadProfile(raw, false));
    REQUIRE(store->ReadUiPrefs(prefs, error) && prefs.empty() && upgraded.LoadUiPrefs(prefs));
    REQUIRE(store->ReadAppearance(colours, error) && colours.empty() && upgraded.LoadAppearance(colours));
    change(upgraded);
    REQUIRE(upgraded.EncodeProfile() == original && upgraded.EncodeUiPrefs() && upgraded.EncodeAppearance());
    canonical = *upgraded.EncodeUiPrefs();
    palette = *upgraded.EncodeAppearance();
    const PendingProfile pending(upgraded);
    REQUIRE(!fs::exists(file) && !fs::exists(colour_file));
    REQUIRE(pending.Commit(*store, errors) && errors.str().empty());
    REQUIRE(fs::exists(file) && fs::exists(colour_file));
  }
  {
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(raw, error) && raw == original);
    BrowseSession reopened("en-US");
    REQUIRE(reopened.LoadProfile(raw, false) && store->ReadAppearance(colours, error));
    REQUIRE(colours == palette && reopened.LoadAppearance(colours) && reopened.accent() == "ice");
    REQUIRE(store->ReadUiPrefs(prefs, error) && prefs == canonical && reopened.LoadUiPrefs(prefs));
    REQUIRE(reopened.ui_scale() == "200" && reopened.last_tab_close() == LastTab::CloseWindow);
    // Observe only this disposable file, after the normal session has loaded it.
    const int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    const int watch = fd < 0 ? -1 : inotify_add_watch(fd, file.c_str(), IN_OPEN | IN_ACCESS | IN_MODIFY);
    {
      auto isolated = reopened.NewPrivateSession();
      REQUIRE(isolated->ui_scale() == "auto" && isolated->last_tab_close() == LastTab::Confirm);
      REQUIRE(!isolated->local_ui_prefs() && !isolated->local_profile());
      change(*isolated);
      REQUIRE(!isolated->EncodeUiPrefs() && !isolated->EncodeAppearance() && !isolated->EncodeProfile());
    }
    Ask(reopened, S::Settings, R"({"cmd":"setSetting","k":"uiScale","v":"90"})", true);
    Ask(reopened, S::Settings, R"({"cmd":"setSetting","k":"uiScale","v":"200"})", true);
    REQUIRE(!reopened.ui_prefs_changed() && !reopened.EncodeUiPrefs());
    REQUIRE(PendingProfile(reopened).Commit(*store, errors) && errors.str().empty());
    if (watch >= 0) {
      char events[1024];
      REQUIRE(read(fd, events, sizeof(events)) == -1 && errno == EAGAIN);
      std::cout << "PASS private window and unchanged normal exit left the test UI file untouched\n";
    } else {
      std::cout << "SKIP UI inotify observation unavailable\n";
    }
    if (fd >= 0) close(fd);
    REQUIRE(store->WriteUiPrefs(future, error));
  }
  {
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(raw, error) && raw == original);
    BrowseSession fallback("en-US");
    REQUIRE(fallback.LoadProfile(raw, false) && store->ReadUiPrefs(prefs, error));
    REQUIRE(prefs == future && !fallback.LoadUiPrefs(prefs) && !fallback.local_ui_prefs());
    REQUIRE(fallback.ui_scale() == "auto" && fallback.last_tab_close() == LastTab::Confirm);
    REQUIRE(store->ReadAppearance(colours, error) && colours == palette && fallback.LoadAppearance(colours));
    Ask(fallback, S::Settings, R"({"cmd":"setSetting","k":"uiScale","v":"125"})", true);
    Ask(fallback, S::Settings, R"({"cmd":"setSetting","k":"lastTabClose","v":"keep"})", true);
    Ask(fallback, S::Design, R"({"cmd":"appearanceSet","k":"accent","v":"sand"})", true);
    REQUIRE(!fallback.EncodeUiPrefs() && fallback.EncodeProfile() == original && fallback.EncodeAppearance());
    palette = *fallback.EncodeAppearance();
    REQUIRE(PendingProfile(fallback).Commit(*store, errors) && errors.str().empty());
    REQUIRE(store->ReadUiPrefs(prefs, error) && prefs == future);
    REQUIRE(store->ReadAppearance(colours, error) && colours == palette);
  }
  // Withhold exactly one successful read receipt. The matching Write operation
  // must fail; only a failed primary write may suppress both optional writes.
  for (int fail = 0; fail < 3; ++fail) {
    const auto root = fs::path(base) / ("failure-" + std::to_string(fail));
    REQUIRE(setenv("XDG_STATE_HOME", root.c_str(), 1) == 0);
    auto store = ProfileStore::Open(error);
    REQUIRE(store);
    if (fail != 0) {
      REQUIRE(store->Read(raw, error) && raw.empty());
      if (fail != 1) REQUIRE(store->ReadAppearance(colours, error) && colours.empty());
      if (fail != 2) REQUIRE(store->ReadUiPrefs(prefs, error) && prefs.empty());
    }
    BrowseSession both("en-US");
    REQUIRE(both.LoadProfile("", false) && both.LoadAppearance("") && both.LoadUiPrefs(""));
    change(both);
    std::ostringstream diagnostic;
    REQUIRE(!PendingProfile(both).Commit(*store, diagnostic));
    const auto message = diagnostic.str();
    REQUIRE((message.find("Cannot save local browser profile") != std::string::npos) == (fail == 0));
    REQUIRE((message.find("cannot save appearance") != std::string::npos) == (fail == 1));
    REQUIRE((message.find("cannot save UI preferences") != std::string::npos) == (fail == 2));
    REQUIRE(store->Read(raw, error) && store->ReadUiPrefs(prefs, error) && store->ReadAppearance(colours, error));
    REQUIRE(raw == (fail == 0 ? "" : *both.EncodeProfile()));
    REQUIRE(prefs == (fail == 1 ? *both.EncodeUiPrefs() : ""));
    REQUIRE(colours == (fail == 2 ? *both.EncodeAppearance() : ""));
  }
  std::error_code ec;
  fs::remove_all(base, ec);
  REQUIRE(!ec);
}

void AppearanceRoundTrip() {
  namespace fs = std::filesystem;
  char base[] = "/tmp/rooted-test-colours-XXXXXX";
  REQUIRE(mkdtemp(base));
  const fs::path path = fs::path(base) / "state";
  REQUIRE(setenv("HOME", base, 1) == 0 && setenv("XDG_STATE_HOME", path.c_str(), 1) == 0);
  const auto file = path / "rooted-linux-pilot/profile-v1/appearance-v1.json";
  std::string error, raw, colours, original, canonical;
  {
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(raw, error) && raw.empty());
    BrowseSession first("en-US");
    REQUIRE(first.LoadProfile(raw, false));
    REQUIRE(store->ReadAppearance(colours, error) && colours.empty() && first.LoadAppearance(colours));
    first.Visit("https://site.test/history", "Test history", 101);
    Ask(first, S::Chrome, R"({"cmd":"bookmarkToggle","url":"https://site.test/star","title":"Test"})", true);
    original = *first.EncodeProfile();
    REQUIRE(!first.EncodeAppearance() && store->Write(original, error) && !fs::exists(file));
  }
  {
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(raw, error) && raw == original);
    BrowseSession upgraded("ru-RU");
    REQUIRE(upgraded.LoadProfile(raw, false));
    REQUIRE(store->ReadAppearance(colours, error) && colours.empty() && upgraded.LoadAppearance(colours));
    Ask(upgraded, S::Design, R"({"cmd":"appearanceSet","k":"theme","v":"system"})", true);
    Ask(upgraded, S::NewTab, R"({"cmd":"appearanceSet","k":"accent","v":"lilac"})", true);
    REQUIRE(upgraded.EncodeProfile() == original && upgraded.EncodeAppearance());
    canonical = *upgraded.EncodeAppearance();
    REQUIRE(!fs::exists(file));
    REQUIRE(store->Write(original, error) && store->WriteAppearance(canonical, error));
  }
  {
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(raw, error) && raw == original);
    BrowseSession reopened("ru-RU");
    REQUIRE(reopened.LoadProfile(raw, false) && store->ReadAppearance(colours, error));
    REQUIRE(colours == canonical && reopened.LoadAppearance(colours));
    REQUIRE(reopened.theme() == "system" && reopened.accent() == "lilac");
    // Watch only our disposable file, after the ordinary session has loaded it.
    const int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    const int watch = fd < 0 ? -1 : inotify_add_watch(fd, file.c_str(), IN_OPEN | IN_ACCESS | IN_MODIFY);
    {
      auto separate = reopened.NewPrivateSession();
      REQUIRE(separate->theme() == "dark" && separate->accent() == "mint");
      Ask(*separate, S::Design, R"({"cmd":"appearanceSet","k":"theme","v":"light"})", true);
      REQUIRE(!separate->EncodeAppearance() && !separate->EncodeProfile());
    }
    REQUIRE(!reopened.appearance_changed() && !reopened.EncodeAppearance());
    REQUIRE(reopened.EncodeProfile() == original && store->Write(original, error));
    if (watch >= 0) {
      char events[1024];
      REQUIRE(read(fd, events, sizeof(events)) == -1 && errno == EAGAIN);
      std::cout << "PASS private window did not open or modify the test colour file\n";
    } else {
      std::cout << "SKIP inotify observation unavailable\n";
    }
    if (fd >= 0) close(fd);
    REQUIRE(store->WriteAppearance(R"({"schema":2})", error));  // a newer application
  }
  {
    auto store = ProfileStore::Open(error);
    REQUIRE(store && store->Read(raw, error) && raw == original);
    BrowseSession fallback("en-US");
    REQUIRE(fallback.LoadProfile(raw, false) && store->ReadAppearance(colours, error));
    REQUIRE(!fallback.LoadAppearance(colours));
    Ask(fallback, S::Design, R"({"cmd":"appearanceSet","k":"theme","v":"light"})", true);
    REQUIRE(!fallback.EncodeAppearance() && fallback.EncodeProfile() == original);
    fallback.ToggleBar();
    REQUIRE(store->Write(*fallback.EncodeProfile(), error));
    REQUIRE(store->ReadAppearance(colours, error) && colours == R"({"schema":2})");
  }
  std::error_code ec;
  fs::remove_all(base, ec);
  REQUIRE(!ec);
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

void PrivateWindows(const std::string& locale) {
  const auto regular_uri = Document(S::Chrome);
  const auto private_uri = Document(S::Chrome, true);
  REQUIRE(std::string(private_uri) == "rooted://app/index.html?private=1");
  REQUIRE(LocalDocument(private_uri) == S::Chrome);
  REQUIRE(!BrowseTarget(private_uri, "ddg"));
  REQUIRE(CanQuery(S::Chrome, true, true, false, private_uri, 64, true));
  REQUIRE(!CanQuery(S::Chrome, true, true, false, regular_uri, 64, true));
  REQUIRE(!CanQuery(S::Chrome, true, true, false, private_uri, 64));
  REQUIRE(!CanQuery(S::Chrome, false, true, false, private_uri, 64, true));
  REQUIRE(!CanQuery(S::Chrome, true, false, false, private_uri, 64, true));
  REQUIRE(!CanQuery(S::Chrome, true, true, true, private_uri, 64, true));
  REQUIRE(!CanQuery(S::Chrome, true, true, false, std::string(private_uri) + "&x=1", 64, true));
  REQUIRE(!CanQuery(S::Web, true, true, false, private_uri, 64, true));
  REQUIRE(BrowseCommand(S::Chrome, R"({"cmd":"newPrivateWindow"})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"newPrivateWindow","url":"https://example.test/"})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"newWindow","private":true})"));
  for (auto page : {S::NewTab, S::Bookmarks, S::History, S::Suggestions, S::Web}) {
    REQUIRE(!BrowseCommand(page, R"({"cmd":"newWindow"})"));
    REQUIRE(!BrowseCommand(page, R"({"cmd":"newPrivateWindow"})"));
  }

  BrowseSession regular(locale);
  REQUIRE(!regular.private_window() && regular.LoadProfile("", true));
  regular.Visit("https://regular.test/", "Ordinary site", 111);
  Ask(regular, S::Chrome, R"({"cmd":"bookmarkToggle","url":"https://regular.test/","title":"Ordinary"})", true);
  Ask(regular, S::Chrome, R"({"cmd":"setSetting","k":"search","v":"brave"})", true);
  regular.ToggleBar();
  auto before = regular.EncodeProfile();
  REQUIRE(before && before->find("regular.test") != std::string::npos);

  auto separate = regular.NewPrivateSession();
  const auto empty = [&](BrowseSession& s) {
    REQUIRE(s.private_window() && !s.local_profile() && !s.EncodeProfile());
    REQUIRE(!s.LoadProfile(*before, false) && !s.LoadProfile("", true));
    REQUIRE(s.locale() == locale && s.engine() == "ddg" && s.show_bar());
    auto settings = Ask(s, S::Chrome, R"({"cmd":"settingsData"})");
    REQUIRE(settings->GetBool("privateWindow") && !settings->GetBool("localProfile"));
    auto sources = Ask(s, S::Chrome, R"({"cmd":"omniboxSources"})");
    REQUIRE(!sources->GetBool("online") && sources->GetList("history")->GetSize() == 0);
    REQUIRE(sources->GetList("bookmarks")->GetSize() == 0);
    REQUIRE(Ask(s, S::NewTab, R"({"cmd":"newtabData"})")->GetList("top")->GetSize() == 0);
    REQUIRE(!s.Starred("https://regular.test/") && !s.Starred("https://private.test/"));
  };
  empty(*separate);
  separate->Visit("https://private.test/", "Private site", 222);
  Ask(*separate, S::Chrome, R"({"cmd":"bookmarkToggle","url":"https://private.test/","title":"Private"})", true);
  Ask(*separate, S::Chrome, R"({"cmd":"setSetting","k":"search","v":"bing"})", true);
  auto second = separate->NewPrivateSession();
  empty(*second);
  REQUIRE(!separate->EncodeProfile());
  REQUIRE(!separate->Starred("https://regular.test/") && separate->Starred("https://private.test/"));
  REQUIRE(regular.Starred("https://regular.test/") && !regular.Starred("https://private.test/"));
  REQUIRE(regular.EncodeProfile() == before);
  REQUIRE(regular.engine() == "brave" && separate->engine() == "bing" && second->engine() == "ddg");

  TabIds ids;
  TabModel model(ids);
  auto id = model.Open().create;
  model.Created(id);
  std::map<TabId, WebTab> pages;
  pages[id].surface = S::Web;
  pages[id].url = "https://private.test/";
  auto view = Parse(separate->Snapshot(model, pages));
  REQUIRE(view->GetList("tabs")->GetDictionary(0)->GetBool("star"));
  REQUIRE(view->GetList("bookmarks")->GetSize() == 1);
  REQUIRE(view->GetList("bookmarks")->GetDictionary(0)->GetString("u") == "https://private.test/");
  auto history = Ask(*separate, S::History, R"({"cmd":"historyList","q":""})");
  REQUIRE(history->GetList("v")->GetSize() == 1);
  REQUIRE(history->GetList("v")->GetDictionary(0)->GetString("u") == "https://private.test/");
  Ask(*separate, S::History, R"({"cmd":"historyClear"})", true);
  REQUIRE(regular.EncodeProfile() == before);
  std::weak_ptr<BrowseSession> weak = separate;
  separate.reset();
  REQUIRE(weak.expired());
  empty(*regular.NewPrivateSession());
  second.reset();
  REQUIRE(regular.EncodeProfile() == before);
}

void WindowOrder() {
  // One ordinary window, one private and one ordinary sibling. All six
  // different close orders must keep surviving windows alive independently.
  std::array<size_t, 3> order = {0, 1, 2};
  do {
    bool opened = false;
    WindowLifetime tracker(opened);
    const auto ordinary = tracker.Register(false);
    const auto isolated = tracker.Register(true);
    const auto sibling = tracker.Register(false);
    const auto ids = std::array{ordinary, isolated, sibling};
    REQUIRE(tracker.live() == 3);
    tracker.Ready(isolated);
    REQUIRE(!opened);
    tracker.Ready(ordinary);
    REQUIRE(opened);
    tracker.Failed(isolated);
    REQUIRE(opened);
    for (size_t i = 0; i < order.size(); ++i) {
      auto id = ids[order[i]];
      REQUIRE(tracker.Drained(id) == (i == 2));
      REQUIRE(!tracker.Drained(id));
      REQUIRE(tracker.live() == (2 - i));
      tracker.Failed(id);  // stale callback, no longer a live window
      REQUIRE(opened);
    }
  } while (std::next_permutation(order.begin(), order.end()));
  bool opened = false;
  WindowLifetime tracker(opened);
  auto one = tracker.Register(false);
  auto two = tracker.Register(false);
  auto three = tracker.Register(true);
  tracker.Ready(one);
  tracker.Failed(one);
  tracker.Ready(two);
  tracker.Ready(three);
  REQUIRE(!opened && tracker.live() == 3);
  REQUIRE(!tracker.Drained(three) && !tracker.Drained(two) && tracker.Drained(one));
}

// Use the real CEF handler interfaces with deterministic item and picker
// doubles. These classes link only into the test executable. No production
// command or flag accepts a path, URL, grant or picker result.
class TestItem final : public CefDownloadItem {
 public:
  bool valid = true, finished = false, cancelled = false, interrupted = false, paused = false;
  std::uint32_t native = 7;
  std::string url = "https://fixture.test/sample.txt", original, path;
  bool IsValid() override { return valid; }
  bool IsInProgress() override { return !finished && !cancelled && !interrupted; }
  bool IsComplete() override { return finished; }
  bool IsCanceled() override { return cancelled; }
  bool IsInterrupted() override { return interrupted; }
  bool IsPaused() override { return paused; }
  cef_download_interrupt_reason_t GetInterruptReason() override {
    return CEF_DOWNLOAD_INTERRUPT_REASON_NETWORK_TIMEOUT;
  }
  std::int64_t GetCurrentSpeed() override { return 42; }
  int GetPercentComplete() override { return finished ? 100 : 50; }
  std::int64_t GetTotalBytes() override { return 64; }
  std::int64_t GetReceivedBytes() override { return finished ? 64 : 32; }
  CefBaseTime GetStartTime() override { return CefBaseTime(); }
  CefBaseTime GetEndTime() override { return CefBaseTime(); }
  CefString GetFullPath() override { return path; }
  std::uint32_t GetId() override { return native; }
  CefString GetURL() override { return url; }
  CefString GetOriginalUrl() override { return original; }
  CefString GetSuggestedFileName() override { return "sample.txt"; }
  CefString GetContentDisposition() override { return "attachment"; }
  CefString GetMimeType() override { return "text/plain"; }
 private:
  IMPLEMENT_REFCOUNTING(TestItem);
};

class TestDecision final : public CefBeforeDownloadCallback {
 public:
  unsigned count = 0;
  std::string path;
  void Continue(const CefString& download_path, bool show_dialog) override {
    REQUIRE(!show_dialog && !download_path.empty());
    REQUIRE(++count == 1);
    path = download_path;
  }
 private:
  IMPLEMENT_REFCOUNTING(TestDecision);
};

class TestControl final : public CefDownloadItemCallback {
 public:
  unsigned cancel = 0, pause = 0, resume = 0;
  void Cancel() override { ++cancel; }
  void Pause() override { ++pause; }
  void Resume() override { ++resume; }
 private:
  IMPLEMENT_REFCOUNTING(TestControl);
};

void Protection() {
  using T = BrowseShields::Type;
  const std::string url = "https://news.example.com/read?utm_source=test&q=one#section";
  const std::string embedded = "https://ads.test/path/adsbygoogle.js";
  REQUIRE(BrowseTarget("rooted://shields", "ddg") == Document(S::Shields));
  REQUIRE(LocalDocument(Document(S::Shields)) == S::Shields);
  REQUIRE(!BrowseTarget("rooted://shields?site=https://other.test", "ddg"));
  const auto toggle = R"({"cmd":"shieldsToggle"})";
  const auto settings = R"({"cmd":"shieldsSet","key":"ads","scope":"site","value":false,"url":"https://news.example.com"})";
  REQUIRE(BrowseCommand(S::Chrome, toggle) && BrowseCommand(S::Shields, settings));
  for (auto page : {S::Web, S::Settings, S::Chat, S::NewTab, S::Import, S::Design, S::History}) {
    REQUIRE(!BrowseCommand(page, toggle) && !BrowseCommand(page, settings));
  }
  REQUIRE(!BrowseCommand(S::Shields, R"({"cmd":"shieldsSet","key":"ads","scope":"site","value":1,"url":""})"));
  REQUIRE(!BrowseCommand(S::Shields, R"({"cmd":"shieldsSet","key":"script","scope":"site","value":false,"url":""})"));
  REQUIRE(!BrowseCommand(S::Shields, R"({"cmd":"shieldsSet","key":"ads","scope":"site","value":false,"url":"","url":""})"));
  REQUIRE(!BrowseCommand(S::Shields, R"({"cmd":"navigate","url":"https://example.com/"})"));
  BrowseSession normal("en-US");
  REQUIRE(normal.LoadProfile("", false));
  const auto shields = normal.shields();
  REQUIRE(shields->Load("") && !shields->Save());
  REQUIRE(!shields->Before({embedded, "", T::kDocument}, true, "").block);
  REQUIRE(shields->Before({embedded, url, T::kScript}, true, "").block);
  REQUIRE(shields->Before({"https://doubleclick.net/a", url, T::kImage}, true, "").block);
  REQUIRE(!shields->Before({"https://cdn.example.com/site.js", url, T::kScript}, true, "").block);
  REQUIRE(Parse(shields->Badge(url))->GetInt("blocked") == 2);
  const auto clean = shields->Before({url, "", T::kDocument}, true, "https://other.net/from?q=secret");
  REQUIRE(clean.url == "https://news.example.com/read?q=one#section");
  REQUIRE(clean.referrer == "https://other.net/");
  REQUIRE(shields->Before({url, "", T::kDocument}, false, "").url.empty());
  REQUIRE(shields->Before({url, "", T::kXhr}, true, "").url.empty());
  REQUIRE(shields->Before({"https://example.com/#x?utm_source=z", "", T::kDocument}, true, "").url.empty());
  REQUIRE(shields->Set("", "https", true));
  REQUIRE(shields->Before({"http://example.com/", "", T::kDocument}, true, "").url == "https://example.com/");
  REQUIRE(shields->Before({"http://127.0.0.1/", "", T::kDocument}, true, "").url.empty());
  REQUIRE(!shields->Set("host/other", "ads", false));
  REQUIRE(!shields->Set("", "cosmetic", true));
  REQUIRE(shields->Set("news.example.com", "ads", false));
  REQUIRE(!shields->Before({embedded, url, T::kScript}, true, "").block);
  REQUIRE(shields->Before({embedded, "https://another.test", T::kScript}, true, "").block);
  const auto isolated = normal.NewPrivateSession()->shields();
  REQUIRE(Parse(isolated->Badge(url))->GetInt("blocked") == 0);
  REQUIRE(isolated->Before({embedded, url, T::kScript}, true, "").block);
  REQUIRE(!isolated->Save());
  const auto saved = shields->Save();
  REQUIRE(saved && saved->find("/read") == std::string::npos);
  BrowseShields reopened;
  REQUIRE(reopened.Load(*saved) && !reopened.Save());
  REQUIRE(!reopened.Before({embedded, url, T::kScript}, true, "").block);
  REQUIRE(reopened.ResetSite("example.com") && !reopened.ResetSite("example.com"));
  REQUIRE(reopened.Before({embedded, url, T::kScript}, true, "").block);
  reopened.ResetCounters();
  REQUIRE(Parse(reopened.Badge(url))->GetInt("blocked") == 0);
  BrowseShields invalid;
  REQUIRE(!invalid.Load(*saved + "future 1\n") && !invalid.Save());
  REQUIRE(!invalid.Load("v1\nglobal 0\n") && !invalid.Save());
}

void DownloadCommands() {
  REQUIRE(BrowseTarget("rooted://downloads", "ddg") == Document(S::Downloads));
  REQUIRE(!BrowseTarget(Document(S::DownloadCard), "ddg"));
  REQUIRE(AssetMime(S::Downloads, "downloads.js") && AssetMime(S::DownloadCard, "downloads.js"));
  REQUIRE(!AssetMime(S::Downloads, "app.js") && !AssetMime(S::NewTab, "downloads.js"));
  REQUIRE(!AssetMime(S::Web, "downloads.html") && !AssetMime(S::Chrome, "downloads.js"));
  REQUIRE(BrowseCommand(S::Chrome, R"({"cmd":"downloadsToggle","anchor":{"x":10,"y":25,"w":24,"h":24}})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"downloadsToggle","anchor":{"x":1,"x":2,"y":2,"w":1,"h":1}})"));
  REQUIRE(!BrowseCommand(S::Chrome, R"({"cmd":"downloadsToggle","path":"/tmp/ignored"})"));
  REQUIRE(BrowseCommand(S::DownloadCard, R"({"cmd":"downloadsClose"})"));
  REQUIRE(BrowseCommand(S::DownloadCard, R"({"cmd":"popupReady","page":"downloadsPopup"})"));
  REQUIRE(!BrowseCommand(S::DownloadCard, R"({"cmd":"popupReady","page":"shieldsPopup"})"));
  REQUIRE(!BrowseCommand(S::DownloadCard, R"({"cmd":"osrLog","line":"click"})"));
  REQUIRE(!BrowseCommand(S::Downloads, R"({"cmd":"downloadsClose"})"));
  REQUIRE(BrowseCommand(S::DownloadCard, R"({"cmd":"navigate","url":"rooted://downloads"})"));
  REQUIRE(!BrowseCommand(S::DownloadCard, R"({"cmd":"navigate","url":"https://fixture.test/"})"));
  REQUIRE(BrowseCommand(S::Downloads, R"({"cmd":"downloadsClear","deleteFiles":false})"));
  REQUIRE(!BrowseCommand(S::DownloadCard, R"({"cmd":"downloadsClear","deleteFiles":false})"));
  for (auto page : {S::Chrome, S::Downloads, S::DownloadCard, S::NewTab, S::Bookmarks,
                    S::History, S::Suggestions, S::Web, S::Settings, S::Design}) {
    const bool transfer = page == S::Downloads || page == S::DownloadCard;
    REQUIRE(bool(BrowseCommand(page, R"({"cmd":"downloadsList"})")) == transfer);
    REQUIRE(bool(BrowseCommand(page, R"({"cmd":"downloadRemove","id":1,"deleteFile":false})")) == transfer);
    for (const auto* action : {"pause", "resume", "cancel"})
      REQUIRE(bool(BrowseCommand(page, std::string(R"({"cmd":"downloadControl","id":1,"action":")") +
                                         action + "\"}")) == transfer);
    for (const auto* request : {
        R"({"cmd":"downloadControl","id":1,"action":"retry"})",
        R"({"cmd":"downloadControl","id":0,"action":"cancel"})",
        R"({"cmd":"downloadControl","id":1,"action":"cancel","url":"https://fixture.test/"})",
        R"({"cmd":"downloadRemove","id":1,"deleteFile":true})",
        R"({"cmd":"downloadsClear","deleteFiles":true})",
        R"({"cmd":"downloadSaveAs","id":1,"path":"/tmp/file"})",
        R"({"cmd":"openDownload","id":1})", R"({"cmd":"downloadCopyPath","id":1})",
        R"({"cmd":"downloadShowInFolder","id":1})", R"({"cmd":"downloadsOpenFolder"})",
        R"({"cmd":"downloadIcon","id":1,"name":"fixture"})"})
      REQUIRE(!BrowseCommand(page, request));
  }
}

void Downloads() {
  namespace fs = std::filesystem;
  using D = BrowseDownloads;
  char base[] = "/tmp/rooted-browse-files-XXXXXX";
  REQUIRE(mkdtemp(base));
  REQUIRE(setenv("HOME", base, 1) == 0);
  const std::string chosen = std::string(base) + "/chosen.txt";
  const std::string other = std::string(base) + "/other.txt";
  const std::string bytes(64, 'R');
  const auto write = [&](const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    REQUIRE(out && (out << text));
  };
  const auto read = [&](const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  std::vector<std::string> events;
  unsigned reveals = 0;
  auto list = std::make_shared<D>([&](TabId, const std::string& event, bool reveal) {
    REQUIRE(event.find(base) == std::string::npos && event.find("fixture.test") == std::string::npos);
    REQUIRE(Parse(event)->GetString("type") == "download");
    events.push_back(event);
    if (reveal) ++reveals;
  });
  auto separate = std::make_shared<D>(D::Notify{});
  CefRefPtr<TestItem> item = new TestItem();
  CefRefPtr<TestControl> ctl = new TestControl();
  CefRefPtr<TestDecision> answer = new TestDecision();
  D::Dialog picker;
  std::string suggestion;
  const auto choose = [&](const std::string& name, D::Dialog cb) {
    suggestion = name;
    picker = cb;
  };
  const auto list_request = BrowseCommand(S::Downloads, R"({"cmd":"downloadsList"})");
  const auto snapshot = [&] { return Parse(*list->Query(list_request)); };
  const auto control = [&](int id, const std::string& action) {
    auto cmd = BrowseCommand(S::DownloadCard, "{\"cmd\":\"downloadControl\",\"id\":" +
                             std::to_string(id) + ",\"action\":\"" + action + "\"}");
    REQUIRE(cmd);
    return list->Query(cmd).has_value();
  };
  const auto next = [&](int source = 17) {
    ++item->native;
    item->finished = item->paused = item->cancelled = item->interrupted = false;
    item->path.clear();
    answer = new TestDecision();
    ctl = new TestControl();
    REQUIRE(list->Offer(source, item->url, "GET"));
    list->Updated(source, item, ctl);
    REQUIRE(list->Before(source, item, "safe.txt", answer, choose));
    REQUIRE(suggestion == "safe.txt" && picker && !answer->count);
    return Parse(events.back())->GetInt("id");
  };
  REQUIRE(!list->Before(17, item, "file", answer, choose));
  REQUIRE(!list->Offer(0, item->url, "GET"));
  REQUIRE(!list->Offer(-2, item->url, "GET"));
  REQUIRE(!list->Offer(17, item->url, "POST"));
  REQUIRE(!list->Offer(17, "file:///tmp/example", "GET"));
  REQUIRE(!list->Offer(17, "rooted://app/newtab.html", "GET"));
  REQUIRE(!list->Offer(17, "https://id:pw@example.test/", "GET"));
  const auto now = D::Clock::now();
  REQUIRE(list->Offer(17, item->url, "GET", now));
  REQUIRE(list->Busy(17, now) && !list->Busy(18, now));
  REQUIRE(!list->KeepSourceOnClose(17, 2));  // unconsumed offer
  REQUIRE(!list->Busy(17, now + std::chrono::seconds(31)));
  REQUIRE(!list->Before(17, item, "file", answer, choose, now + std::chrono::seconds(31)));
  REQUIRE(list->Offer(17, item->url, "GET"));
  REQUIRE(!list->Before(18, item, "file", answer, choose));
  item->valid = false;
  REQUIRE(!list->Before(17, item, "file", answer, choose));
  item->valid = true;
  item->original = item->url;
  item->url = "file:///tmp/refused";
  REQUIRE(!list->Before(17, item, "file", answer, choose));
  item->url = "https://fixture.test/redirected.txt";
  REQUIRE(!picker && !answer->count && fs::is_empty(base));
  list->Updated(17, item, ctl);  // progress can precede the before-download callback
  REQUIRE(list->Before(17, item, "../server-name.txt", answer, choose));
  REQUIRE(suggestion == "download" && list->Choosing(17) && !list->Choosing(18));
  REQUIRE(!list->Offer(18, item->url, "GET") && !list->Before(17, item, "x", answer, choose));
  REQUIRE(!answer->count && fs::is_empty(base));
  picker->OnFileDialogDismissed({});
  REQUIRE(!list->Choosing(17) && !answer->count && ctl->cancel == 1 && fs::is_empty(base));
  picker->OnFileDialogDismissed({chosen});  // a stale dialog must never save
  REQUIRE(!answer->count && !fs::exists(chosen));
  item->original.clear();
  next();
  picker->OnFileDialogDismissed({chosen, other});
  REQUIRE(!answer->count && ctl->cancel == 1 && fs::is_empty(base));
  next();
  picker->OnFileDialogDismissed({"relative.txt"});
  REQUIRE(!answer->count && ctl->cancel == 1 && fs::is_empty(base));
  next();
  list->Leave(17);
  picker->OnFileDialogDismissed({chosen});
  REQUIRE(!answer->count && ctl->cancel == 1 && fs::is_empty(base));
  int id = next();
  REQUIRE(list->ActiveFor({17}) == std::vector<int>{id});  // still in the chooser
  REQUIRE(list->ActiveFor({18}).empty() && list->ActiveFor({}).empty());
  CloseGate close;
  const auto affected = [&] { return CloseContents{{17}, list->ActiveFor({17})}; };
  const auto last_action = [&](LastTab mode) {
    auto snapshot = affected();
    snapshot.FromTab(mode);
    return LastDecision(17, snapshot);
  };
  const auto protected_source = [&] {
    REQUIRE(list->Busy(17) && !list->Busy(18));
    REQUIRE(!list->KeepSourceOnClose(17, 1));  // last-tab policy instead
    for (const size_t tabs : {2, 3, 12}) {
      REQUIRE(list->KeepSourceOnClose(17, tabs));
      REQUIRE(!list->KeepSourceOnClose(18, tabs));       // neighbour
      REQUIRE(!separate->KeepSourceOnClose(17, tabs));   // isolated workspace
    }
    REQUIRE(last_action(LastTab::Keep) == LastAction::WaitForTransfer);
    REQUIRE(last_action(LastTab::CloseWindow) == LastAction::Ask);
    REQUIRE(last_action(LastTab::Confirm) == LastAction::Ask);
    REQUIRE(list->ActiveFor({17}) == std::vector<int>{id});
  };
  protected_source();  // in the chooser
  REQUIRE(close.Request(affected()) == CloseGate::Action::Show);
  const auto question = close.Present();
  REQUIRE(question && question->count == 1 && question->downloads == 1);
  REQUIRE(close.Presented(question->ticket));
  picker->OnFileDialogDismissed({chosen});
  REQUIRE(answer->count == 1 && !answer->path.empty() && answer->path != chosen);
  REQUIRE(!fs::exists(chosen) && fs::is_directory(fs::path(answer->path).parent_path()));
  REQUIRE(list->Active() == 1 && reveals >= 1);
  protected_source();  // running
  list->Updated(17, item, ctl);
  auto current = snapshot();
  REQUIRE(current->GetList("live")->GetSize() == 1);
  auto live = current->GetList("live")->GetDictionary(0);
  REQUIRE(live->GetInt("id") == id && live->GetString("name") == "chosen.txt");
  REQUIRE(live->GetInt("percent") == 50 && live->GetDouble("received") == 32);
  REQUIRE(!live->HasKey("path") && !live->HasKey("url"));
  REQUIRE(!control(id, "resume") && control(id, "pause") && ctl->pause == 1);
  item->paused = true;
  list->Updated(17, item, ctl);
  REQUIRE(Parse(events.back())->GetString("state") == "paused");
  REQUIRE(list->ActiveFor({18, 17, 17}) == std::vector<int>{id});
  REQUIRE(close.Review(affected()) == CloseGate::Action::Wait && close.visible());
  protected_source();  // paused
  REQUIRE(!control(id, "pause") && control(id, "resume") && ctl->resume == 1);
  item->paused = false;
  write(answer->path, bytes);
  item->finished = true;
  item->path = answer->path;
  list->Updated(18, item, ctl);
  REQUIRE(!fs::exists(chosen) && list->Active() == 1);  // wrong source cannot complete it
  list->Updated(17, item, ctl);
  REQUIRE(list->Active() == 0 && read(chosen) == bytes && !fs::exists(answer->path));
  REQUIRE(affected().transfers.empty());
  REQUIRE(!list->KeepSourceOnClose(17, 2));  // committed
  REQUIRE(last_action(LastTab::Keep) == LastAction::Replace);
  REQUIRE(last_action(LastTab::CloseWindow) == LastAction::Close);
  REQUIRE(last_action(LastTab::Confirm) == LastAction::Ask);
  REQUIRE(!close.Answer(question->ticket, true, affected()));
  REQUIRE(close.Review(affected()) == CloseGate::Action::Cancel);
  REQUIRE(!close.pending());
  REQUIRE(Parse(events.back())->GetString("state") == "complete");
  REQUIRE(!control(id, "cancel") && ctl->cancel == 0);
  REQUIRE(Parse(*separate->Query(list_request))->GetList("d")->GetSize() == 0);
  REQUIRE(!separate->Query(BrowseCommand(S::DownloadCard,
      "{\"cmd\":\"downloadControl\",\"id\":" + std::to_string(id) + ",\"action\":\"cancel\"}")));
  auto forget = BrowseCommand(S::DownloadCard,
      "{\"cmd\":\"downloadRemove\",\"id\":" + std::to_string(id) + ",\"deleteFile\":false}");
  REQUIRE(list->Query(forget) && !list->Query(forget) && read(chosen) == bytes);
  next();
  picker->OnFileDialogDismissed({chosen});
  REQUIRE(!answer->count && ctl->cancel == 1 && read(chosen) == bytes);
  id = next();
  picker->OnFileDialogDismissed({other});
  write(answer->path, "partial");
  REQUIRE(control(id, "cancel") && ctl->cancel == 1 && !fs::exists(answer->path));
  item->finished = true;
  item->path = answer->path;
  list->Updated(17, item, ctl);
  REQUIRE(!fs::exists(other) && list->Active() == 0);
  REQUIRE(!list->KeepSourceOnClose(17, 2));  // explicit cancellation
  next();
  picker->OnFileDialogDismissed({other});
  write(answer->path, "partial");
  item->interrupted = true;
  list->Updated(17, item, ctl);
  REQUIRE(Parse(events.back())->GetString("reason") == "network");
  REQUIRE(!list->KeepSourceOnClose(17, 2));  // interrupted
  REQUIRE(!fs::exists(other) && !fs::exists(answer->path));
  next();
  picker->OnFileDialogDismissed({other});
  write(answer->path, bytes);
  write(other, "existing");
  item->finished = true;
  item->path = answer->path;
  list->Updated(17, item, ctl);
  REQUIRE(Parse(events.back())->GetString("state") == "interrupted");
  REQUIRE(read(other) == "existing" && !fs::exists(answer->path));
  const auto clear = BrowseCommand(S::Downloads, R"({"cmd":"downloadsClear","deleteFiles":false})");
  REQUIRE(list->Query(clear));
  REQUIRE(snapshot()->GetList("d")->GetSize() == 0 && read(chosen) == bytes && read(other) == "existing");
  std::vector<int> first, second;
  for (int i = 1; i <= 4; ++i) {
    (i % 2 == 0 ? second : first).push_back(next(i));
    picker->OnFileDialogDismissed({std::string(base) + "/file-" + std::to_string(i) + ".txt"});
    REQUIRE(answer->count && list->Active() == static_cast<size_t>(i));
  }
  REQUIRE(!list->Offer(5, item->url, "GET"));
  REQUIRE(list->Query(clear) && list->Active() == 4);
  REQUIRE(list->ActiveFor({1, 3}) == first);
  for (const TabId id : {1, 2, 3, 4}) REQUIRE(list->KeepSourceOnClose(id, 5));
  REQUIRE(!list->KeepSourceOnClose(5, 5));
  REQUIRE(list->ActiveFor({4, 2}) == second);
  REQUIRE(list->ActiveFor({17}).empty());
  list->Detach(1);
  list->Detach(3);
  REQUIRE(list->ActiveFor({1, 3}).empty() && list->ActiveFor({4, 2}) == second);
  list->Detach(2);
  list->Detach(4);
  REQUIRE(list->ActiveFor({4, 2}).empty());
  REQUIRE(list->Active() == 0 && !list->Busy(17) && !list->Busy(4));
  for (int i = 0; i < 26; ++i) {
    next();
    picker->OnFileDialogDismissed({});
  }
  REQUIRE(snapshot()->GetList("d")->GetSize() == 24);
  next();
  list.reset();
  picker->OnFileDialogDismissed({std::string(base) + "/stale.txt"});
  REQUIRE(!answer->count && ctl->cancel == 1);
  REQUIRE(std::distance(fs::directory_iterator(base), fs::directory_iterator()) == 2);
  std::error_code ec;
  fs::remove_all(base, ec);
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
    if (!PrepareBrowseFiles(files, argv[2])) return 2;
    if (std::string(argv[3]) == "ai-manual.html" || std::string(argv[3]) == "ai.html") {
      Files panel;
      for (const auto& name : ChatFiles()) {
        std::ifstream in(std::string(argv[1]) + "/" + name, std::ios::binary);
        panel[name] = std::string(std::istreambuf_iterator<char>(in), {});
      }
      const bool manual = std::string(argv[3]) == "ai-manual.html";
      if (!PrepareChatFiles(panel, files, manual)) return 2;
      const auto& html = panel.at("ai.html");
      REQUIRE((html.find("data-rooted-manual=\"1\"") != std::string::npos) == manual);
      REQUIRE((html.find(">OpenAI</span>") != std::string::npos) == manual);
      REQUIRE((html.find("Demo") == std::string::npos) == manual);
      REQUIRE(!files.count("chat_fixture.js") && !files.count("ai.html"));
      REQUIRE(html.find("api.openai.com") == std::string::npos);
      std::cout << html;
      return 0;
    }
    if (!files.count(argv[3])) return 2;
    if (std::string(argv[3]) == "first-run.html") {
      auto copy = files;
      const bool ru = std::string(argv[2]) == "ru-RU";
      REQUIRE(!SetPreparedLocale(copy, "bad"));
      REQUIRE(SetPreparedLocale(copy, ru ? "en-US" : "ru-RU"));
      REQUIRE(copy != files && SetPreparedLocale(copy, argv[2]) && copy == files);
      copy.at("index.html").clear();
      REQUIRE(!SetPreparedLocale(copy, argv[2]));
    }
    std::cout << files.at(argv[3]);
    return 0;
  }
  Routes();
  SearchConfirmation();
  LiveLibrary();
  ChatContract();
  TabMenus();
  ApplicationMenu();
  Settings();
  InterfaceScale();
  LastTabSettings();
  ChromeDockPolicy();
  DesignRecipePolicy();
  REQUIRE(SearchSelectionTarget("  Russian Ё and + plus  ", "ddg") ==
          "https://duckduckgo.com/?q=Russian%20%D0%81%20and%20%2B%20plus");
  REQUIRE(SearchSelectionTarget("https://example.test/x", "ddg") ==
          "https://duckduckgo.com/?q=https%3A%2F%2Fexample.test%2Fx");
  REQUIRE(!SearchSelectionTarget("word", "") && !SearchSelectionTarget(" ", "ddg") &&
          !SearchSelectionTarget("line\nbreak", "ddg") &&
          !SearchSelectionTarget(std::string(513, 'a'), "ddg"));
  HomeNavigation();
  ClearContract();
  ClearSnapshot();
  ClearRoundTrip();
  ImportContract();
  ImportPreview();
  ImportCapacity();
  ImportRoundTrip();
  RestoreContract();
  RestoreFormat();
  RestoreRoundTrip();
  RestoreCloseOrder();
  WelcomeContract();
  WelcomeRoundTrip();
  NetworkErrors();
  Confirmation();
  Appearance();
  Isolation();
  Session("en-US");
  Session("ru-RU");
  ProfileFormat();
  ProfileRoundTrip();
  UiPrefsFormat();
  UiPrefsRoundTrip();
  AppearanceFormat();
  AppearanceRoundTrip();
  PrivateWindows("en-US");
  PrivateWindows("ru-RU");
  WindowOrder();
  Protection();
  DownloadCommands();
  Downloads();
  std::cout << "PASS " << checks << " browse checks (CEF parser, no window or network)\n";
}
