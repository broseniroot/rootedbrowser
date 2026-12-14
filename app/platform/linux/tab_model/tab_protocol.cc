#include "tab_protocol.h"

#include <algorithm>

#include "include/cef_parser.h"

namespace rooted::linux_pilot {

std::optional<TabReply> DispatchTab(TabModel& model, const CefString& request,
                                    bool can_create) {
  if (model.stopping() || request.empty() || request.length() > 1024) return std::nullopt;
  const auto value = CefParseJSON(request, JSON_PARSER_RFC);
  if (!value || value->GetType() != VTYPE_DICTIONARY) return std::nullopt;
  const auto fields = value->GetDictionary();
  if (fields->GetType("cmd") != VTYPE_STRING) return std::nullopt;
  const auto cmd = fields->GetString("cmd");
  const auto count = fields->GetSize();
  // All four shapes are flat; no allowed key or value contains a colon.
  // Reject repeated keys even if CEF collapsed them into one dictionary entry.
  const auto raw = request.ToString();
  if (static_cast<std::size_t>(std::count(raw.begin(), raw.end(), ':')) != count)
    return std::nullopt;

  TabReply reply;
  if (cmd == "ready" && count == 1) {
    reply.ready = true;
    return reply;
  }
  if (cmd == "newTab" && can_create && count == 2 && fields->GetType("url") == VTYPE_STRING &&
      fields->GetString("url").empty() && model.tabs().size() < kTabLimit) {
    reply.effects = model.Open();
    if (!reply.effects.create) return std::nullopt;
    reply.focus = true;
    return reply;
  }

  if (fields->GetType("id") != VTYPE_INT) return std::nullopt;
  const TabId id = fields->GetInt("id");
  if (id <= 0 || std::none_of(model.tabs().begin(), model.tabs().end(),
                               [id](const Tab& tab) { return tab.id == id; }))
    return std::nullopt;
  if (cmd == "activateTab" &&
      (count == 2 || (count == 3 && fields->GetType("focus") == VTYPE_BOOL))) {
    model.Activate(id);  // Re-selecting the active tab can still request focus.
    // Without an explicit request, keep arrow-key navigation on the strip.
    reply.focus = count == 3 && fields->GetBool("focus");
    return reply;
  }
  if (cmd == "closeTab" && count == 2) {
    const auto before = model.tabs().size();
    // Keep needs a spare view until the original can be retired.
    if (before == 1 && !can_create) return std::nullopt;
    reply.focus = model.active() == id;
    reply.effects = model.Close(id, LastTab::Keep);
    // An in-flight tab can disappear without a defer_close effect. Keeping
    // the last one instead reserves a new ID without changing visible count.
    if (before == model.tabs().size() && !reply.effects.create) return std::nullopt;
    return reply;
  }
  return std::nullopt;
}

std::string TabsJson(const TabModel& model, const std::string& locale) {
  const char* title = locale == "ru-RU" ? "Новая вкладка" : "New tab";
  std::string json = R"({"type":"tabs","bookmarks":[],"showBar":false,"audioViz":false,"active":)";
  json += std::to_string(model.active()) + R"(,"tabs":[)";
  bool first = true;
  for (const Tab& tab : model.tabs()) {
    if (!first) json += ',';
    first = false;
    json += R"({"id":)" + std::to_string(tab.id);
    json += R"(,"url":"rooted://app/newtab.html","title":")";
    json += title;
    json += R"(","fav":"","star":false,"canBack":false,"canForward":false,)";
    json += R"("audible":false,"muted":false,"loading":)";
    // This local-only model tracks view attachment, not network loading.
    json += tab.phase == Phase::Creating ? "true}" : "false}";
  }
  return json + "]}";
}

}  // namespace rooted::linux_pilot
