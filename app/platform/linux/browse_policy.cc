#include "browse_policy.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <utility>

#include "../../src/omnibox_policy.h"
#include "bookmark_html.h"
#include "browse_chat.h"
#include "include/cef_parser.h"
#include "profile_store.h"
#include "setup_session.h"
#include "tab_page.h"
#include "ui_scale.h"

namespace rooted::linux_pilot {
namespace {
constexpr char kPrivateStrip[] = "rooted://app/index.html?private=1";
constexpr char kHistory[] = "rooted://app/data.html?tab=history";
constexpr char kBookmarks[] = "rooted://app/data.html?tab=bookmarks";
constexpr char kDownloads[] = "rooted://app/downloads.html";
constexpr char kDownloadCard[] = "rooted://app/downloads-popup.html";
constexpr char kDesign[] = "rooted://app/design.html";
constexpr char kShields[] = "rooted://app/shields.html";
constexpr char kSettings[] = "rooted://app/settings.html";
constexpr char kChat[] = "rooted://app/ai.html";
constexpr char kImport[] = "rooted://app/import.html";
constexpr char kMainMenu[] = "rooted://app/menu.html";
constexpr char kPageError[] = "rooted://app/error.html";
constexpr char kSession[] = "rooted://app/session.html";
constexpr char kWelcome[] = "rooted://app/first-run.html";
constexpr char kCloseConfirm[] = "rooted://app/confirm.html";
constexpr char kPopup[] = "rooted://app/omnibox-popup.html";
constexpr size_t kMaxURL = 8192;
constexpr size_t kHistoryLimit = 500;
constexpr size_t kBookmarkLimit = 200;
constexpr std::int64_t kLastTimestamp = 253402300799;  // 9999-12-31 UTC
const std::map<std::string, std::string> engines = {
    {"ddg", "https://duckduckgo.com/?q="},
    {"google", "https://www.google.com/search?q="},
    {"bing", "https://www.bing.com/search?q="},
    {"brave", "https://search.brave.com/search?q="}};

std::optional<LastTab> DecodeLastTab(const std::string& value) {
  if (value == "confirm") return LastTab::Confirm;
  if (value == "close") return LastTab::CloseWindow;
  if (value == "keep") return LastTab::Keep;
  return std::nullopt;
}

const char* LastTabName(LastTab mode) {
  return mode == LastTab::Keep ? "keep" : mode == LastTab::CloseWindow ? "close" : "confirm";
}

bool ValidSetting(Dict d, bool search_only) {
  if (!d || d->GetSize() != 3 || d->GetType("k") != VTYPE_STRING ||
      d->GetType("v") != VTYPE_STRING) return false;
  const auto key = d->GetString("k");
  const auto value = d->GetString("v");
  if (key == "search") return engines.count(value);
  if (search_only) return false;
  if (key == "uiScale") return UiScale::Valid(value.ToString());
  if (key == "lastTabClose") return DecodeLastTab(value.ToString()).has_value();
  if (key == "locale") return value == "en-US" || value == "ru-RU";
  return key == "showBar" && (value == "0" || value == "1");
}

bool ValidTheme(const std::string& value) {
  return value == "dark" || value == "light" || value == "system";
}

bool ValidAccent(const std::string& value) {
  return value == "mint" || value == "ice" || value == "sand" || value == "lilac";
}

// A change sets one field, never a stale renderer copy of both fields.
// Reset is a single operation. No arbitrary Design API object crosses IPC.
bool ValidAppearance(Dict d) {
  if (!d || d->GetSize() != 3 || d->GetType("k") != VTYPE_STRING ||
      d->GetType("v") != VTYPE_STRING) return false;
  const auto key = d->GetString("k");
  const auto value = d->GetString("v").ToString();
  if (key == "theme") return ValidTheme(value);
  if (key == "accent") return ValidAccent(value);
  return key == "reset" && value == "default";
}

bool Data(Surface page) { return page == Surface::History || page == Surface::Bookmarks; }

bool Once(const std::string& html, const std::string& mark) {
  const auto p = html.find(mark);
  return p != std::string::npos && html.find(mark, p + mark.size()) == std::string::npos;
}

// Reject a different label/action pair, an enabled-by-default button or a
// duplicate ID before wiring either command to a trusted Settings document.
bool DataControls(const std::string& html) {
  constexpr char controls[] =
      R"(<div id="browserDataControls" hidden><h2 data-rl="0:labels.settings.browserData" )"
      R"(id="browser-data" class="section-title">Данные браузера</h2><p id="browserDataHint"></p>)"
      R"(<section class="panel"><button type="button" class="danger-row" id="clearHistory" )"
      R"(aria-describedby="browserDataHint" disabled><span data-icon="trash" aria-hidden="true"></span>)"
      R"(<span data-rl="0:labels.settings.clearBrowsingHistory">Очистить историю посещений</span>)"
      R"(<span data-icon="chevron" aria-hidden="true"></span></button>)"
      R"(<button type="button" class="danger-row" id="clearBookmarks" aria-describedby="browserDataHint" disabled>)"
      R"(<span data-icon="trash" aria-hidden="true"></span><span data-rl="0:labels.settings.deleteAllBookmarks">)"
      R"(Удалить все закладки</span><span data-icon="chevron" aria-hidden="true"></span></button></section>)"
      R"(<p id="browserDataStatus" role="status" hidden></p></div><div id="settingsStatus" role="status" hidden>)";
  if (!Once(html, controls)) return false;
  for (auto id : {"browserDataControls", "browser-data", "browserDataHint",
                  "clearHistory", "clearBookmarks", "browserDataStatus"})
    if (!Once(html, std::string("id=\"") + id + "\"")) return false;
  return true;
}

bool CancelByDefault(const std::string& script) {
  return Once(script, "no.autofocus = true;") &&
         Once(script, "no.onclick = () => finish(false);") &&
         Once(script, "yes.onclick = () => finish(true);") &&
         Once(script, "d.showModal();\n      no.focus();") &&
         Once(script, "d.addEventListener(\"cancel\", (e) => {\n        e.preventDefault();\n        finish(false);");
}

// The installed receipt also checks the exact shared catalogue and layout.
// Reject an unfiltered Windows controller or an extra entry point before
// creating a local view, including when the executable runs out of a build.
bool ImportTemplate(const std::string& html) {
  const auto pos = html.find("<body data-rooted-import=");
  if (pos == std::string::npos || !Once(html, "<body data-rooted-import=")) return false;
  std::string folded = html;
  for (auto& ch : folded) {
    if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    if (ch == '\n' || ch == '\r' || ch == '\t' || ch == '\f') ch = ' ';
  }
  const auto body = html.substr(pos);
  const auto controls = folded.substr(pos);
  const auto count = [](const std::string& text, const std::string& pattern) {
    size_t n = 0;
    for (size_t i = 0; (i = text.find(pattern, i)) != std::string::npos; i += pattern.size()) ++n;
    return n;
  };
  if (count(folded, "<script") != 3 || count(folded, "</script>") != 3 ||
      !Once(html, "<script>// The build passes only this document") ||
      !Once(html, R"(<script src="common.js"></script></head><body )") ||
      !Once(body, R"ROOTED(<script>RootedI18n.mount()</script><i id="rooted-translated" hidden></i></body></html>)ROOTED") ||
      count(controls, " id=") != 10 || count(controls, "<button") != 3 ||
      count(controls, " data-go=") != 6 || count(controls, " href=") != 6 ||
      !Once(body, R"(id="pageTitle")") || !Once(body, R"(id="pageSubtitle")")) return false;
  for (const auto* route : {"settings", "design", "history", "bookmarks", "downloads", "shields"})
    if (!Once(body, std::string("href=\"rooted://") + route + "\" data-go=\"" + route + "\""))
      return false;
  for (const auto* forbidden : {"<input", "<iframe", "<form", "<img", "<object", "<embed",
                                "<textarea", "<select", "<style", "<link", "<svg", "<video", "<audio",
                                " src=", " on", " data-rooted-browse", "javascript:", "cmd:"})
    if (controls.find(forbidden) != std::string::npos) return false;
  return true;
}

// The shared Windows page normally reads a URL from its query string.
// Keep the local document URL fixed and learn just the host from native code.
bool BindShields(std::string& html) {
  const std::string begin = "const siteUrl = (() => {";
  const std::string end = "  function status(text, error) {";
  const std::string update = "state = next;";
  const std::string row = "for (const [key, label, note] of KEYS) {";
  if (!Once(html, R"(<body class="" data-page="shields">)") ||
      !Once(html, R"(id="globalPanel")") || !Once(html, R"(id="sitePanel")") ||
      !Once(html, begin) || !Once(html, end) || html.find(begin) >= html.find(end) ||
      !Once(html, row) || !Once(html, update)) return false;
  html.replace(html.find(begin), html.find(end) - html.find(begin), "let siteUrl = '';\n");
  html.insert(html.find(update), "siteUrl = next.host ? 'https://' + next.host : '';\n");
  // Remove the unsupported option from both panels and exception summaries.
  html.insert(html.find("let siteUrl = '';"),
              "for (let i = KEYS.length - 1; i >= 0; --i) "
              "if (KEYS[i][0] === 'cosmetic') KEYS.splice(i, 1);\n");
  return true;
}

// Reuse ROOTED's existing captured-pointer gesture, edge scrolling, FLIP
// animation and accessible keyboard path. Only the native Win32 drag/drop
// transport is removed from the in-memory copy. Leaving the strip cancels.
bool BindStrip(std::string& js) {
  const std::string shield_start = "function openShieldsPage() {";
  const std::string shield_end = "let badgeRequest = null, badgeOwner = null, lastBadge;";
  if (!Once(js, shield_start) || !Once(js, shield_end) || js.find(shield_start) >= js.find(shield_end))
    return false;
  js.replace(js.find(shield_start), js.find(shield_end) - js.find(shield_start), R"JS(
$("shieldsbtn").onclick = e => { if (e.isTrusted) cmd({cmd:"shieldsToggle"}); };
)JS");
  // No window coordinates or URL reach the diagnostic panel. The native
  // process alone can opt in the initial ordinary strip, never a new window.
  const std::string toggle = R"JS($("aibtn").onclick = () => cmd({cmd:"aiToggle",anchor:anchorOf("aibtn")});)JS";
  if (!Once(js, toggle)) return false;
  js.replace(js.find(toggle), toggle.size(), R"JS($("aibtn").onclick = event => {
  if (!event?.isTrusted || document.documentElement.dataset.chatFixture !== "1") return;
  return cmd({cmd:"aiToggle"});
};)JS");
  // Back on Home is bound to a fresh tab ID, never to a renderer-supplied
  // URL. A queued click from the former tab cannot trigger a later return.
  const std::string back = R"JS($("back").onclick = () => cmd({ cmd: "back" });)JS";
  if (!Once(js, back)) return false;
  js.replace(js.find(back), back.size(), R"JS($("back").onclick = event => {
  const tab = state.tabs.find(t => t.id === state.active);
  if (!event?.isTrusted || !tab?.canBack || !Number.isSafeInteger(tab.id) || tab.id <= 0) return;
  return cmd({cmd:"back",id:tab.id});
};)JS");
  const std::string reconcile =
      "for (const id of closingTabIds) if (!state.tabs.some(t => t.id === id)) closingTabIds.delete(id);";
  const std::string visible =
      "const visible = state.tabs.filter(t => !t._closing && !closingTabIds.has(t.id));";
  const std::string closing = "window.RootedUI.query({cmd:'closeTab',id:t.id})";
  if (!Once(js, reconcile) || !Once(js, visible) || !Once(js, closing)) return false;
  // A successful native reply can mean "kept the download source". Pending
  // IDs debounce repeated requests, not visibility: only a native snapshot
  // may remove a chip. Never slide a neighbour under a second close click.
  js.replace(js.find(visible), visible.size(),
             "const visible = state.tabs.filter(t => !t._closing);");
  js.insert(js.find(closing) + closing.size(),
            ".then(() => closingTabIds.delete(t.id))");
  // Two rapid closes can both see a multi-tab strip. A sole survivor
  // waiting for confirmation must not inherit a stale pending close.
  js.insert(js.find(reconcile), "if (state.tabs.length === 1) closingTabIds.clear();\n    ");
  const std::string native = " if(window.RootedUI.native){\n   ctx.native=true;";
  const std::string after = "\n }\n}\nfunction paintTabDrag(ctx)";
  const std::string detach = "cmd({cmd:'moveTabOut',id:ctx.id,x:Math.round(ctx.screenX),y:Math.round(ctx.screenY)});";
  const std::string click = "cmd({cmd:'activateTab',id:ctx.id});clearTabGesture(ctx);";
  const std::string keyboard = R"JS(cmd({ cmd: "activateTab", id: t.id });)JS";
  const std::string accessible = R"JS(if(e.detail===0)cmd({cmd:"activateTab",id:t.id});)JS";
  if (!Once(js, native) || !Once(js, after) || !Once(js, detach) || !Once(js, click) ||
      !Once(js, "cmd({cmd:'tabContextTarget',id:tab?+tab.dataset.id:0})") ||
      !Once(js, "cmd({cmd:'reorderTabs',order})") ||
      !Once(js, "cmd({cmd:'activateTab',id:ctx.id,focus:false})")) return false;
  const auto begin = js.find(native);
  const auto end = js.find(after);
  if (end <= begin || end - begin > 2048) return false;
  js.erase(begin, end - begin + 3);  // through the Win32 if's closing brace
  if (!Once(js, detach) || !Once(js, click)) return false;
  js.erase(js.find(detach), detach.size());
  // Only an actual click or explicit keyboard activation can redeem a
  // restored tab. Arrow navigation and dragging only highlight the card.
  if (!Once(js, keyboard) || !Once(js, accessible)) return false;
  js.replace(js.find(keyboard), keyboard.size(),
             "if(e.isTrusted&&!e.repeat)cmd({cmd:'activateTab',id:t.id,focus:true});");
  js.replace(js.find(accessible), accessible.size(),
             "if(e.isTrusted&&e.detail===0)cmd({cmd:'activateTab',id:t.id,focus:true});");
  js.replace(js.find(click), click.size(),
             "if(e?.isTrusted)cmd({cmd:'activateTab',id:ctx.id,focus:true});clearTabGesture(ctx);");
  return js.find("cmd:'beginTabDrag'") == std::string::npos &&
         js.find("cmd:'moveTabOut'") == std::string::npos;
}

