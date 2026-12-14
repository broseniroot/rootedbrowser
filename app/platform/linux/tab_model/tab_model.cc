#include "tab_model.h"

#include <algorithm>
#include <iterator>
#include <limits>

namespace rooted::linux_pilot {

TabId TabIds::Next() {
  if (next_ > std::numeric_limits<TabId>::max()) return 0;
  return static_cast<TabId>(next_++);
}

TabModel::Iterator TabModel::Find(TabId id) {
  return std::find_if(tabs_.begin(), tabs_.end(), [id](const Tab& t) { return t.id == id; });
}

Effects TabModel::Open(bool activate, TabId opener) {
  Effects out;
  if (stopping_) return out;
  out.create = ids_.Next();
  if (!out.create) {
    out.exhausted = true;
    return out;
  }
  ticket_ = 0;
  if (Find(opener) == tabs_.end()) opener = 0;
  tabs_.push_back({out.create, opener, active_, Phase::Creating});
  if (activate || !active_) active_ = out.create;
  return out;
}

Effects TabModel::OpenAfter(TabId anchor) {
  if (!CanChangeOrder() || Find(anchor) == tabs_.end()) return {};
  const auto out = Open();
  // Open may have invalidated iterators. Preserve the ordinary previous-tab
  // fallback if the new CEF view subsequently fails to attach.
  if (out.create) std::rotate(std::next(Find(anchor)), std::prev(tabs_.end()), tabs_.end());
  return out;
}

bool TabModel::Reorder(const std::vector<TabId>& order) {
  if (!CanChangeOrder() || order.empty() || order.size() != tabs_.size())
    return false;
  std::vector<Tab> next;
  next.reserve(order.size());
  for (const auto id : order) {
    const auto tab = Find(id);
    if (tab == tabs_.end() ||
        std::any_of(next.begin(), next.end(), [id](const Tab& t) { return t.id == id; }))
      return false;
    next.push_back(*tab);
  }
  // Swap only after validating a full permutation, including pending creates.
  tabs_.swap(next);
  return true;
}

bool TabModel::Activate(TabId id) {
  if (id == active_ || Find(id) == tabs_.end()) return false;
  active_ = id;
  return true;
}

bool TabModel::Cycle(int direction) {
  if (!direction || tabs_.size() < 2) return false;
  auto it = Find(active_);
  if (direction > 0) {
    if (++it == tabs_.end()) it = tabs_.begin();
  } else {
    if (it == tabs_.begin()) it = tabs_.end();
    --it;
  }
  return Activate(it->id);
}

void TabModel::Retire(const Tab& tab, Effects& out) {
  retired_.emplace(tab.id, tab.phase);
  if (tab.phase == Phase::Ready) out.defer_close.push_back(tab.id);
}

Effects TabModel::ReplaceActive(TabId expected) {
  if (!expected || active_ != expected || !CanChangeOrder()) return {};
  const auto old = Find(expected);
  if (old == tabs_.end() || old->phase != Phase::Ready) return {};
  return ReserveReplacement(expected, true);
}

Effects TabModel::ReserveReplacement(TabId id, bool preserve_links) {
  Effects out;
  out.create = ids_.Next();
  if (out.create) {
    replacing_ = id;
    replacement_ = out.create;
    preserve_links_ = preserve_links;
  } else {
    out.exhausted = true;
  }
  return out;
}

void TabModel::CommitReplacement(Iterator old, Phase phase) {
  if (preserve_links_) {
    for (auto& tab : tabs_) {
      if (tab.opener == replacing_) tab.opener = replacement_;
      if (tab.previous == replacing_) tab.previous = replacement_;
    }
  }
  if (active_ == replacing_) active_ = replacement_;
  *old = {replacement_, preserve_links_ ? old->opener : 0, preserve_links_ ? old->previous : 0, phase};
  replacing_ = replacement_ = 0;
  preserve_links_ = false;
}

void TabModel::Remove(Iterator it, bool failed) {
  ticket_ = 0;
  if (it->id == replacing_) {
    // The old view disappeared while its replacement was being created.
    CommitReplacement(it, Phase::Creating);
    return;
  }
  if (it->id == active_) {
    auto next = Find(failed ? it->previous : it->opener);
    if (next == tabs_.end()) next = std::next(it);
    if (next == tabs_.end() && it != tabs_.begin()) next = std::prev(it);
    active_ = next == tabs_.end() ? 0 : next->id;
  }
  tabs_.erase(it);
}

Effects TabModel::Close(TabId id, LastTab last) {
  Effects out;
  auto it = Find(id);
  if (it == tabs_.end() || id == replacing_ || ticket_) return out;
  if (tabs_.size() == 1) {
    if (last == LastTab::CloseWindow) return Shutdown();
    if (last == LastTab::Confirm) {
      out.confirm = ticket_ = ++serial_;
      return out;
    }
    return ReserveReplacement(id, false);
  }
  Retire(*it, out);
  Remove(it, false);
  return out;
}

Effects TabModel::Answer(std::uint64_t ticket, bool accepted) {
  if (!ticket_ || ticket != ticket_) return {};
  ticket_ = 0;
  return accepted ? Shutdown() : Effects{};
}

Effects TabModel::Shutdown() {
  Effects out;
  if (stopping_) return out;
  stopping_ = true;
  ticket_ = 0;
  if (replacement_) retired_.emplace(replacement_, Phase::Creating);
  replacement_ = replacing_ = 0;
  preserve_links_ = false;
  for (const auto& tab : tabs_) Retire(tab, out);
  tabs_.clear();
  active_ = 0;
  return out;
}

Effects TabModel::Created(TabId id) {
  Effects out;
  if (!id) return out;
  if (id == replacement_) {
    auto old = Find(replacing_);
    Retire(*old, out);
    CommitReplacement(old, Phase::Ready);
    return out;
  }
  auto it = Find(id);
  if (it != tabs_.end()) {
    it->phase = Phase::Ready;
  } else {
    auto retired = retired_.find(id);
    if (retired != retired_.end() && retired->second == Phase::Creating) {
      retired->second = Phase::Ready;
      out.defer_close.push_back(id);
    }
  }
  return out;
}

void TabModel::Failed(TabId id) {
  if (!id) return;
  if (id == replacement_) {
    replacing_ = replacement_ = 0;
    preserve_links_ = false;
    return;
  }
  auto it = Find(id);
  if (it != tabs_.end() && it->phase == Phase::Creating) Remove(it, true);
  auto retired = retired_.find(id);
  if (retired != retired_.end() && retired->second == Phase::Creating) retired_.erase(retired);
}

Effects TabModel::Closed(TabId id) {
  // An acknowledgement for an already retired tab cannot change selection.
  if (retired_.erase(id)) return {};
  // A replacement can be gone before its view has been attached. Release
  // the reservation so the remaining tab can still be closed or retried.
  if (id && id == replacement_) {
    Failed(id);
    return {};
  }
  auto it = Find(id);
  if (it == tabs_.end()) return {};
  Remove(it, false);
  // A content-initiated close is not permission to close the window.
  return tabs_.empty() ? Open() : Effects{};
}

}  // namespace rooted::linux_pilot
