#pragma once

#include <map>

#include "tab_model/tab_protocol.h"
#include "tab_page.h"
#include "setup_session.h"

namespace rooted::linux_pilot {

// A closed chip can outlive its model entry. Keep the physical slot until
// OnBeforeClose; the only early release is failure to create a browser.
// IDs are allocated by the model, never reused. Slot 0 is the fixed strip.
class TabLedger {
 public:
  bool CanCreate() const {
    return !stopping_ && slots_.size() - slots_.count(0) < kTabLimit + 1;
  }

  bool Reserve(TabId id) {
    if (stopping_ || id < 0 || (id && !CanCreate())) return false;
    return slots_.emplace(id, State::Creating).second;
  }

  // Closed(last) may have posted a replacement before a later selection,
  // Keep or Shutdown retired that ID. Never resurrect it in the queued task.
  bool ContinuePostedOpen(TabModel& model, TabId id) const {
    if (!id || slots_.count(id)) return false;
    if (!stopping_ && !model.stopping()) {
      for (const auto& tab : model.tabs())
        if (tab.id == id && tab.phase == Phase::Creating) return true;
    }
    model.Failed(id);
    return false;
  }

  bool Created(TabId id) { return Move(id, State::Creating, State::Live); }
  bool Retire(TabId id) { return Move(id, State::Live, State::Retiring); }
  bool Release(TabId id) { return slots_.erase(id) != 0; }

  bool Live(TabId id) const {
    const auto it = slots_.find(id);
    return !stopping_ && it != slots_.end() && it->second == State::Live;
  }

  bool Accept(TabId id, bool same_browser, bool current_main_frame,
              const std::string& url, bool persistent, std::size_t length) const {
    return same_browser && current_main_frame && !persistent && length && length <= 1024 &&
           Live(id) && url == (id ? SetupSession::kHome : kStripUrl);
  }

  TabId Focus(TabId active, bool request) const {
    return request && active > 0 && Live(active) ? active : 0;
  }

  void Stop() { stopping_ = true; }
  bool drained() const { return stopping_ && slots_.empty(); }

 private:
  enum class State { Creating, Live, Retiring };
  bool Move(TabId id, State from, State to) {
    auto it = slots_.find(id);
    if (it == slots_.end() || it->second != from) return false;
    it->second = to;
    return true;
  }
  std::map<TabId, State> slots_;
  bool stopping_ = false;
};

}  // namespace rooted::linux_pilot