// Keep the Windows ranking and selection paths. Its asynchronous history
// reply must not pick the provider for an immediate Enter or a click in flight.
bool BindSearch(std::string& js) {
  const std::pair<std::string, std::string> edits[] = {
      {"let engine='ddg',online=false,",
       R"JS(const provider=document.getElementById('browse-engine');
  const confirmed=()=>provider.disabled?'':provider.value;
  let engine=confirmed(),online=false,)JS"},
      {"engine=C.engines[data.engine]?data.engine:'ddg';online=data.online!==false;",
       "online=false;"},
      {"  async function choose(row,newTab=false){",
       R"JS(  provider.addEventListener('rooted-provider',()=>{
    const next=confirmed();
    if(next===engine)return;
    engine=next;++job;pending=null;locked=false;
    if(editing&&!composing&&!escapeClosed){
      applyRows(C.suggest({query:input.value,engine,index:[]}));
      rank();
    }
  });
  let expiredPick=false;
  input.addEventListener('input',()=>{expiredPick=false;});
  input.addEventListener('focus',()=>{expiredPick=false;});
  input.addEventListener('keydown',event=>{
    if(event.key==='ArrowUp'||event.key==='ArrowDown')expiredPick=false;
  });
  addEventListener('rooted-native',({detail})=>{
    if(detail?.type!=='libraryChanged')return;
    // Do not turn Enter on a removed local row into an unintended search.
    if(open&&locked&&['history','bookmark'].includes(rows[selected]?.kind))expiredPick=true;
    // Drop delayed ranking, source replies and the click grace model first.
    ++snapshot;++job;pending=null;locked=false;
    sources={history:[],bookmarks:[]};index=[];worker?.postMessage({type:'clear'});
    if(!editing)return;
    rows=[];open=false;selected=0;++model;a11y();live.textContent='';
    refreshIndex();
    applyRows(C.suggest({query:input.value,engine,index:[]}));
    loadSources();
  });
  async function choose(row,newTab=false){)JS"},
      {"      const fallback=C.suggest({query:input.value,engine,index:[]})[0];",
       R"JS(      if(expiredPick){expiredPick=false;return;}
      const fallback=C.suggest({query:input.value,engine,index:[]})[0];)JS"},
      {"} catch (_) {status='unavailable';rank();}",
       "} catch (_) {if(id!==snapshot||!editing)return;status='unavailable';rank();}"},
      {"    try {await rpc(action);",
       "    if(row.kind==='search')action.engine=engine;\n    try {await rpc(action);"}};
  for (const auto& [marker, replacement] : edits) {
    if (!Once(js, marker)) return false;
    js.replace(js.find(marker), marker.size(), replacement);
  }
  return true;
}

// Reuse the generated controllers and their current search, date and paging
// state. A stale Delete/Remove-star must not toggle an entry back on, and an
// old New Tab reply (including a timeout) cannot replace a fresher snapshot.
bool BindLibrary(std::string& data, std::string& start) {
  const auto replace = [](std::string& text, const std::string& from, const std::string& to) {
    if (!Once(text, from)) return false;
    text.replace(text.find(from), from.size(), to);
    return true;
  };
  return Once(data, "const request = ++sequence,") &&
         Once(data, R"JS(R.json({ cmd: history ? "historyList" : "bookmarksList", q: term }))JS") &&
         replace(data, R"JS(    $("clearbtn").onclick = async () => {)JS",
                 R"JS(    addEventListener("rooted-native", ({detail}) => {
      if (detail?.type !== "libraryChanged") return;
      clearTimeout(timer);
      refresh();
    });
    $("clearbtn").onclick = async () => {)JS") &&
         replace(data, R"JS(await R.query({ cmd: "bookmarkToggle", url: it.u, title: it.t || "" });)JS",
                 R"JS(await R.query({ cmd: stars.has(it.u) ? "bookmarkRemove" : "bookmarkAdd", url: it.u });)JS") &&
         replace(data, R"JS(: { cmd: "bookmarkToggle", url: it.u, title: it.t || "" },)JS",
                 R"JS(: { cmd: "bookmarkRemove", url: it.u },)JS") &&
         replace(start, "      async function loadData() {",
                 R"JS(      let librarySequence = 0;
      addEventListener("rooted-native", ({detail}) => {
        if (detail?.type === "libraryChanged") loadData();
      });
      async function loadData() {
        const request = ++librarySequence;)JS") &&
         replace(start, "const response = await queryNative({ cmd: 'newtabData' });",
                 R"JS(const response = await queryNative({ cmd: 'newtabData' });
          if (request !== librarySequence) return;)JS") &&
         replace(start, "sourceSites = []; dataState = 'error'; renderStats();",
                 R"JS(if (request !== librarySequence) return;
          sourceSites = []; dataState = 'error'; renderStats();)JS");
}

// New Tab keeps its existing picker and local site settings. Only explicit
// colour clicks in browse.js may update the shared session, not every unrelated
// New Tab preference save, and never the Windows all-fields designSet command.
bool BindNewTabAppearance(std::string& html) {
  const std::string save = "window.RootedUI.setAppearance({theme:prefs.theme,accent:prefs.accent});";
  const std::string store = "localStorage.setItem(STORAGE_KEY, JSON.stringify(prefs))";
  const std::string note = R"(<p data-rl="0:labels.newtab.settingsAreSavedOnThisDevice">)";
  if (!Once(html, note) || !Once(html, R"(href="rooted://design")") ||
      !Once(html, save) || !Once(html, store) || !Once(html, R"(id="resetAppearance")") ||
      !Once(html, R"(id="appearanceDialog")")) return false;
  for (const auto* theme : {"dark", "light", "system"})
    if (!Once(html, std::string("data-theme-choice=\"") + theme + "\"")) return false;
  for (const auto* accent : {"mint", "ice", "sand", "lilac"})
    if (!Once(html, std::string("data-accent-choice=\"") + accent + "\"")) return false;
  const auto end = html.find("</p>", html.find(note));
  if (end == std::string::npos || end - html.find(note) > 512) return false;
  html.replace(html.find(note), end - html.find(note), R"(<p id="designNote">)");
  html.erase(html.find(save), save.size());
  html.replace(html.find(store), store.size(),
               "localStorage.setItem(STORAGE_KEY, JSON.stringify({...prefs,theme:undefined,accent:undefined}))");
  return true;
}

// Filter the generated menu itself, not just its paint. The Windows
// ArrowUp/Down handler must not focus an unavailable or invisible action.
bool BindMainMenu(std::string& html) {
  const std::string row = R"(<button class="menu-item" type="button" data-act=")";
  const std::string footer = R"(<footer class="menu-footer">)";
  const std::string logger = R"(["menu", "confirm", "downloadsPopup", "shieldsPopup", "session"])";
  const std::string keys = R"(const b = [...document.querySelectorAll("[data-act]")],)";
  const std::string ready = R"(queueMicrotask(()=>R.send({cmd:"popupReady",page:"menu"}));)";
  if (!Once(html, R"(id="menuClose")") || !Once(html, R"(class="menu-items")") ||
      !Once(html, ready) || !Once(html, footer) ||
      !Once(html, logger) || !Once(html, keys)) return false;
  // The external Linux bindings follow the generated scripts. Avoid a race
  // where popupReady triggers the first focus event before those bindings.
  html.replace(html.find(ready), ready.size(),
               R"(addEventListener("DOMContentLoaded",()=>R.send({cmd:"popupReady",page:"menu"}),{once:true});)");
  html.replace(html.find(logger), logger.size(),
               R"(["confirm", "downloadsPopup", "shieldsPopup", "session"])");
  html.replace(html.find(keys), keys.size(),
               R"ROOTED(const b = [...document.querySelectorAll("[data-act]:not(:disabled)")],)ROOTED");
  const std::set<std::string> supported{
      "newtab", "newwindow", "newprivate", "history", "bookmarks", "downloads", "design", "settings"};
  size_t cursor = html.find(R"(class="menu-items")");
  for (const char* name : {"newtab", "newwindow", "newprivate", "history", "bookmarks",
                            "passwords", "downloads", "automation", "modules", "design",
                            "settings", "clearhistory"}) {
    const std::string marker = row + name + '"';
    const auto at = html.find(row, cursor);
    if (at == std::string::npos || !Once(html, marker) || at != html.find(marker)) return false;
    const auto end = html.find("</button>", at);
    if (end == std::string::npos || end - at > 1024) return false;
    cursor = end + std::string("</button>").size();
    if (!supported.count(name)) {
      html.erase(at, cursor - at);
      cursor = at;
    }
  }
  if (html.find(row, cursor) != std::string::npos || !Once(html, footer + "</footer>"))
    return false;
  html.erase(html.find(footer), footer.size() + std::string("</footer>").size());
  const auto first = html.find(R"(class="menu-items")");
  const auto last = html.find("</nav>", first);
  if (last == std::string::npos) return false;
  size_t count = 0;
  for (auto pos = html.find("data-act=", first); pos < last; pos = html.find("data-act=", pos + 1))
    ++count;
  return count == supported.size();
}

// Bind only the Linux in-memory copy. Keep the shared Windows progress,
// pause/resume, cancel, list and grouping renderer. Fail closed on template
// drift rather than presenting open/copy/delete/retry commands we do not own.
bool BindDownloads(std::string& js, std::string& common) {
  // The Windows OSR diagnostic logger has no counterpart in CEF Views.
  // Both the transfer popup and close prompt use this external common.js.
  const std::string pages = R"(["menu", "confirm", "downloadsPopup", "shieldsPopup", "session"])";
  if (!Once(common, pages)) return false;
  common.replace(common.find(pages), pages.size(),
                 R"(["menu", "shieldsPopup"])");
  for (const auto* marker : {"if(done&&!gone)controls.push(", "if(retry)controls.push(",
                             "if(!popup&&!gone&&(done||active))controls.push("}) {
    if (!Once(js, marker)) return false;
    const auto start = js.find(marker);
    const auto end = js.find('\n', start);
    if (end == std::string::npos || js[end - 1] != ';') return false;
    js.erase(start, end - start);
  }
  const std::pair<std::string, std::string> edits[] = {
      {"view.openable=done&&!gone;", "view.openable=false;"},
      {"tools.append(open,clear);", "tools.append(clear);"},
      {"fileIcon(view,d);", "/* no file-system icon request */"}};
  for (const auto& [from, to] : edits) {
    if (!Once(js, from)) return false;
    js.replace(js.find(from), from.size(), to);
  }
  return true;
}

bool HasControl(const std::string& input) {
  return std::any_of(input.begin(), input.end(), [](unsigned char c) { return c < 32 || c == 127; });
}

// CEF collapses repeated JSON keys. Compare the outer object's member count
// without confusing a colon in an address, escaped title, or nested model.
size_t Members(const std::string& json, bool nested = false) {
  size_t count = 0;
  int depth = 0;
  bool quoted = false;
  for (size_t i = 0; i < json.size(); ++i) {
    const char c = json[i];
    if (quoted && c == '\\') ++i;
    else if (c == '"') quoted = !quoted;
    else if (!quoted && (c == '{' || c == '[')) ++depth;
    else if (!quoted && (c == '}' || c == ']')) --depth;
    else if (!quoted && c == ':' && (depth == 1 || nested)) ++count;
  }
  return count;
}

struct DesignRecipe {
  std::string theme, accent;
  ChromeDock dock;
};

std::optional<DesignRecipe> ParseDesignRecipe(const std::string& input) {
  // Partial, portable Design v1 only: no CSS, geometry, URLs, profile data
  // or actions. Parse the original bytes so there is no duplicate-key ambiguity.
  if (input.empty() || input.size() > 512 || input.find('\0') != std::string::npos ||
      CefString(input).ToString() != input) return std::nullopt;
  const auto json = CefParseJSON(input, JSON_PARSER_RFC);
  if (!json || json->GetType() != VTYPE_DICTIONARY || Members(input, true) != 6) return std::nullopt;
  const auto doc = json->GetDictionary();
  if (doc->GetSize() != 3 || doc->GetType("api") != VTYPE_STRING ||
      doc->GetString("api") != "rooted.design/v1") return std::nullopt;
  const auto colors = doc->GetDictionary("appearance"), layout = doc->GetDictionary("layout");
  if (!colors || colors->GetSize() != 2 || !layout || layout->GetSize() != 1 ||
      colors->GetType("theme") != VTYPE_STRING || colors->GetType("accent") != VTYPE_STRING ||
      layout->GetType("tabsPosition") != VTYPE_STRING) return std::nullopt;
  const auto theme = colors->GetString("theme").ToString();
  const auto accent = colors->GetString("accent").ToString();
  const auto dock = ParseChromeDock(layout->GetString("tabsPosition").ToString());
  if (!ValidTheme(theme) || !ValidAccent(accent) || !dock) return std::nullopt;
  return DesignRecipe{theme, accent, *dock};
}

