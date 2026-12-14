#include "browse_downloads.h"

#include <algorithm>
#include <ctime>
#include <limits>
#include <utility>

namespace rooted::linux_pilot {
namespace {
constexpr size_t kActiveLimit = 4;
constexpr size_t kFinishedLimit = 24;

class Selection final : public CefRunFileDialogCallback {
 public:
  using Reply = std::function<void(const std::vector<CefString>&)>;
  explicit Selection(Reply reply) : reply_(std::move(reply)) {}
  void OnFileDialogDismissed(const std::vector<CefString>& paths) override {
    // Exactly one resolution, even if a stale native callback is delivered.
    auto reply = std::exchange(reply_, {});
    if (reply) reply(paths);
  }
 private:
  Reply reply_;
  IMPLEMENT_REFCOUNTING(Selection);
};

const char* Reason(cef_download_interrupt_reason_t reason) {
  switch (reason) {
    case CEF_DOWNLOAD_INTERRUPT_REASON_FILE_NO_SPACE: return "disk-full";
    case CEF_DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED: return "access";
    case CEF_DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED:
    case CEF_DOWNLOAD_INTERRUPT_REASON_FILE_VIRUS_INFECTED:
    case CEF_DOWNLOAD_INTERRUPT_REASON_FILE_SECURITY_CHECK_FAILED: return "blocked";
    case CEF_DOWNLOAD_INTERRUPT_REASON_NETWORK_FAILED:
    case CEF_DOWNLOAD_INTERRUPT_REASON_NETWORK_TIMEOUT:
    case CEF_DOWNLOAD_INTERRUPT_REASON_NETWORK_DISCONNECTED:
    case CEF_DOWNLOAD_INTERRUPT_REASON_NETWORK_SERVER_DOWN: return "network";
    case CEF_DOWNLOAD_INTERRUPT_REASON_SERVER_FAILED:
    case CEF_DOWNLOAD_INTERRUPT_REASON_SERVER_FORBIDDEN:
    case CEF_DOWNLOAD_INTERRUPT_REASON_SERVER_UNAUTHORIZED:
    case CEF_DOWNLOAD_INTERRUPT_REASON_SERVER_CERT_PROBLEM: return "server";
    default: return "file";
  }
}
}  // namespace

BrowseDownloads::BrowseDownloads(Notify notify) : notify_(std::move(notify)) {}

BrowseDownloads::~BrowseDownloads() {
  notify_ = {};
  for (auto& [id, entry] : records_)
    if (!entry.terminal) Finish(entry, "interrupted", "shutdown", true);
}

size_t BrowseDownloads::Active() const {
  return std::count_if(records_.begin(), records_.end(),
                       [](const auto& pair) { return !pair.second.terminal; });
}

std::vector<int> BrowseDownloads::ActiveFor(const std::vector<TabId>& sources) const {
  std::vector<int> result;
  for (const auto& [id, entry] : records_)
    if (!entry.terminal && std::find(sources.begin(), sources.end(), entry.source) != sources.end())
      result.push_back(id);
  return result;
}

bool BrowseDownloads::Busy(TabId source, Clock::time_point now) const {
  return (permit_ && permit_->source == source && now <= permit_->until) ||
         !ActiveFor({source}).empty();
}

bool BrowseDownloads::Offer(TabId source, const std::string& url, const std::string& method,
                            Clock::time_point now) {
  Trim();
  if (source <= 0 || method != "GET" || pending_ || Active() >= kActiveLimit ||
      serial_ == std::numeric_limits<int>::max()) return false;
  auto target = HttpURL(url);
  if (!target) return false;
  permit_ = Permit{source, *target, now + std::chrono::seconds(30), {}, nullptr};
  return true;
}

bool BrowseDownloads::Matches(TabId source, Item item) const {
  if (!permit_ || source != permit_->source ||
      (permit_->native && *permit_->native != item->GetId())) return false;
  const auto actual = HttpURL(item->GetURL());
  const auto original = item->GetOriginalUrl();
  const auto initial = original.empty() ? actual : HttpURL(original);
  return actual && initial && (*initial == permit_->url || *actual == permit_->url);
}

bool BrowseDownloads::Before(TabId source, Item item, const CefString& suggested,
                             Decision decision, const Choose& choose, Clock::time_point now) {
  if (!decision || !choose || !item || !item->IsValid() || !item->IsInProgress() ||
      pending_ || !Matches(source, item) || now > permit_->until || weak_from_this().expired())
    return false;
  for (const auto& [id, entry] : records_)
    if (!entry.terminal && entry.native == item->GetId()) return false;
  const int id = ++serial_;
  auto& entry = records_[id];
  entry.id = id;
  entry.source = source;
  entry.native = item->GetId();
  entry.name = SuggestedDownloadName(suggested.length() <= 240 ? suggested.ToString() : std::string());
  entry.at = std::time(nullptr);
  entry.decision = decision;
  entry.control = permit_->early;
  permit_.reset();
  pending_ = id;
  Emit(entry);
  // The picker is hosted by the trusted strip. No path comes from JS, the
  // network response, a command-line argument or a remembered directory.
  choose(entry.name, new Selection([weak = weak_from_this(), id](const auto& paths) {
    if (auto self = weak.lock()) self->Selected(id, paths);
  }));
  return true;
}

bool BrowseDownloads::Choosing(TabId source) const {
  auto it = records_.find(pending_);
  return source > 0 && it != records_.end() && it->second.source == source && it->second.decision;
}

void BrowseDownloads::Selected(int id, const std::vector<CefString>& paths) {
  auto it = records_.find(id);
  if (id != pending_ || it == records_.end() || !it->second.decision) return;
  pending_ = 0;
  auto& entry = it->second;
  if (paths.size() != 1 || paths.front().empty()) {
    Finish(entry, "cancelled", "", true);
    return;
  }
  const auto chosen = paths.front().ToString();
  entry.target = DownloadTarget::Reserve(chosen);
  if (!entry.target || entry.target->staging_path().empty()) {
    Finish(entry, "interrupted", "access", true);
    return;
  }
  // Pass CEF only the reserved staging name, never a blank path or an
  // existing user file. Keep the reservation until completion or cancellation.
  entry.name = SuggestedDownloadName(chosen.substr(chosen.rfind('/') + 1));
  entry.state = "progress";
  auto decision = entry.decision;
  entry.decision = nullptr;
  const CefString staging(entry.target->staging_path());
  Emit(entry, true);
  decision->Continue(staging, false);
}

void BrowseDownloads::Updated(TabId source, Item item, Control control) {
  if (!item || !item->IsValid()) return;
  const auto native = item->GetId();
  auto it = std::find_if(records_.begin(), records_.end(), [&](const auto& pair) {
    return pair.second.source == source && pair.second.native == native && !pair.second.terminal;
  });
  if (it == records_.end()) {
    // CEF may report status before OnBeforeDownload. Never retain the item.
    if (Matches(source, item)) {
      if (!item->IsInProgress()) permit_.reset();
      else {
        permit_->native = native;
        if (control) permit_->early = control;
      }
    }
    return;
  }
  auto& entry = it->second;
  if (control) entry.control = control;
  entry.received = std::max<std::int64_t>(0, item->GetReceivedBytes());
  entry.total = std::max<std::int64_t>(0, item->GetTotalBytes());
  entry.speed = std::max<std::int64_t>(0, item->GetCurrentSpeed());
  entry.percent = std::clamp(item->GetPercentComplete(), -1, 100);
  if (entry.cancelling || item->IsCanceled()) {
    Finish(entry, "cancelled", "", entry.cancelling && item->IsInProgress());
  } else if (item->IsInterrupted()) {
    Finish(entry, "interrupted", Reason(item->GetInterruptReason()));
  } else if (item->IsComplete()) {
    if (entry.target && entry.target->Commit(item->GetFullPath()))
      Finish(entry, "complete", "");
    else
      Finish(entry, "interrupted", "file");
  } else if (item->IsInProgress() && !entry.decision) {
    entry.state = item->IsPaused() ? "paused" : "progress";
    Emit(entry);
  }
}

void BrowseDownloads::Finish(Entry& entry, const std::string& state, const std::string& reason,
                             bool cancel) {
  if (entry.terminal) return;
  entry.terminal = true;  // a synchronous cancellation callback must be harmless
  if (pending_ == entry.id) pending_ = 0;
  entry.state = state;
  entry.reason = reason;
  entry.speed = 0;
  if (cancel && entry.control) entry.control->Cancel();
  entry.control = nullptr;
  // Releasing an unresolved before-download callback cancels it. Never
  // Continue("", false), which would otherwise select a temporary destination.
  entry.decision = nullptr;
  entry.target.reset();
  Emit(entry, state == "interrupted");
}

void BrowseDownloads::Leave(TabId source) {
  if (permit_ && permit_->source == source) permit_.reset();
  if (Choosing(source)) Finish(records_.at(pending_), "cancelled", "", true);
}

void BrowseDownloads::Detach(TabId source) {
  Leave(source);
  for (auto& [id, entry] : records_)
    if (!entry.terminal && entry.source == source)
      Finish(entry, "interrupted", "detached", true);
  Trim();
}

Dict BrowseDownloads::Row(const Entry& entry) const {
  auto row = CefDictionaryValue::Create();
  row->SetInt("id", entry.id);
  row->SetString("name", entry.name);
  row->SetString("state", entry.state);
  row->SetString("reason", entry.reason);
  row->SetInt("percent", entry.percent);
  row->SetDouble("received", static_cast<double>(entry.received));
  row->SetDouble("total", static_cast<double>(entry.total));
  row->SetDouble("speed", static_cast<double>(entry.speed));
  row->SetDouble("at", static_cast<double>(entry.at));
  return row;
}

void BrowseDownloads::Emit(const Entry& entry, bool reveal) {
  if (!notify_) return;
  auto event = Row(entry);
  event->SetString("type", "download");
  event->SetInt("active", static_cast<int>(Active()));
  notify_(entry.source, Json(event), reveal);
}

void BrowseDownloads::Refresh() {
  if (notify_) notify_(0, R"({"type":"download"})", false);
}

void BrowseDownloads::Trim() {
  while (records_.size() > kFinishedLimit + Active()) {
    auto first = std::find_if(records_.begin(), records_.end(),
                              [](const auto& pair) { return pair.second.terminal; });
    if (first == records_.end()) return;
    records_.erase(first);
    Refresh();
  }
}

std::optional<std::string> BrowseDownloads::Query(Dict command) {
  if (!command) return std::nullopt;
  const auto cmd = command->GetString("cmd").ToString();
  Trim();
  if (cmd == "downloadsList") {
    auto data = CefDictionaryValue::Create();
    auto done = CefListValue::Create(), live = CefListValue::Create();
    for (const auto& [id, entry] : records_) {
      auto& list = entry.terminal ? done : live;
      list->SetDictionary(list->GetSize(), Row(entry));
    }
    data->SetList("d", done);
    data->SetList("live", live);
    return Json(data);
  }
  if (cmd == "downloadsClear" && command->GetType("deleteFiles") == VTYPE_BOOL &&
      !command->GetBool("deleteFiles")) {
    for (auto it = records_.begin(); it != records_.end();) {
      if (it->second.terminal) it = records_.erase(it);
      else ++it;
    }
    Refresh();
    return "{}";
  }
  const auto it = records_.find(command->GetInt("id"));
  if (it == records_.end()) return std::nullopt;
  auto& entry = it->second;
  if (cmd == "downloadRemove" && entry.terminal && command->GetType("deleteFile") == VTYPE_BOOL &&
      !command->GetBool("deleteFile")) {
    records_.erase(it);
    Refresh();
    return R"({"removed":true})";
  }
  if (cmd != "downloadControl" || entry.terminal || entry.cancelling) return std::nullopt;
  const auto action = command->GetString("action").ToString();
  if (action == "cancel") {
    if (entry.control || entry.decision) Finish(entry, "cancelled", "", true);
    else entry.cancelling = true;  // wait for CEF's first update; never publish
    return "{}";
  }
  if (!entry.control || entry.decision) return std::nullopt;
  auto control = entry.control;
  if (action == "pause" && entry.state == "progress") control->Pause();
  else if (action == "resume" && entry.state == "paused") control->Resume();
  else return std::nullopt;
  return "{}";
}

}  // namespace rooted::linux_pilot
