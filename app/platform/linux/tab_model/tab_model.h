#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace rooted::linux_pilot {

// Share one sequence between windows on the UI thread. 0 denotes no tab;
// stay within the positive range read by CefDictionaryValue::GetInt.
using TabId = std::int32_t;
class TabIds {
 public:
  TabIds() = default;
  TabIds(const TabIds&) = delete;
  TabIds& operator=(const TabIds&) = delete;
  TabId Next();

 private:
  std::int64_t next_ = 1;
};

enum class LastTab { Confirm, CloseWindow, Keep };
enum class Phase { Creating, Ready };

struct Tab {
  TabId id;
  TabId opener;
  TabId previous;
  Phase phase;
};

// Consume once, after the transition. Dispatch closes asynchronously, not
// from inside OnAfterCreated. The view registry belongs to the future host.
struct Effects {
  TabId create = 0;
  std::vector<TabId> defer_close;
  std::uint64_t confirm = 0;
  bool exhausted = false;
};

// One instance per window. No CEF, URLs, storage, timers or UI side effects.
class TabModel {
 public:
  explicit TabModel(TabIds& ids) : ids_(ids) {}
  TabModel(const TabModel&) = delete;
  TabModel& operator=(const TabModel&) = delete;
  const std::vector<Tab>& tabs() const { return tabs_; }
  TabId active() const { return active_; }
  bool stopping() const { return stopping_; }
  bool drained() const { return stopping_ && retired_.empty(); }

  Effects Open(bool activate = true, TabId opener = 0);
  // The browsing strip may change order, not tab ownership. The offline
  // protocol does not expose either operation.
  bool CanChangeOrder() const { return !stopping_ && !replacing_ && !ticket_; }
  Effects OpenAfter(TabId anchor);
  // Rebind the selected position to a fresh pair of views. Retain its
  // opener and child links. Unlike Close, this never creates a closed tab.
  Effects ReplaceActive(TabId expected);
  bool Replacing(TabId id) const { return id > 0 && replacing_ == id; }
  bool Reorder(const std::vector<TabId>& order);
  bool Activate(TabId id);
  bool Cycle(int direction);
  Effects Close(TabId id, LastTab last = LastTab::Confirm);
  Effects Answer(std::uint64_t ticket, bool accepted);
  Effects Shutdown();

  Effects Created(TabId id);
  void Failed(TabId id);
  Effects Closed(TabId id);

 private:
  using Iterator = std::vector<Tab>::iterator;
  Iterator Find(TabId id);
  void Retire(const Tab& tab, Effects& out);
  void Remove(Iterator it, bool failed);
  Effects ReserveReplacement(TabId id, bool preserve_links);
  void CommitReplacement(Iterator old, Phase phase);

  TabIds& ids_;
  std::vector<Tab> tabs_;
  TabId active_ = 0;
  // A keep-last request reserves a replacement without losing the only
  // usable tab on failure. A fresh user selection must survive its arrival.
  bool preserve_links_ = false;
  TabId replacing_ = 0;
  TabId replacement_ = 0;
  std::unordered_map<TabId, Phase> retired_;
  std::uint64_t ticket_ = 0;
  std::uint64_t serial_ = 0;
  bool stopping_ = false;
};

}  // namespace rooted::linux_pilot