std::wstring Fold(const std::string& value) {
  auto out = CefString(value).ToWString();
  for (auto& c : out) {
    if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
    if (c >= L'А' && c <= L'Я') c += L'а' - L'А';
    if (c == L'Ё') c = L'ё';
  }
  return out;
}

CefRefPtr<CefListValue> Sites(const std::vector<Site>& sites,
                              const std::string& filter = "", size_t limit = kHistoryLimit) {
  const auto match = Fold(filter);
  auto out = CefListValue::Create();
  for (const auto& site : sites) {
    if (!match.empty() && Fold(site.title + " " + site.url).find(match) == std::wstring::npos)
      continue;
    auto row = CefDictionaryValue::Create();
    row->SetString("u", site.url);
    row->SetString("t", site.title);
    row->SetString("f", "");
    row->SetDouble("at", static_cast<double>(site.at));
    row->SetDouble("n", static_cast<double>(site.visits));
    out->SetDictionary(out->GetSize(), row);
    if (out->GetSize() == limit) break;
  }
  return out;
}

auto Find(std::vector<Site>& sites, const std::string& url) {
  return std::find_if(sites.begin(), sites.end(), [&](const Site& s) { return s.url == url; });
}

// CEF may represent a JSON number as either int32 or double.
bool PositiveInteger(Dict d, const char* key, double maximum, double& value) {
  if (d->GetType(key) == VTYPE_INT) value = d->GetInt(key);
  else if (d->GetType(key) == VTYPE_DOUBLE) value = d->GetDouble(key);
  else return false;
  return std::isfinite(value) && value >= 1 && value <= maximum && std::floor(value) == value;
}

bool DecodeSites(CefRefPtr<CefListValue> rows, bool history, std::vector<Site>& sites) {
  if (!rows || rows->GetSize() > (history ? kHistoryLimit : kBookmarkLimit)) return false;
  std::set<std::string> urls;
  for (size_t i = 0; i < rows->GetSize(); ++i) {
    if (rows->GetType(i) != VTYPE_DICTIONARY) return false;
    const auto row = rows->GetDictionary(i);
    if (!row || row->GetSize() != (history ? 4U : 2U) ||
        row->GetType("u") != VTYPE_STRING || row->GetType("t") != VTYPE_STRING) return false;
    const auto url = row->GetString("u").ToString();
    const auto title = row->GetString("t").ToString();
    // Reject aliases, credentials and internal URLs. Decoding never navigates.
    if (HttpURL(url) != url || !urls.insert(url).second || SafeTitle(title) != title) return false;
    double at = 0, visits = 0;
    if (history && (!PositiveInteger(row, "at", kLastTimestamp, at) ||
                    !PositiveInteger(row, "n", std::numeric_limits<unsigned>::max(), visits)))
      return false;
    sites.push_back({url, title, static_cast<std::int64_t>(at), static_cast<unsigned>(visits)});
  }
  return true;
}

// Do not serialize the broader UI DTO, favicons, open tabs or arbitrary fields.
CefRefPtr<CefListValue> EncodeSites(const std::vector<Site>& sites, bool history) {
  auto rows = CefListValue::Create();
  for (const auto& site : sites) {
    auto row = CefDictionaryValue::Create();
    row->SetString("u", site.url);
    row->SetString("t", site.title);
    if (history) {
      row->SetDouble("at", static_cast<double>(site.at));
      row->SetDouble("n", static_cast<double>(site.visits));
    }
    rows->SetDictionary(rows->GetSize(), row);
  }
  return rows;
}

// The stored spelling is deliberately not a rooted:// URL. A new internal
// route or browser command must never become restorable by accident.
const std::map<std::string, Surface> kSavedLocal = {
    {"history", Surface::History}, {"bookmarks", Surface::Bookmarks},
    {"downloads", Surface::Downloads}, {"settings", Surface::Settings}, {"design", Surface::Design}};

std::string SavedHost(const std::string& url) {
  if (url.find_first_of("?#") != std::string::npos || HttpURL(url) != url) return {};
  CefURLParts parts;
  if (!CefParseURL(url, parts)) return {};
  auto host = CefString(&parts.host).ToString();
  return host.size() <= 253 ? host : std::string();
}

const Site* CurrentVisit(const std::vector<Site>& history, const std::string& url) {
  if (SavedHost(url).empty()) return nullptr;
  const auto it = std::find_if(history.begin(), history.end(),
                               [&](const Site& site) { return site.url == url; });
  return it == history.end() ? nullptr : &*it;
}

std::string PageTitle(Surface page, bool ru) {
  if (page == Surface::Import) return ru ? "Импорт закладок" : "Import bookmarks";
  if (page == Surface::Session) return ru ? "Сохранённая вкладка" : "Saved tab";
  if (page == Surface::Shields) return ru ? "Блокировщик" : "Shields";
  if (page == Surface::Design) return ru ? "Дизайн" : "Design";
  if (page == Surface::Settings) return ru ? "Настройки" : "Settings";
  if (page == Surface::Downloads) return ru ? "Загрузки" : "Downloads";
  if (page == Surface::History) return ru ? "История" : "History";
  if (page == Surface::Bookmarks) return ru ? "Закладки" : "Bookmarks";
  return ru ? "Новая вкладка" : "New tab";
}
}  // namespace

const char* Document(Surface page, bool private_window) {
  switch (page) {
    case Surface::Chrome: return private_window ? kPrivateStrip : kStripUrl;
    case Surface::Suggestions: return kPopup;
    case Surface::Downloads: return kDownloads;
    case Surface::DownloadCard: return kDownloadCard;
    case Surface::MainMenu: return kMainMenu;
    case Surface::PageError: return kPageError;
    case Surface::CloseConfirm: return kCloseConfirm;
    case Surface::Welcome: return private_window ? "" : kWelcome;
    case Surface::Session: return private_window ? "" : kSession;
    case Surface::Design: return kDesign;
    case Surface::Shields: return kShields;
    case Surface::Chat: return private_window ? "" : kChat;
    case Surface::Import: return private_window ? "" : kImport;
    case Surface::Settings: return kSettings;
    case Surface::NewTab: return SetupSession::kHome;
    case Surface::History: return kHistory;
    case Surface::Bookmarks: return kBookmarks;
    case Surface::Web: return "";
  }
  return "";
}

Surface LocalDocument(const std::string& url) {
  if (url == kPrivateStrip) return Surface::Chrome;
  for (auto page : {Surface::Chrome, Surface::NewTab, Surface::History,
                    Surface::Bookmarks, Surface::Suggestions, Surface::Downloads,
                    Surface::DownloadCard, Surface::MainMenu, Surface::PageError, Surface::CloseConfirm,
                    Surface::Settings, Surface::Design, Surface::Shields, Surface::Welcome, Surface::Session, Surface::Import, Surface::Chat})
    if (url == Document(page)) return page;
  return Surface::Web;
}

const std::vector<std::string>& BrowseFiles() {
  static const std::vector<std::string> files = {
      "index.html", "newtab.html", "data.html", "app.css", "app.js", "greeting.js",
      "inter-rooted.woff2", "omnibox-core.js", "omnibox-worker.js", "omnibox.js",
      "omnibox.css", "omnibox-popup.html", "omnibox-popup.js", "common.js",
      "browse.css", "browse.js", "downloads-popup.html", "downloads.html", "downloads.js",
      "menu.html", "settings.html", "design.html", "shields.html", "error.html", "confirm.html", "first-run.html", "session.html", "import.html"};
  return files;
}

const std::vector<std::string>& ChatFiles() {
  static const std::vector<std::string> files = {
      "ai.html", "ai.css", "chat_fixture.css", "chat_fixture.js"};
  return files;
}

bool PrepareChatFiles(Files& chat, const Files& base, bool manual) {
  if (chat.size() != ChatFiles().size() || !base.count("app.css") ||
      !base.count("inter-rooted.woff2")) return false;
  for (const auto& name : ChatFiles())
    if (!chat.count(name) || chat.at(name).empty()) return false;
  auto& page = chat.at("ai.html");
  const auto& script = chat.at("chat_fixture.js");
  const std::string marker = R"(<body class="ai-shell" data-rooted-chat-fixture="1">)";
  const std::string title = "<title>ROOTED · Demo</title>";
  const std::string label = R"(<span id="fixtureLabel">Demo</span>)";
  if (!Once(page, marker) || !Once(page, "<body") || !Once(page, title) || !Once(page, label) ||
      page.find("data-rooted-manual") != std::string::npos ||
      !Once(page, R"(<link rel="stylesheet" href="app.css"><link rel="stylesheet" href="ai.css"><link rel="stylesheet" href="chat_fixture.css"><script src="chat_fixture.js" defer></script>)") ||
      !Once(page, "<script") || !Once(page, "</script>") || !Once(page, "<form") ||
      !Once(page, R"(<form id="composer">)") || !Once(page, "<textarea") ||
      !Once(page, R"(id="prompt" rows="1" disabled spellcheck="false" autocomplete="off" autocapitalize="off" autocorrect="off" maxlength="16000">)") ||
      !Once(page, R"(id="closeAI" type="button" disabled )") ||
      !Once(page, R"(id="send" type="submit" disabled )") ||
      !Once(page, R"(id="stop" type="button" disabled )") ||
      script.rfind("// rooted-chat-fixture-v1\n", 0) != 0 ||
      !Once(script, R"(request({cmd:"chatSubmit", id:ticket, text},)") ||
      !Once(script, R"(request({cmd:"chatStop", id:ticket},)") ||
      !Once(script, R"(request({cmd:"chatClose"},)") ||
      chat.at("ai.css").find(".ai-shell{") == std::string::npos ||
      chat.at("chat_fixture.css").find("body[data-rooted-chat-fixture]") == std::string::npos)
    return false;
  for (auto id : {"aiOrb", "conversation", "closeAI", "stop", "send", "prompt", "activity",
                  "messages", "fixtureLabel", "fixtureHint", "fixtureStatus", "fixtureDescription"})
    if (!Once(page, std::string("id=\"") + id + "\"")) return false;
  for (auto key : {"<input", "<iframe", "<img", "<a ", " style=", " data-rl=", " onclick=",
                   "://", "common.js", "ai.js", "contextAttachments", "configOpen"})
    if (page.find(key) != std::string::npos) return false;
  if (manual) {
    // Bind the opt-in before first paint. A stale echo-only asset must not
    // label an external submission as local, even during initialization.
    if (!Once(script, "// rooted-manual-review-v1") ||
        !Once(script, "document.body?.dataset.rootedManual === \"1\"")) return false;
    page.replace(page.find(title), title.size(), "<title>ROOTED · OpenAI</title>");
    page.replace(page.find(label), label.size(), R"(<span id="fixtureLabel">OpenAI</span>)");
    page.insert(page.find(marker) + marker.size() - 1, R"( data-rooted-manual="1")");
  }
  chat.emplace("app.css", base.at("app.css"));
  chat.emplace("inter-rooted.woff2", base.at("inter-rooted.woff2"));
  return true;
}

const char* AssetMime(Surface page, const std::string& file) {
  if (page == Surface::Web) return nullptr;
  if (file == "inter-rooted.woff2") return "font/woff2";
  if (page == Surface::Chat) {
    if (file == "app.css" || file == "ai.css" || file == "chat_fixture.css") return "text/css";
    return file == "chat_fixture.js" ? "text/javascript" : nullptr;
  }
  if (file == "browse.css" && page != Surface::Suggestions) return "text/css";
  if (file == "browse.js" && page != Surface::Suggestions) return "text/javascript";
  if ((page == Surface::Settings || page == Surface::Design || page == Surface::PageError ||
       page == Surface::CloseConfirm || page == Surface::Welcome || page == Surface::Session ||
       page == Surface::Import) &&
      file == "common.js") return "text/javascript";
  if (page == Surface::NewTab && file == "greeting.js") return "text/javascript";
  if (page == Surface::Downloads || page == Surface::DownloadCard) {
    if (file == "downloads.js") return "text/javascript";
    if (page == Surface::DownloadCard && file == "app.css") return "text/css";
    if (page == Surface::DownloadCard && file == "common.js") return "text/javascript";
    return nullptr;
  }
  if (page != Surface::Chrome && page != Surface::Suggestions) return nullptr;
  if (file == "app.css") return "text/css";
  if (page == Surface::Chrome) {
    if (file == "app.js" || file == "omnibox-core.js" || file == "omnibox.js" ||
        file == "omnibox-worker.js") return "text/javascript";
  } else {
    if (file == "omnibox.css") return "text/css";
    if (file == "common.js" || file == "omnibox-popup.js") return "text/javascript";
  }
  return nullptr;
}

bool PrepareBrowseFiles(Files& files, const std::string& locale) {
  if (locale != "ru-RU" && locale != "en-US") return false;
  for (const auto& name : BrowseFiles())
    if (!files.count(name) || files.at(name).empty()) return false;
  if (files.at("inter-rooted.woff2").compare(0, 4, "wOF2") ||
      files.at("browse.js").find("// rooted-browse-v1\n") != 0 ||
      !Once(files.at("index.html"), R"(id="back")") ||
      !Once(files.at("index.html"), R"(<script src="app.js"></script><script src="omnibox-core.js"></script><script src="omnibox.js"></script>)") ||
      !Once(files.at("index.html"), R"(id="omnibox")") ||
      !Once(files.at("newtab.html"), R"(id="searchForm")") ||
      !Once(files.at("data.html"), R"(id="list")") ||
      !Once(files.at("omnibox-popup.html"), R"(id="suggestion-card")") ||
      !Once(files.at("downloads-popup.html"), R"(<script src="downloads.js"></script>)") ||
      !Once(files.at("downloads.html"), R"(<script src="rooted://app/downloads.js"></script>)") ||
      !Once(files.at("index.html"), R"(id="menubtn")") ||
      !Once(files.at("app.js"), R"(cmd: "menuToggle", anchor: anchorOf("menubtn"))") ||
      !BindStrip(files.at("app.js")) || !BindShields(files.at("shields.html")) ||
      !Once(files.at("browse.js"), R"JS(engine.dispatchEvent(new Event("rooted-provider"));)JS") ||
      !BindSearch(files.at("omnibox.js")) ||
      !DataControls(files.at("settings.html")) || !CancelByDefault(files.at("common.js")) ||
      !CancelByDefault(files.at("data.html")) ||
      !BindLibrary(files.at("data.html"), files.at("newtab.html")) ||
      !BindNewTabAppearance(files.at("newtab.html")) ||
      !Once(files.at("error.html"), R"(<body data-rooted-error="1" class="error-page" data-page="error">)") ||
      !Once(files.at("error.html"), R"(id="errorRetry" type="button" disabled>)") ||
      !Once(files.at("error.html"), R"(id="errorCode")") ||
      !Once(files.at("error.html"), R"(<script src="common.js"></script>)") ||
      files.at("error.html").find(R"(id="errorUrl")") != std::string::npos ||
      files.at("error.html").find(R"(id="errorText")") != std::string::npos ||
      !Once(files.at("confirm.html"), R"(<body data-rooted-confirm="1" class="popup" data-page="confirm">)") ||
      !Once(files.at("confirm.html"), R"(id="count")") ||
      !Once(files.at("confirm.html"), R"(id="downloadsNote" hidden>)") ||
      !Once(files.at("confirm.html"), R"(id="downloads")") ||
      !Once(files.at("confirm.html"), R"(id="no" type="button" disabled>)") ||
      !Once(files.at("confirm.html"), R"(id="yes" type="button" disabled>)") ||
      !Once(files.at("confirm.html"), R"(<script src="common.js"></script>)") ||
      !Once(files.at("first-run.html"), R"(<body data-rooted-first-run="1" class="welcome-page" data-page="welcome">)") ||
      !Once(files.at("first-run.html"), R"(id="welcomeForm")") ||
      !Once(files.at("first-run.html"), R"(id="welcomeChoices")") ||
      !Once(files.at("first-run.html"), R"(id="welcomeThemes")") ||
      !Once(files.at("first-run.html"), R"(id="welcomeNext")") ||
      !Once(files.at("first-run.html"), R"(id="welcomeCancel" hidden>)") ||
      !Once(files.at("first-run.html"), R"(<script src="common.js"></script>)") ||
      files.at("first-run.html").find(R"(id="welcomeImport")") != std::string::npos ||
      files.at("first-run.html").find(R"(src="welcome.js")") != std::string::npos ||
      !Once(files.at("session.html"), R"(<body data-rooted-session="1" class="popup session-sheet session-banner" data-page="session">)") ||
      !Once(files.at("session.html"), R"(id="sessionTitle")") ||
      !Once(files.at("session.html"), R"(id="sessionHint")") ||
      !Once(files.at("session.html"), R"(id="sessionHosts")") ||
      !Once(files.at("session.html"), R"(id="sessionSites")") ||
      !Once(files.at("session.html"), R"(id="count")") ||
      !Once(files.at("session.html"), R"(id="countWord")") ||
      !Once(files.at("session.html"), R"(id="no" type="button" disabled>)") ||
      !Once(files.at("session.html"), R"(id="yes" type="button" disabled>)") ||
      !Once(files.at("session.html"), R"(<script src="common.js"></script>)") ||
      !Once(files.at("settings.html"), R"(<div class="p6-settings-links" id="bookmarkImport" hidden>)") ||
      !Once(files.at("settings.html"), R"(href="rooted://import" data-go="import")") ||
      !Once(files.at("settings.html"), R"(id="bookmarkImportHint")") ||
      !ImportTemplate(files.at("import.html")) ||
      !Once(files.at("import.html"), R"(<body data-rooted-import="1" class="import-page" data-page="import">)") ||
      !Once(files.at("import.html"), R"(id="importSummary")") ||
      !Once(files.at("import.html"), R"(id="importHtml" type="button" disabled>)") ||
      !Once(files.at("import.html"), R"(id="importCancel" type="button" hidden disabled>)") ||
      !Once(files.at("import.html"), R"(id="importStart" type="button" hidden disabled>)") ||
      !Once(files.at("import.html"), R"(id="importNotice")") ||
      !Once(files.at("import.html"), R"(id="importBrowsers")") ||
      !Once(files.at("import.html"), R"(id="importResult")") ||
      !Once(files.at("import.html"), R"(<script src="common.js"></script>)") ||
      files.at("import.html").find(R"(id="importCookieTransfer")") != std::string::npos ||
      files.at("import.html").find(R"(id="importPasswordsCsv")") != std::string::npos ||
      files.at("import.html").find(R"(id="importRefresh")") != std::string::npos ||
      !BindMainMenu(files.at("menu.html")) ||
      !Once(files.at("design.html"), R"(<body data-rooted-design-page="1" class="design-page" data-page="design">)") ||
      !Once(files.at("design.html"), R"(<script src="common.js"></script>)") ||
      !Once(files.at("design.html"), R"(id="baseTheme")") ||
      !Once(files.at("design.html"), R"(id="baseAccent")") ||
      !Once(files.at("design.html"), R"(id="tabsPosition")") ||
      !Once(files.at("design.html"), R"(id="designRecipe")") ||
      !Once(files.at("design.html"), R"(id="recipeRead" type="button" disabled)") ||
      !Once(files.at("design.html"), R"(id="recipeApply" type="button" disabled)") ||
      !Once(files.at("settings.html"), R"(<body data-rooted-settings="1" class="" data-page="settings">)") ||
      !Once(files.at("settings.html"), R"(<script src="common.js"></script>)") ||
      !Once(files.at("settings.html"), R"(id="uiLocale")") ||
      !Once(files.at("settings.html"), R"(id="search")") ||
      !Once(files.at("settings.html"), R"(id="showBar")") ||
      !Once(files.at("settings.html"), R"(id="uiScale")") ||
      !Once(files.at("settings.html"), R"(id="uiScaleHint")") ||
      !Once(files.at("settings.html"), R"(id="uiScaleNote")") ||
      !Once(files.at("settings.html"), R"(id="lastTabClose")") ||
      !Once(files.at("settings.html"), R"(id="lastTabCloseHint")") ||
      !Once(files.at("settings.html"), R"(labels.settings.askBeforeClosingTheWindow" value="confirm")") ||
      !Once(files.at("settings.html"), R"(labels.settings.closeTheWindowImmediately" value="close")") ||
      !Once(files.at("settings.html"), R"(labels.settings.keepANewTabOpen" value="keep")") ||
      !Once(files.at("settings.html"), R"(value="200">200 %</option>)") ||
      !Once(files.at("settings.html"), R"(data-rl="0:labels.settings.matchSystem" value="auto")") ||
      !BindDownloads(files.at("downloads.js"), files.at("common.js")) ||
      !Once(files.at("omnibox-worker.js"), "importScripts('omnibox-core.js');"))
    return false;
  for (const auto* name : {"index.html", "newtab.html", "data.html", "omnibox-popup.html",
                           "downloads.html", "downloads-popup.html", "menu.html", "settings.html", "design.html", "shields.html",
                           "error.html", "confirm.html", "first-run.html", "session.html", "import.html"}) {
    auto& html = files.at(name);
    const std::string tag = R"(<html lang="ru")";
    const auto pos = html.find(tag);
    if (!Once(html, tag) || pos > 32 || html.find("data-rooted-browse") != std::string::npos ||
        !Once(html, "</head>") || !Once(html, "</body>")) return false;
    html.replace(pos, tag.size(), "<html lang=\"" + locale + "\" data-locale=\"" + locale +
                 "\" data-rooted-browse=\"1\" data-rooted-tab-limit=\"" +
                 std::to_string(kTabLimit) + "\"");
    if (std::string(name) == "omnibox-popup.html") continue;
    html.insert(html.find("</head>"), R"(<link rel="stylesheet" href="browse.css">)");
    const auto before = std::string(name) == "index.html" ? html.find(R"(<script src="omnibox.js">)")
                                                         : html.find("</body>");
    html.insert(before, R"(<script src="browse.js"></script>)");
  }
  auto& worker = files.at("omnibox-worker.js");
  worker.insert(worker.find("importScripts('omnibox-core.js');") +
                sizeof("importScripts('omnibox-core.js');") - 1, "\nimportScripts('browse.js');");
  return true;
}

bool SetPreparedLocale(Files& files, const std::string& locale) {
  if (locale != "en-US" && locale != "ru-RU") return false;
  const auto marker = [](const std::string& lang) {
    return "<html lang=\"" + lang + "\" data-locale=\"" + lang + "\" data-rooted-browse=\"1\"";
  };
  const auto wanted = marker(locale);
  const auto other = marker(locale == "en-US" ? "ru-RU" : "en-US");
  for (const auto& name : BrowseFiles()) {
    if (name.size() < 5 || name.compare(name.size() - 5, 5, ".html") != 0) continue;
    const auto it = files.find(name);
    if (it == files.end()) return false;
    auto& html = it->second;
    if (html.find(wanted) <= 32 && Once(html, wanted) && html.find(other) == std::string::npos) continue;
    if (html.find(other) > 32 || !Once(html, other) || html.find(wanted) != std::string::npos) return false;
    html.replace(html.find(other), other.size(), wanted);
  }
  return true;
}

std::string SafeTitle(const CefString& title) {
  if (title.length() > 1024) return {};
  auto text = title.ToWString();
  text.erase(std::remove_if(text.begin(), text.end(), [](wchar_t c) {
    return c < 32 || (c >= 127 && c <= 159) || (c >= 0x2028 && c <= 0x202e) ||
           (c >= 0x2066 && c <= 0x2069);
  }), text.end());
  auto utf8 = CefString(text).ToString();
  return utf8.size() <= 1024 ? utf8 : std::string();
}

std::optional<std::string> HttpURL(const std::string& input) {
  if (input.empty() || input.size() > kMaxURL || HasControl(input) ||
      input.find_first_of(" \\") != std::string::npos) return std::nullopt;
  const auto marker = input.find("://");
  if (marker != 4 && marker != 5) return std::nullopt;
  const auto start = marker + 3;
  const auto authority = input.substr(start, input.find_first_of("/?#", start) - start);
  if (authority.empty() || authority.back() == ':' || authority.find('@') != std::string::npos)
    return std::nullopt;
  CefURLParts parts;
  if (!CefParseURL(input, parts) || !parts.host.length || parts.username.length ||
      parts.password.length || !parts.spec.length) return std::nullopt;
  const auto scheme = CefString(&parts.scheme).ToString();
  const auto canonical = CefString(&parts.spec).ToString();
  if ((scheme != "http" && scheme != "https") || canonical.size() > kMaxURL) return std::nullopt;
  return canonical;
}

bool WebTab::CanGoHome(const std::string& frame, const std::string& visible,
                       const std::string& original, int status, bool has_post_data) const {
  return surface == Surface::Web && direct_get && !loading && !failed && !has_post_data &&
         status == 200 && frame == url && visible == url && original == url &&
         (url.compare(0, 8, "https://") != 0 || secure) && HttpURL(url) == url;
}

bool WebTab::ForgetDeferred(const std::string& removed) {
  if (deferred_get.empty() || (!removed.empty() && removed != deferred_get)) return false;
  deferred_get.clear();
  return true;
}

std::optional<std::string> WebTab::SnapshotTarget(const std::string& frame, bool busy,
    const std::string& visible, const std::string& original, int status, bool has_post_data) const {
  if (busy || loading || failed) return std::nullopt;
  if (surface == Surface::Web) {
    if (CanGoHome(frame, visible, original, status, has_post_data) && !SavedHost(url).empty())
      return url;
    return std::nullopt;
  }
  if (frame != Document(surface)) return std::nullopt;
  if (surface == Surface::Session && !SavedHost(deferred_get).empty()) return deferred_get;
  for (const auto& entry : kSavedLocal)
    if (entry.second == surface) return frame;
  return std::nullopt;
}

bool WebTab::ForgetReturn(const std::string& removed) {
  if (previous_get.empty() || (!removed.empty() && previous_get != removed)) return false;
  previous_get.clear();
  if (surface == Surface::NewTab) back = false;
  return true;
}

std::optional<std::string> WebTab::TakeReturn() {
  if (surface != Surface::NewTab || !back || previous_get.empty()) return std::nullopt;
  auto target = HttpURL(previous_get);
  ForgetReturn();  // consume before dispatch, even if validation or loading fails
  return target;
}

std::optional<std::string> BrowseTarget(std::string input, const std::string& engine,
                                        const std::string& search_engine) {
  if (input.empty() || input.size() > kMaxURL || HasControl(input)) return std::nullopt;
  if (!search_engine.empty()) {
    const auto provider = engines.find(engine);
    if (engine != search_engine || provider == engines.end() ||
        input.rfind(provider->second, 0) != 0 || input.size() == provider->second.size())
      return std::nullopt;
    return HttpURL(input);
  }
  const auto start = input.find_first_not_of(' ');
  if (start == std::string::npos) return std::nullopt;
  input = input.substr(start, input.find_last_not_of(' ') - start + 1);
  for (const auto page : {Surface::NewTab, Surface::History, Surface::Bookmarks,
                          Surface::Downloads, Surface::Settings, Surface::Design, Surface::Shields})
    if (input == Document(page)) return input;
  if (input == "rooted://shields" || input == "rooted://shields/") return kShields;
  if (input == "rooted://design" || input == "rooted://design/") return kDesign;
  if (input == "rooted://settings" || input == "rooted://settings/") return kSettings;
  if (input == "rooted://downloads" || input == "rooted://downloads/") return kDownloads;
  if (input == "rooted://history" || input == "rooted://history/") return kHistory;
  if (input == "rooted://bookmarks" || input == "rooted://bookmarks/") return kBookmarks;
  if (input == "rooted://newtab" || input == "rooted://newtab/") return SetupSession::kHome;
  if (input.find("://") != std::string::npos) return HttpURL(input);
  // Match the existing Windows host policy. Never turn refused schemes,
  // credentials or a local file path into a search-engine request.
  if (rooted::OmniboxLooksLikeHost(input)) return HttpURL("http://" + input);
  if (input.find_first_of("@\\") != std::string::npos || input.front() == '/' ||
      input.find(':') < input.find_first_of(" /?#") || input.rfind("? ", 0) == 0)
    return std::nullopt;
  auto provider = engines.find(engine);
  if (provider == engines.end()) return std::nullopt;
  return HttpURL(provider->second + CefURIEncode(input, false).ToString());
}

std::optional<std::string> SearchSelectionTarget(const std::string& input, const std::string& engine) {
  if (input.empty() || input.size() > 2048 || HasControl(input)) return std::nullopt;
  const auto first = input.find_first_not_of(' ');
  const auto provider = engines.find(engine);
  if (first == std::string::npos || provider == engines.end()) return std::nullopt;
  const CefString query(input.substr(first, input.find_last_not_of(' ') - first + 1));
  if (query.length() > 512 || query.ToString() != input.substr(first, input.find_last_not_of(' ') - first + 1))
    return std::nullopt;
  return HttpURL(provider->second + CefURIEncode(query, false).ToString());
}

bool CanQuery(Surface page, bool owned, bool current_main, bool persistent,
              const std::string& url, size_t size, bool private_window, bool local_profile, bool chat_enabled) {
  if (page == Surface::Chat && !ChatSession::Allowed(chat_enabled, private_window, local_profile))
    return false;
  if (page == Surface::Import && !local_profile) return false;
  if ((page == Surface::Welcome || page == Surface::Session || page == Surface::Import) &&
      (private_window || size > 1024)) return false;
  return page != Surface::Web && owned && current_main && !persistent && size &&
         size <= kMaxQuery && url == Document(page, private_window);
}

std::optional<BrowseKey> MenuShortcut(Dict d) {
  if (!d || d->GetType("cmd") != VTYPE_STRING) return std::nullopt;
  const auto cmd = d->GetString("cmd");
  if (d->GetSize() == 1 && cmd == "newWindow") return BrowseKey::NewWindow;
  if (d->GetSize() == 1 && cmd == "newPrivateWindow") return BrowseKey::NewPrivateWindow;
  if (d->GetSize() != 2 || d->GetType("url") != VTYPE_STRING) return std::nullopt;
  const auto url = d->GetString("url");
  if (cmd == "newTab" && url.empty()) return BrowseKey::NewTab;
  if (cmd != "navigate") return std::nullopt;
  if (url == "rooted://history") return BrowseKey::History;
  if (url == "rooted://bookmarks") return BrowseKey::Bookmarks;
  if (url == "rooted://downloads") return BrowseKey::Downloads;
  if (url == "rooted://design") return BrowseKey::Design;
  if (url == "rooted://settings") return BrowseKey::Settings;
  return std::nullopt;
}

Dict BrowseCommand(Surface page, const CefString& request, bool local_profile, bool chat_enabled) {
  if (page == Surface::Chat && (!chat_enabled || local_profile)) return nullptr;
  if (page == Surface::Import && !local_profile) return nullptr;
  if (page == Surface::Web || request.empty() || request.length() > kMaxQuery) return nullptr;
  const auto raw = request.ToString();
  if (raw.size() > kMaxQuery || ((page == Surface::Welcome || page == Surface::Session ||
      page == Surface::Import) && raw.size() > 1024)) return nullptr;
  auto obj = CefParseJSON(request, JSON_PARSER_RFC);
  if (!obj || obj->GetType() != VTYPE_DICTIONARY) return nullptr;
  auto d = obj->GetDictionary();
  const auto n = d->GetSize();
  if (d->GetType("cmd") != VTYPE_STRING || Members(raw) != n) return nullptr;
  const auto cmd = d->GetString("cmd").ToString();
  const auto str = [&](const char* key, size_t max) {
    return d->GetType(key) == VTYPE_STRING && d->GetString(key).length() <= max;
  };
  const auto num = [&](const char* key) {
    return d->GetType(key) == VTYPE_INT || d->GetType(key) == VTYPE_DOUBLE;
  };
  if (page == Surface::Chat) {
    if (n == 1 && cmd == "chatClose") return d;
    if (d->GetType("id") != VTYPE_INT || d->GetInt("id") <= 0) return nullptr;
    if (n == 2 && cmd == "chatStop") return d;
    if (n == 3 && cmd == "chatSubmit" && str("text", 16000) &&
        ChatSession::ValidText(d->GetString("text").ToString())) return d;
    return nullptr;
  }
  if (page == Surface::Chrome && cmd == "shieldsToggle" && n == 1) return d;
  if (page == Surface::Chrome && cmd == "shieldsBadge" && n == 2 &&
      str("url", kMaxURL) && HttpURL(d->GetString("url"))) return d;
  if (page == Surface::Shields && raw.size() <= 1024 && str("url", 270)) {
    if (n == 2 && (cmd == "shieldsState" || cmd == "shieldsResetSite" ||
                   cmd == "shieldsResetCounters")) return d;
    if (cmd == "shieldsSet" && n == 5 && str("key", 12) && BrowseShields::Key(d->GetString("key")) &&
        str("scope", 6) && (d->GetString("scope") == "global" || d->GetString("scope") == "site") &&
        d->GetType("value") == VTYPE_BOOL) return d;
  }
  if (cmd == "aiToggle")
    return page == Surface::Chrome && n == 1 && chat_enabled && !local_profile ? d : nullptr;
  if ((cmd == "navigate" || cmd == "newTab") && d->GetType("url") == VTYPE_STRING &&
      (d->GetString("url") == kChat || d->GetString("url") == "rooted://ai" ||
       d->GetString("url") == kImport || (d->GetString("url") == "rooted://import" &&
       (page != Surface::Settings || cmd != "navigate" || !local_profile)))) return nullptr;
  if (page == Surface::Import) {
    if (n == 1 && (cmd == "importBookmarksHtml" || cmd == "importStatus" ||
                   cmd == "settingsData" || cmd == "designGet")) return d;
    if (n == 2 && (cmd == "importCancel" || cmd == "importConfirm") &&
        d->GetType("ticket") == VTYPE_INT && d->GetInt("ticket") > 0) return d;
    if (cmd == "sidebarState" && (n == 1 || (n == 2 && num("scroll")))) return d;
    if (cmd == "navigate" && n == 2 && str("url", 64) &&
        (MenuShortcut(d) || d->GetString("url") == "rooted://shields")) return d;
    return nullptr;
  }
  if (page == Surface::Session) {
    if (n == 1 && (cmd == "sessionInfo" || cmd == "designGet" || cmd == "settingsData")) return d;
    if (n == 2 && d->GetType("ticket") == VTYPE_INT && d->GetInt("ticket") > 0 &&
        (cmd == "restoreSession" || cmd == "discardSession" ||
         cmd == "openSavedTab" || cmd == "closeSavedTab")) return d;
    return nullptr;
  }
  if (page == Surface::Welcome) {
    if (n == 1 && (cmd == "welcomeStatus" || cmd == "designGet" || cmd == "settingsData")) return d;
    if (d->GetType("revision") != VTYPE_INT || d->GetInt("revision") < 1) return nullptr;
    if (n == 2 && (cmd == "welcomeBack" || cmd == "welcomeCancel")) return d;
    if (n == 3 && cmd == "welcomeNext" && str("locale", 5) &&
        (d->GetString("locale") == "en-US" || d->GetString("locale") == "ru-RU")) return d;
    if (n == 3 && cmd == "welcomeDone" && str("theme", 6) &&
        ValidTheme(d->GetString("theme").ToString())) return d;
    return nullptr;
  }
  if (n == 1 && (cmd == "designGet" || cmd == "settingsData")) return d;
  if (page == Surface::CloseConfirm) {
    if ((cmd == "confirmPresented" || cmd == "closeYes" || cmd == "closeNo") && n == 2 &&
        d->GetType("ticket") == VTYPE_INT && d->GetInt("ticket") > 0) return d;
    return nullptr;
  }
  if (page == Surface::PageError) {
    if ((cmd == "errorPresented" || cmd == "errorRetry") && n == 2 &&
        d->GetType("ticket") == VTYPE_INT && d->GetInt("ticket") > 0) return d;
    return nullptr;
  }
  if (page == Surface::MainMenu) {
    if (n == 1 && cmd == "menuClose") return d;
    if (cmd == "popupReady" && n == 2 && str("page", 4) && d->GetString("page") == "menu")
      return d;
    return MenuShortcut(d) ? d : nullptr;
  }
  if (cmd == "appearanceSet" && (page == Surface::Design || page == Surface::NewTab))
    return ValidAppearance(d) ? d : nullptr;
  if (cmd == "tabDockSet" && page == Surface::Design && n == 2 && str("position", 6) &&
      ParseChromeDock(d->GetString("position").ToString())) return d;
  if (cmd == "designRecipeApply" && page == Surface::Design && n == 2 && str("document", 512) &&
      ParseDesignRecipe(d->GetString("document").ToString())) return d;
  if (page == Surface::Settings || page == Surface::Design || page == Surface::Shields) {
    if (page == Surface::Settings && cmd == "setSetting" && ValidSetting(d, false)) return d;
    if (page == Surface::Settings && raw.size() <= 128) {
      if (cmd == "bookmarksClearPreview" && n == 1) return d;
      if ((cmd == "bookmarksClearShown" || cmd == "bookmarksClearConfirm" ||
           cmd == "bookmarksClearCancel") && n == 2 && d->GetType("ticket") == VTYPE_INT &&
          d->GetInt("ticket") > 0) return d;
    }
    if (cmd == "sidebarState" && (n == 1 || (n == 2 && num("scroll")))) return d;
    if (cmd == "navigate" && n == 2 && str("url", 64)) {
      const auto target = d->GetString("url");
      if (page == Surface::Settings && local_profile && target == "rooted://import") return d;
      if (target == "rooted://downloads" || target == "rooted://settings" ||
          target == "rooted://design" || target == "rooted://shields" ||
          target == "rooted://bookmarks" || target == "rooted://history") return d;
    }
    return nullptr;
  }
  if (page == Surface::DownloadCard || page == Surface::Downloads) {
    if (n == 1 && cmd == "downloadsList") return d;
    if (page == Surface::DownloadCard && cmd == "popupReady" && n == 2 &&
        str("page", 14) && d->GetString("page") == "downloadsPopup") return d;
    if (n == 1 && cmd == "downloadsClose" && page == Surface::DownloadCard) return d;
    if (cmd == "navigate" && n == 2 && str("url", 64)) {
      const auto target = d->GetString("url");
      if (target == "rooted://downloads" || (page == Surface::Downloads &&
          (target == "rooted://bookmarks" || target == "rooted://history" ||
           target == "rooted://settings" || target == "rooted://design" || target == "rooted://shields"))) return d;
    }
    if (page == Surface::Downloads) {
      if (cmd == "sidebarState" && (n == 1 || (n == 2 && num("scroll")))) return d;
      if (cmd == "downloadsClear" && n == 2 && d->GetType("deleteFiles") == VTYPE_BOOL &&
          !d->GetBool("deleteFiles")) return d;
    }
    if (n != 3 || d->GetType("id") != VTYPE_INT || d->GetInt("id") <= 0) return nullptr;
    if (cmd == "downloadRemove" && d->GetType("deleteFile") == VTYPE_BOOL &&
        !d->GetBool("deleteFile")) return d;
    if (cmd == "downloadControl" && str("action", 6)) {
      const auto action = d->GetString("action");
      if (action == "pause" || action == "resume" || action == "cancel") return d;
    }
    return nullptr;
  }
  if (page == Surface::Suggestions) {
    if (n == 1 && cmd == "omniboxReady") return d;
    if (d->GetType("model") != VTYPE_INT || d->GetInt("model") < 1) return nullptr;
    if (cmd == "omniboxMeasure" && n == 5 && d->GetType("height") == VTYPE_INT &&
        num("radius") && num("duration")) return d;
    if (d->GetType("index") != VTYPE_INT || d->GetInt("index") < 0) return nullptr;
    if (cmd == "omniboxChoose" && n == 4 && d->GetType("newTab") == VTYPE_BOOL) return d;
    if (cmd == "omniboxHover" && n == 3) return d;
    return nullptr;
  }
  if (page == Surface::Chrome && (cmd == "navigate" || cmd == "newTab") && n == 3 &&
      str("url", kMaxURL) && !d->GetString("url").empty() && str("engine", 6) &&
      engines.count(d->GetString("engine"))) return d;
  if (cmd == "navigate" && n == 2 && str("url", kMaxURL)) return d;
  if (page == Surface::NewTab) return cmd == "newtabData" && n == 1 ? d : nullptr;
  if (page == Surface::History && cmd == "bookmarkAdd" && n == 2 && str("url", kMaxURL)) return d;
  if (page == Surface::Chrome && cmd == "bookmarkToggle" &&
      str("url", kMaxURL) && str("title", 1024) &&
      (n == 3 || (n == 4 && str("fav", 0)))) return d;
  if (cmd == "bookmarkRemove" && n == 2 && str("url", kMaxURL)) return d;
  if (Data(page)) {
    if ((cmd == "historyList" || cmd == "bookmarksList") && n == 2 && str("q", 1024)) return d;
    if (page == Surface::History && ((cmd == "historyRemove" && n == 2 && str("url", kMaxURL)) ||
                                    (cmd == "historyClear" && n == 1))) return d;
    if (cmd == "sidebarState" && (n == 1 || (n == 2 && num("scroll")))) return d;
    return nullptr;
  }
  if (page == Surface::Chrome && cmd == "back" && n == 2 && d->GetType("id") == VTYPE_INT &&
      d->GetInt("id") > 0) return d;
  if (n == 1 && (cmd == "ready" || cmd == "forward" || cmd == "stop" ||
                 cmd == "reload" || cmd == "omniboxCancel" || cmd == "omniboxSources" ||
                 cmd == "newWindow" || cmd == "newPrivateWindow")) return d;
  if (cmd == "tabContextTarget" && n == 2 && d->GetType("id") == VTYPE_INT &&
      d->GetInt("id") >= 0) return d;
  if (cmd == "reorderTabs" && n == 2 && d->GetType("order") == VTYPE_LIST) {
    const auto order = d->GetList("order");
    if (!order->GetSize() || order->GetSize() > kTabLimit) return nullptr;
    std::set<TabId> seen;
    for (size_t i = 0; i < order->GetSize(); ++i) {
      if (order->GetType(i) != VTYPE_INT || order->GetInt(i) <= 0 ||
          !seen.insert(order->GetInt(i)).second) return nullptr;
    }
    return d;
  }
  if (cmd == "menuClose" && n == 1) return d;
  if (cmd == "downloadsToggle" || cmd == "menuToggle") {
    if (n == 1) return d;
    if (n != 2 || d->GetType("anchor") != VTYPE_DICTIONARY) return nullptr;
    const auto anchor = d->GetDictionary("anchor");
    if (anchor->GetSize() != 4 || Members(raw, true) != 6) return nullptr;
    for (const char* key : {"x", "y", "w", "h"})
      if (anchor->GetType(key) != VTYPE_INT) return nullptr;
    return d;  // placement is computed by the native window, not the payload
  }
  if (cmd == "setSetting" && page == Surface::Chrome && ValidSetting(d, true)) return d;
  if (cmd == "newTab" && n == 2 && str("url", kMaxURL)) return d;
  if (d->GetType("id") == VTYPE_INT && d->GetInt("id") > 0) {
    if (n == 2 && (cmd == "closeTab" || cmd == "tabAudioToggle")) return d;
    if (cmd == "activateTab" && (n == 2 || (n == 3 && d->GetType("focus") == VTYPE_BOOL))) return d;
  }
  if (cmd == "omniboxHide" && n == 2 && d->GetType("immediate") == VTYPE_BOOL) return d;
  if (cmd == "omniboxPresent" && d->GetType("model") == VTYPE_INT &&
      d->GetInt("model") > 0 && d->GetType("rows") == VTYPE_LIST &&
      d->GetType("selected") == VTYPE_INT && num("x") && num("bottom") && num("width") &&
      (!d->HasKey("top") || num("top")) &&
      str("query", kMaxURL) && d->GetType("online") == VTYPE_BOOL && !d->GetBool("online")) {
    const auto count = d->GetList("rows")->GetSize();
    if (count && count <= 12 && d->GetInt("selected") >= 0 &&
        static_cast<size_t>(d->GetInt("selected")) < count) return d;
  }
  return nullptr;
}

std::string Json(Dict object) {
  auto value = CefValue::Create();
  value->SetDictionary(object);
  return CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString();
}

std::string EventScript(const std::string& json) {
  // Events include untrusted site titles and URLs. Only a base64 alphabet is
  // inserted into the fixed script, and the receiver parses data, not code.
  const auto encoded = CefBase64Encode(json.data(), json.size()).ToString();
  return "(()=>{const s=JSON.parse(new TextDecoder().decode(Uint8Array.from(atob('" +
         encoded + "'),c=>c.charCodeAt(0))));"
         "window.dispatchEvent(new CustomEvent('rooted-native',{detail:s}));"
         "window.__rootedEvent&&window.__rootedEvent(s);})();";
}

WindowLifetime::Id WindowLifetime::Register(bool private_window) {
  const auto id = ++next_;
  windows_.emplace(id, private_window);
  return id;
}

void WindowLifetime::Ready(Id id) {
  auto it = windows_.find(id);
  if (it != windows_.end() && !it->second && !failed_) opened_ = true;
}

void WindowLifetime::Failed(Id id) {
  auto it = windows_.find(id);
  if (it == windows_.end() || it->second) return;
  failed_ = true;
  opened_ = false;
}

bool WindowLifetime::BeginClose(Id id) {
  const auto it = windows_.find(id);
  if (it == windows_.end() || !closing_.insert(id).second || it->second || failed_) return false;
  for (const auto& entry : windows_)
    if (!entry.second && !closing_.count(entry.first)) return false;
  return true;
}

bool WindowLifetime::Drained(Id id) {
  closing_.erase(id);
  return windows_.erase(id) && windows_.empty();
}

BrowseSession::BrowseSession(std::string locale) : locale_(std::move(locale)) {}

ClearRequest BrowseSession::BeginBookmarkClear(const LocalSource& source, ClearTime now) {
  if (!source.valid() || pending_welcome() || cancelled_welcome() ||
      PendingBookmarkClear(clear_.request, now) || clear_serial_ == std::numeric_limits<int>::max())
    return nullptr;
  clear_ = {};
  if (bookmarks_.empty())
    return std::make_shared<BookmarkClearTicket>(BookmarkClearTicket{source, 0, 0});
  clear_.request = std::make_shared<BookmarkClearTicket>(
      BookmarkClearTicket{source, ++clear_serial_, bookmarks_.size()});
  clear_.started = now;
  clear_.snapshot = bookmarks_;
  return clear_.request;
}

bool BrowseSession::PendingBookmarkClear(const ClearRequest& request, ClearTime now) const {
  return request && request == clear_.request && now >= clear_.started &&
         now - clear_.started < std::chrono::seconds(60);
}

bool BrowseSession::PresentBookmarkClear(const ClearRequest& request, ClearTime now) {
  if (!PendingBookmarkClear(request, now) || clear_.presented) return false;
  clear_.presented = true;
  return true;
}

bool BrowseSession::CancelBookmarkClear(const ClearRequest& request) {
  if (!request || request != clear_.request) return false;
  clear_ = {};
  return true;
}

bool BrowseSession::ConfirmBookmarkClear(const ClearRequest& request, ClearTime now) {
  if (!PendingBookmarkClear(request, now) || !clear_.presented) return false;
  const auto same = [](const Site& a, const Site& b) {
    return a.url == b.url && a.title == b.title && a.at == b.at && a.visits == b.visits;
  };
  if (!request->count || bookmarks_.size() != request->count ||
      !std::equal(bookmarks_.begin(), bookmarks_.end(), clear_.snapshot.begin(),
                  clear_.snapshot.end(), same)) {
    clear_ = {};
    return false;
  }
  // One UI-thread mutation. Never toggle rows one at a time or touch history.
  bookmarks_.clear();
  BookmarksChanged();
  return true;
}

void BrowseSession::BookmarksChanged() {
  // A subsequent change back to the same rows must not revive either dialog.
  // Do not retain any title/address from an invalidated snapshot.
  clear_ = {};
  import_ = {};
}

std::optional<ImportTicket> BrowseSession::BeginImport(const ImportSource& source) {
  if (!source.valid() || !local_profile_ || private_window_ || pending_welcome() ||
      cancelled_welcome() || import_.phase != ImportPhase::Idle ||
      import_serial_ == std::numeric_limits<int>::max()) return std::nullopt;
  import_.ticket = {source, ++import_serial_};
  import_.phase = ImportPhase::Choosing;
  return import_.ticket;
}

bool BrowseSession::PickerAllowed(const ImportSource& source) const {
  // CEF can repeat OnFileDialog before/after MIME filter expansion. Only
  // the completion of our own RunFileDialog can advance this one request.
  return local_profile_ && !private_window_ && import_.phase == ImportPhase::Choosing &&
         source.valid() && import_.ticket.source.Is(source);
}

bool BrowseSession::ImportPending(const ImportTicket& ticket) const {
  return local_profile_ && !private_window_ && import_.phase != ImportPhase::Idle &&
         ticket.number > 0 && ticket.number == import_.ticket.number &&
         ticket.source.Is(import_.ticket.source);
}

bool BrowseSession::BeginRead(const ImportTicket& ticket) {
  if (!ImportPending(ticket) || import_.phase != ImportPhase::Choosing) return false;
  import_.phase = ImportPhase::Reading;
  return true;
}

bool BrowseSession::PreviewImport(const ImportTicket& ticket, const BookmarkInput* input) {
  if (!ImportPending(ticket) || import_.phase != ImportPhase::Reading) return false;
  if (!input || input->entries.size() > 1000 || input->skipped > 1000 - input->entries.size()) {
    import_.phase = ImportPhase::Failed;
    return true;  // notify this owner once, without the file name or its contents
  }
  std::set<std::string> seen;
  for (const auto& old : bookmarks_) seen.insert(old.url);
  import_.skipped = input->skipped;
  for (const auto& entry : input->entries) {
    const auto url = HttpURL(entry.url);  // CEF, not the exporter's spelling
    if (!url || HttpURL(*url) != *url || CefString(entry.url).ToString() != entry.url ||
        entry.title.size() > 1024 || SafeTitle(entry.title) != entry.title) {
      ++import_.skipped;
    } else if (!seen.insert(*url).second) {
      ++import_.duplicates;
    } else if (bookmarks_.size() + import_.rows.size() >= kBookmarkLimit) {
      ++import_.excess;
    } else {
      // Keep Windows file order and title fallback; never truncate a URL.
      auto title = entry.title.empty() ? SafeTitle(*url) : entry.title;
      import_.rows.push_back({*url, std::move(title), 0, 0});
    }
  }
  import_.phase = ImportPhase::Preview;
  return true;
}

std::optional<std::string> BrowseSession::ImportStatus(const ImportSource& source) {
  if (!source.valid() || !local_profile_ || private_window_ ||
      pending_welcome() || cancelled_welcome()) return std::nullopt;
  if (import_.phase == ImportPhase::Idle) return R"({"phase":"idle"})";
  if (!import_.ticket.source.Is(source)) return R"({"phase":"busy"})";
  if (import_.phase == ImportPhase::Failed) {
    import_ = {};
    return R"({"phase":"failed"})";
  }
  auto out = CefDictionaryValue::Create();
  out->SetInt("ticket", import_.ticket.number);
  if (import_.phase == ImportPhase::Choosing || import_.phase == ImportPhase::Reading) {
    out->SetString("phase", import_.phase == ImportPhase::Choosing ? "choosing" : "reading");
  } else {
    out->SetString("phase", "preview");
    out->SetInt("skipped", static_cast<int>(import_.skipped));
    out->SetInt("duplicates", static_cast<int>(import_.duplicates));
    out->SetInt("excess", static_cast<int>(import_.excess));
    auto rows = CefListValue::Create();
    for (const auto& row : import_.rows) {
      auto entry = CefDictionaryValue::Create();
      entry->SetString("url", row.url);
      entry->SetString("title", row.title);
      rows->SetDictionary(rows->GetSize(), entry);
    }
    out->SetList("rows", rows);
    import_.phase = ImportPhase::Presented;
  }
  return Json(out);
}

std::optional<size_t> BrowseSession::ConfirmImport(const ImportTicket& ticket) {
  if (!ImportPending(ticket) || import_.phase != ImportPhase::Presented ||
      import_.rows.empty()) return std::nullopt;
  // Consume before notifying other views. Changes in other ordinary windows
  // invalidate the whole preview; don't silently shrink the approved batch.
  auto rows = std::move(import_.rows);
  import_ = {};
  if (bookmarks_.size() + rows.size() > kBookmarkLimit) return std::nullopt;
  std::set<std::string> seen;
  for (const auto& old : bookmarks_) seen.insert(old.url);
  for (const auto& row : rows)
    if (HttpURL(row.url) != row.url || SafeTitle(row.title) != row.title ||
        !seen.insert(row.url).second) return std::nullopt;
  const auto previous = bookmarks_.size();
  bookmarks_.insert(bookmarks_.end(), rows.begin(), rows.end());
  if (!EncodeProfile()) {
    bookmarks_.resize(previous);
    return std::nullopt;
  }
  BookmarksChanged();
  return rows.size();
}

bool BrowseSession::CancelImport(const ImportTicket& ticket) {
  if (!ImportPending(ticket)) return false;
  import_ = {};
  return true;
}

void BrowseSession::LeaveImport(TabId tab) {
  if (tab > 0 && import_.ticket.source.tab == tab) import_ = {};
}

bool BrowseSession::LoadSession(const std::string& json) {
  if (private_window_ || !local_profile_ || pending_welcome() || cancelled_welcome() ||
      json.size() > ProfileStore::kMaxSessionBytes) return false;
  if (json.empty()) return restore_.Configure({}, false);
  const CefString input(json);
  if (input.ToString() != json) return false;
  auto value = CefParseJSON(input, JSON_PARSER_RFC);
  if (!value || value->GetType() != VTYPE_DICTIONARY) return false;
  auto d = value->GetDictionary();
  if (d->GetSize() != 2 || d->GetType("schema") != VTYPE_INT || d->GetInt("schema") != 1 ||
      d->GetType("tabs") != VTYPE_LIST) return false;
  auto rows = d->GetList("tabs");
  if (!rows || rows->GetSize() > kTabLimit) return false;
  std::vector<std::string> tabs;
  std::set<std::string> grants;
  size_t fields = 2;
  for (size_t i = 0; i < rows->GetSize(); ++i) {
    if (rows->GetType(i) != VTYPE_DICTIONARY) return false;
    const auto row = rows->GetDictionary(i);
    fields += row->GetSize();
    if (row->GetSize() == 1 && row->GetType("local") == VTYPE_STRING) {
      const auto it = kSavedLocal.find(row->GetString("local").ToString());
      if (it == kSavedLocal.end()) return false;
      tabs.emplace_back(Document(it->second));
      continue;
    }
    double at = 0, visits = 0;
    if (row->GetSize() != 3 || row->GetType("get") != VTYPE_STRING ||
        !PositiveInteger(row, "at", kLastTimestamp, at) ||
        !PositiveInteger(row, "n", std::numeric_limits<unsigned>::max(), visits)) return false;
    const auto url = row->GetString("get").ToString();
    if (SavedHost(url).empty()) return false;
    // A profile can be used with an older release or without this flag.
    // Forget a stale address instead of reviving a deleted history record.
    const auto site = CurrentVisit(history_, url);
    if (site && site->at == at && site->visits == visits) {
      tabs.push_back(url);
      grants.insert(url);
    }
  }
  if (Members(json, true) != fields || !restore_.Configure(std::move(tabs), true)) return false;
  deferred_grants_ = std::move(grants);
  return true;
}

bool BrowseSession::DeferredAvailable(const WebTab& tab) const {
  return local_profile_ && !private_window_ && restore_.recording() && tab.surface == Surface::Session &&
         deferred_grants_.count(tab.deferred_get) && CurrentVisit(history_, tab.deferred_get);
}

bool BrowseSession::WillSaveSession() const {
  if (private_window_ || !local_profile_ || pending_welcome() || cancelled_welcome() ||
      !restore_.should_write()) return false;
  // Existing opt-in lists may be cleared, but don't create an empty sidecar
  // for the first time if all visits have been removed.
  if (restore_.existing()) return true;
  for (const auto& target : restore_.targets()) {
    if (CurrentVisit(history_, target)) return true;
    for (const auto& entry : kSavedLocal)
      if (target == Document(entry.second)) return true;
  }
  return false;
}

std::optional<std::string> BrowseSession::EncodeSession() const {
  if (!WillSaveSession() || restore_.targets().size() > kTabLimit) return std::nullopt;
  auto list = CefListValue::Create();
  for (const auto& target : restore_.targets()) {
    auto row = CefDictionaryValue::Create();
    if (const auto* site = CurrentVisit(history_, target)) {
      row->SetString("get", target);
      row->SetDouble("at", static_cast<double>(site->at));
      row->SetDouble("n", static_cast<double>(site->visits));
    } else {
      for (const auto& entry : kSavedLocal)
        if (target == Document(entry.second)) row->SetString("local", entry.first);
      if (!row->GetSize()) continue;
    }
    list->SetDictionary(list->GetSize(), row);
  }
  auto out = CefDictionaryValue::Create();
  out->SetInt("schema", 1);
  out->SetList("tabs", list);
  auto json = Json(out);
  if (json.empty() || json.size() > ProfileStore::kMaxSessionBytes) return std::nullopt;
  return json;
}

std::optional<std::string> BrowseSession::SessionInfo(TabId ticket, const WebTab* placeholder) const {
  if (private_window_ || !local_profile_ || ticket <= 0) return std::nullopt;
  if (placeholder ? !restore_.recording() || placeholder->surface != Surface::Session
                  : !restore_.Offering(ticket)) return std::nullopt;
  const bool available = !placeholder || DeferredAvailable(*placeholder);
  auto out = CefDictionaryValue::Create();
  out->SetInt("ticket", ticket);
  out->SetBool("placeholder", !!placeholder);
  out->SetBool("available", available);
  out->SetInt("count", placeholder ? 1 : static_cast<int>(restore_.targets().size()));
  auto sites = CefListValue::Create();
  std::set<std::string> seen;
  const auto append = [&](const std::string& url) {
    if (sites->GetSize() >= 4) return;
    auto host = SavedHost(url);
    if (host.empty() || !seen.insert(host).second) return;
    auto row = CefDictionaryValue::Create();
    row->SetString("host", host);
    sites->SetDictionary(sites->GetSize(), row);
  };
  if (placeholder) {
    if (available) append(placeholder->deferred_get);
  } else {
    for (const auto& target : restore_.targets()) append(target);
  }
  out->SetList("sites", sites);
  return Json(out);
}

std::optional<std::string> BrowseSession::SelectSaved(const SavedSelection& selection, const WebTab& tab) const {
  if (!selection.permitted() || !DeferredAvailable(tab)) return std::nullopt;
  return tab.deferred_get;
}

bool BrowseSession::BeginWelcome(bool requested, bool fresh, bool explicit_locale) {
  if (private_window_ || welcome_ != Welcome::Off ||
      (!requested && (!local_profile_ || !fresh || explicit_locale))) return false;
  draft_locale_ = locale_;
  welcome_ = Welcome::Language;
  return true;
}

void BrowseSession::CancelWelcome() {
  if (!pending_welcome()) return;
  draft_locale_.clear();
  welcome_ = Welcome::Cancelled;
}

std::optional<std::string> BrowseSession::WelcomeQuery(const CefString& raw, bool active) {
  if (private_window_ || !pending_welcome()) return std::nullopt;
  const auto d = BrowseCommand(Surface::Welcome, raw);
  if (!d) return std::nullopt;
  const auto cmd = d->GetString("cmd");
  if (cmd == "designGet") return Json(Design());
  auto out = CefDictionaryValue::Create();
  if (cmd == "settingsData") {
    // common.js only needs the language, not history or profile settings.
    out->SetString("locale", draft_locale_);
    return Json(out);
  }
  if (cmd != "welcomeStatus") {
    if (!active || d->GetInt("revision") != welcome_revision_) return std::nullopt;
    if (cmd == "welcomeCancel") {
      CancelWelcome();
      return "{}";
    }
    if (welcome_revision_ == std::numeric_limits<int>::max()) return std::nullopt;
    if (cmd == "welcomeNext" && welcome_ == Welcome::Language) {
      draft_locale_ = d->GetString("locale").ToString();
      welcome_ = Welcome::Theme;
    } else if (cmd == "welcomeBack" && welcome_ == Welcome::Theme) {
      welcome_ = Welcome::Language;
    } else if (cmd == "welcomeDone" && welcome_ == Welcome::Theme) {
      const auto theme = d->GetString("theme").ToString();
      if (theme != theme_ && design_revision_ == std::numeric_limits<int>::max()) return std::nullopt;
      if (theme != theme_) {
        theme_ = theme;
        ++design_revision_;
      }
      locale_ = std::move(draft_locale_);
      welcome_ = Welcome::Done;
      return "{}";
    } else {
      return std::nullopt;
    }
    ++welcome_revision_;
  }
  out->SetInt("revision", welcome_revision_);
  out->SetString("step", welcome_ == Welcome::Language ? "language" : "theme");
  out->SetString("locale", draft_locale_);
  out->SetString("theme", theme_);
  out->SetBool("localProfile", local_profile_);
  out->SetBool("localAppearance", local_appearance());
  return Json(out);
}

std::shared_ptr<BrowseSession> BrowseSession::NewPrivateSession() const {
  // The language matches the immutable UI resources. Never seed private
  // history, bookmarks, suggestions or settings from the opener.
  auto fresh = std::make_shared<BrowseSession>(locale_);
  fresh->private_window_ = true;
  return fresh;
}

bool BrowseSession::LoadProfile(const std::string& json, bool keep_locale, bool keep_site_data) {
  if (private_window_ || local_profile_ || json.size() > ProfileStore::kMaxBytes) return false;
  BrowseSession candidate(locale_);
  candidate.local_profile_ = true;
  candidate.keep_site_data_ = keep_site_data;
  if (!json.empty()) {
    CefString input(json);
    if (input.ToString() != json) return false;
    const auto parsed = CefParseJSON(input, JSON_PARSER_RFC);
    if (!parsed || parsed->GetType() != VTYPE_DICTIONARY) return false;
    const auto d = parsed->GetDictionary();
    if (d->GetSize() != 6 || d->GetType("schema") != VTYPE_INT || d->GetInt("schema") != 1 ||
        d->GetType("locale") != VTYPE_STRING || d->GetType("search") != VTYPE_STRING ||
        d->GetType("showBar") != VTYPE_BOOL || d->GetType("history") != VTYPE_LIST ||
        d->GetType("bookmarks") != VTYPE_LIST) return false;
    const auto saved_locale = d->GetString("locale").ToString();
    if (saved_locale != "en-US" && saved_locale != "ru-RU") return false;
    if (!keep_locale) candidate.locale_ = saved_locale;
    candidate.engine_ = d->GetString("search").ToString();
    candidate.show_bar_ = d->GetBool("showBar");
    if (!engines.count(candidate.engine_) ||
        !DecodeSites(d->GetList("history"), true, candidate.history_) ||
        !DecodeSites(d->GetList("bookmarks"), false, candidate.bookmarks_) ||
        Members(json, true) != 6 + 4 * candidate.history_.size() + 2 * candidate.bookmarks_.size())
      return false;
  }
  *this = std::move(candidate);
  return true;
}

std::optional<std::string> BrowseSession::EncodeProfile() const {
  if (pending_welcome() || cancelled_welcome() || private_window_ || !local_profile_ ||
      (locale_ != "en-US" && locale_ != "ru-RU") ||
      !engines.count(engine_)) return std::nullopt;
  auto data = CefDictionaryValue::Create();
  data->SetInt("schema", 1);
  data->SetString("locale", locale_);
  data->SetString("search", engine_);
  data->SetBool("showBar", show_bar_);
  data->SetList("history", EncodeSites(history_, true));
  data->SetList("bookmarks", EncodeSites(bookmarks_, false));
  auto json = Json(data);
  if (json.empty() || json.size() > ProfileStore::kMaxBytes) return std::nullopt;
  return json;
}

bool BrowseSession::LoadUiPrefs(const std::string& json) {
  // Called once after validating state.json and before showing any window.
  // Decode both settings or neither: an unknown choice cannot opt into Close.
  if (!local_profile_ || private_window_ || ui_prefs_attempted_ ||
      ui_scale_ != "auto" || last_tab_close_ != LastTab::Confirm) return false;
  ui_prefs_attempted_ = true;
  // Empty denotes an absent file. ProfileStore rejects an actual empty file.
  if (!json.empty()) {
    if (json.size() > ProfileStore::kMaxUiPrefsBytes) return false;
    CefString input(json);
    if (input.ToString() != json || json.find('\0') != std::string::npos) return false;
    const auto parsed = CefParseJSON(input, JSON_PARSER_RFC);
    if (!parsed || parsed->GetType() != VTYPE_DICTIONARY) return false;
    const auto d = parsed->GetDictionary();
    if (d->GetSize() != 3 || Members(json, true) != 3 ||
        d->GetType("schema") != VTYPE_INT || d->GetInt("schema") != 1 ||
        d->GetType("uiScale") != VTYPE_STRING || d->GetType("lastTabClose") != VTYPE_STRING)
      return false;
    const auto scale = d->GetString("uiScale").ToString();
    const auto last = DecodeLastTab(d->GetString("lastTabClose").ToString());
    if (!UiScale::Valid(scale) || !last) return false;
    ui_scale_ = scale == "100" ? "auto" : scale;
    last_tab_close_ = *last;
  }
  initial_scale_ = ui_scale_;
  initial_last_ = last_tab_close_;
  return true;
}

std::optional<std::string> BrowseSession::EncodeUiPrefs() const {
  if (!ui_prefs_changed() || !UiScale::Valid(ui_scale_)) return std::nullopt;
  auto data = CefDictionaryValue::Create();
  data->SetInt("schema", 1);
  data->SetString("uiScale", ui_scale_);
  data->SetString("lastTabClose", LastTabName(last_tab_close_));
  auto json = Json(data);
  if (json.empty() || json.size() > ProfileStore::kMaxUiPrefsBytes) return std::nullopt;
  return json;
}

bool BrowseSession::LoadAppearance(const std::string& json) {
  if (!local_profile_ || private_window_ || local_appearance() || design_revision_ != 1 ||
      json.size() > ProfileStore::kMaxAppearanceBytes) return false;
  // ProfileStore uses an empty string only for an absent sidecar.
  if (!json.empty()) {
    CefString input(json);
    if (input.ToString() != json || json.find('\0') != std::string::npos) return false;
    const auto parsed = CefParseJSON(input, JSON_PARSER_RFC);
    if (!parsed || parsed->GetType() != VTYPE_DICTIONARY) return false;
    const auto d = parsed->GetDictionary();
    if (d->GetSize() != 3 || Members(json, true) != 3 ||
        d->GetType("schema") != VTYPE_INT || d->GetInt("schema") != 1 ||
        d->GetType("theme") != VTYPE_STRING || d->GetType("accent") != VTYPE_STRING)
      return false;
    const auto theme = d->GetString("theme").ToString();
    const auto accent = d->GetString("accent").ToString();
    if (!ValidTheme(theme) || !ValidAccent(accent)) return false;
    theme_ = theme;
    accent_ = accent;
  }
  initial_theme_ = theme_;
  initial_accent_ = accent_;
  return true;
}

std::optional<std::string> BrowseSession::EncodeAppearance() const {
  if (!appearance_changed() || !ValidTheme(theme_) || !ValidAccent(accent_)) return std::nullopt;
  auto data = CefDictionaryValue::Create();
  data->SetInt("schema", 1);
  data->SetString("theme", theme_);
  data->SetString("accent", accent_);
  auto json = Json(data);
  if (json.empty() || json.size() > ProfileStore::kMaxAppearanceBytes) return std::nullopt;
  return json;
}

bool BrowseSession::LoadChromeDock(const std::string& json) {
  if (!local_profile_ || private_window_ || local_chrome_dock() || design_revision_ != 1 ||
      json.size() > ProfileStore::kMaxChromeDockBytes) return false;
  auto dock = ChromeDock::Top;
  if (!json.empty()) {
    CefString input(json);
    if (input.ToString() != json || json.find('\0') != std::string::npos) return false;
    const auto parsed = CefParseJSON(input, JSON_PARSER_RFC);
    if (!parsed || parsed->GetType() != VTYPE_DICTIONARY) return false;
    const auto d = parsed->GetDictionary();
    if (d->GetSize() != 2 || Members(json, true) != 2 || d->GetType("schema") != VTYPE_INT ||
        d->GetInt("schema") != 1 || d->GetType("tabsPosition") != VTYPE_STRING) return false;
    auto read = ParseChromeDock(d->GetString("tabsPosition").ToString());
    if (!read) return false;
    dock = *read;
  }
  initial_dock_ = chrome_dock_ = dock;
  return true;
}

std::optional<std::string> BrowseSession::EncodeChromeDock() const {
  if (!chrome_dock_changed()) return std::nullopt;
  auto data = CefDictionaryValue::Create();
  data->SetInt("schema", 1);
  data->SetString("tabsPosition", ChromeDockName(chrome_dock_));
  auto json = Json(data);
  if (json.empty() || json.size() > ProfileStore::kMaxChromeDockBytes) return std::nullopt;
  return json;
}

bool BrowseSession::MayNotify(const BrowseSession& recipient, Surface page, LibraryChange change) const {
  // Private windows have their own session, even relative to other private
  // windows. History rows depend on bookmarks as well (their stars).
  return this == &recipient &&
         (page == Surface::Chrome || page == Surface::NewTab || page == Surface::History ||
          (page == Surface::Bookmarks && change == LibraryChange::Bookmarks));
}

bool BrowseSession::Visit(const std::string& url, const std::string& title, std::int64_t now) {
  const auto target = HttpURL(url);
  if (!target || now <= 0 || now > kLastTimestamp) return false;
  auto previous = Find(history_, *target);
  unsigned count = 1;
  if (previous != history_.end()) {
    count = previous->visits;
    if (count < std::numeric_limits<unsigned>::max()) ++count;
    history_.erase(previous);
  }
  history_.insert(history_.begin(), {*target, SafeTitle(title), now, count});
  if (history_.size() > kHistoryLimit) {
    deferred_grants_.erase(history_.back().url);
    history_.pop_back();
  }
  return true;
}

bool BrowseSession::Starred(const std::string& url) const {
  return std::any_of(bookmarks_.begin(), bookmarks_.end(),
                     [&](const Site& s) { return s.url == url; });
}

std::string BrowseSession::Snapshot(const TabModel& model, const std::map<TabId, WebTab>& state,
                                    bool can_create) const {
  auto out = CefDictionaryValue::Create();
  out->SetString("type", "tabs");
  out->SetInt("active", model.active());
  out->SetBool("showBar", show_bar_);
  out->SetBool("canCreate", can_create);
  out->SetBool("audioViz", false);
  out->SetList("bookmarks", Sites(bookmarks_));
  auto tabs = CefListValue::Create();
  for (const auto& tab : model.tabs()) {
    const auto it = state.find(tab.id);
    const WebTab blank;
    const auto& page = it == state.end() ? blank : it->second;
    const bool web = page.surface == Surface::Web;
    auto item = CefDictionaryValue::Create();
    item->SetInt("id", tab.id);
    const bool deferred = page.surface == Surface::Session;
    const auto host = deferred && DeferredAvailable(page) ? SavedHost(page.deferred_get) : std::string();
    item->SetString("url", web ? page.url : deferred ? "" : Document(page.surface));
    item->SetString("title", web ? page.title : !host.empty() ? host : PageTitle(page.surface, locale_ == "ru-RU"));
    item->SetString("fav", "");
    item->SetBool("loading", tab.phase == Phase::Creating || page.loading);
    item->SetBool("canBack", page.back);
    item->SetBool("canForward", page.forward);
    item->SetBool("star", web && Starred(page.url));
    item->SetBool("muted", page.muted);
    item->SetBool("audible", false);
    item->SetBool("failed", page.failed);
    item->SetBool("secure", page.secure);
    tabs->SetDictionary(tabs->GetSize(), item);
  }
  out->SetList("tabs", tabs);
  return Json(out);
}

Dict BrowseSession::Design() const {
  auto out = CefDictionaryValue::Create();
  out->SetString("api", "rooted.design/v1");
  out->SetInt("revision", design_revision_);
  auto layout = CefDictionaryValue::Create();
  layout->SetString("tabsPosition", ChromeDockName(chrome_dock_));
  out->SetDictionary("layout", layout);
  auto appearance = CefDictionaryValue::Create();
  appearance->SetString("theme", theme_);
  appearance->SetString("accent", accent_);
  out->SetDictionary("appearance", appearance);
  return out;
}

std::string BrowseSession::Settings(bool event) const {
  auto out = CefDictionaryValue::Create();
  if (event) {
    out->SetString("type", "settingsChanged");
    out->SetDictionary("design", Design());
  }
  out->SetString("locale", locale_);
  out->SetString("search", engine_);
  out->SetString("showBar", show_bar_ ? "1" : "0");
  out->SetString("uiScale", ui_scale_);
  out->SetString("lastTabClose", LastTabName(last_tab_close_));
  out->SetBool("localUiPrefs", local_ui_prefs());
  out->SetBool("keepSiteData", keep_site_data());
  out->SetBool("localProfile", local_profile_);
  out->SetBool("localAppearance", local_appearance());
  out->SetBool("localTabDock", local_chrome_dock());
  out->SetBool("privateWindow", private_window_);
  return Json(out);
}

std::optional<std::string> BrowseSession::Query(Dict d, bool& changed,
                                                const std::string& omit_from_start) {
  changed = false;
  if (!d || pending_welcome() || cancelled_welcome()) return std::nullopt;
  auto out = CefDictionaryValue::Create();
  const auto cmd = d->GetString("cmd").ToString();
  if (cmd == "settingsData") return Settings();
  if (cmd == "designGet") return Json(Design());
  if (cmd == "appearanceSet") {
    if (!ValidAppearance(d)) return std::nullopt;
    const auto key = d->GetString("k");
    const auto value = d->GetString("v").ToString();
    const std::string theme = key == "reset" ? "dark" : key == "theme" ? value : theme_;
    const std::string accent = key == "reset" ? "mint" : key == "accent" ? value : accent_;
    if (theme != theme_ || accent != accent_) {
      if (design_revision_ == std::numeric_limits<int>::max()) return std::nullopt;
      theme_ = theme;
      accent_ = accent;
      ++design_revision_;
      changed = true;
    }
    return Json(Design());
  } else if (cmd == "designRecipeApply") {
    if (d->GetSize() != 2 || d->GetType("document") != VTYPE_STRING) return std::nullopt;
    const auto recipe = ParseDesignRecipe(d->GetString("document").ToString());
    if (!recipe) return std::nullopt;
    if (recipe->theme != theme_ || recipe->accent != accent_ || recipe->dock != chrome_dock_) {
      if (design_revision_ == std::numeric_limits<int>::max()) return std::nullopt;
      theme_ = recipe->theme;
      accent_ = recipe->accent;
      chrome_dock_ = recipe->dock;
      ++design_revision_;
      changed = true;
    }
    return Json(Design());
  } else if (cmd == "tabDockSet") {
    if (d->GetSize() != 2 || d->GetType("position") != VTYPE_STRING) return std::nullopt;
    const auto next = ParseChromeDock(d->GetString("position").ToString());
    if (!next) return std::nullopt;
    if (*next != chrome_dock_) {
      if (design_revision_ == std::numeric_limits<int>::max()) return std::nullopt;
      chrome_dock_ = *next;
      ++design_revision_;
      changed = true;
    }
    return Json(Design());
  } else if (cmd == "setSetting") {
    if (!ValidSetting(d, false)) return std::nullopt;
    const auto key = d->GetString("k");
    const auto value = d->GetString("v").ToString();
    if (key == "showBar") {
      changed = show_bar_ != (value == "1");
      show_bar_ = value == "1";
    } else if (key == "lastTabClose") {
      const auto mode = *DecodeLastTab(value);  // required by ValidSetting above
      changed = mode != last_tab_close_;
      last_tab_close_ = mode;
    } else if (key == "uiScale") {
      // Windows stores both spellings, but its control presents 100% as auto.
      const auto canonical = value == "100" ? "auto" : value;
      changed = ui_scale_ != canonical;
      ui_scale_ = canonical;
    } else {
      auto& current = key == "locale" ? locale_ : engine_;
      changed = current != value;
      current = value;
    }
    return Settings();
  } else if (cmd == "omniboxSources") {
    out->SetString("engine", engine_);
    out->SetBool("online", false);
    out->SetList("bookmarks", Sites(bookmarks_));
    out->SetList("history", Sites(history_));
  } else if (cmd == "newtabData") {
    auto top = history_;
    // Ordinary start pages show popular sites. On Alt+Home exclude this
    // tab's return even if it was already in the regular history list.
    if (!omit_from_start.empty()) {
      const auto it = Find(top, omit_from_start);
      if (it != top.end()) top.erase(it);
    }
    std::stable_sort(top.begin(), top.end(), [](const Site& a, const Site& b) {
      return a.visits > b.visits;
    });
    out->SetList("top", Sites(top, "", 8));
    auto stats = CefDictionaryValue::Create();
    stats->SetInt("sites", static_cast<int>(history_.size()));
    stats->SetInt("bookmarks", static_cast<int>(bookmarks_.size()));
    out->SetDictionary("stats", stats);
  } else if (cmd == "historyList" || cmd == "bookmarksList") {
    const bool history = cmd == "historyList";
    out->SetList(history ? "v" : "b", Sites(history ? history_ : bookmarks_, d->GetString("q")));
  } else if (cmd == "historyClear") {
    deferred_grants_.clear();
    history_.clear();
    changed = true;
  } else if (cmd == "bookmarkAdd") {
    const auto url = HttpURL(d->GetString("url"));
    if (!url) return std::nullopt;
    // An old history row cannot create a bookmark for a now-forgotten visit.
    const auto visit = Find(history_, *url);
    if (visit != history_.end() && !Starred(*url)) {
      if (bookmarks_.size() >= kBookmarkLimit) return std::nullopt;
      BookmarksChanged();
      bookmarks_.insert(bookmarks_.begin(), {*url, visit->title, 0, 0});
      changed = true;
    }
    out->SetBool("starred", Starred(*url));
  } else if (cmd == "historyRemove" || cmd == "bookmarkRemove" || cmd == "bookmarkToggle") {
    const auto url = HttpURL(d->GetString("url"));
    if (!url) return std::nullopt;
    auto& list = cmd == "historyRemove" ? history_ : bookmarks_;
    auto it = Find(list, *url);
    const bool remove = it != list.end();
    if (remove) {
      if (cmd == "historyRemove") deferred_grants_.erase(*url);
      list.erase(it);
    }
    else if (cmd == "bookmarkToggle") {
      if (list.size() >= kBookmarkLimit) return std::nullopt;
      list.insert(list.begin(), {*url, SafeTitle(d->GetString("title")), 0, 0});
    }
    out->SetBool("removed", remove);
    out->SetBool("starred", Starred(*url));
    changed = remove || cmd == "bookmarkToggle";
    if (changed && cmd != "historyRemove") BookmarksChanged();
  } else if (cmd == "sidebarState") {
    // The common data-page sidebar asks on startup; its scroll is intentionally transient.
    out->SetInt("scroll", 0);
  } else if (cmd != "omniboxCancel") {
    return std::nullopt;
  }
  return Json(out);
}

}  // namespace rooted::linux_pilot
