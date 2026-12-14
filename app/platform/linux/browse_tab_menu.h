#pragma once

#include <algorithm>
#include <chrono>
#include <optional>
#include <utility>
#include <vector>

#include "tab_model/tab_model.h"

namespace rooted::linux_pilot {

// Unlike a web page's standard editing menu, only the trusted strip can
// nominate a tab. The renderer cannot submit any of the native menu IDs.
enum class TabAction { NewRight, Reload, Duplicate, Mute, Close, CloseOthers, CloseRight, Reopen };

struct TabMenuItem {
  TabAction action;
  const char* label;
  bool enabled;
  bool separator = false;
  int key = 0;
};

// Mirror the Windows tab menu without the cross-window move operation.
struct TabMenuInput {
  bool web;
  bool muted;
  bool spare;
  bool under_limit;
  bool more;
  bool right;
  bool reopen;
  bool keep_last = true;  // only replacement requires a spare browser
};

inline std::vector<TabMenuItem> TabOptions(const TabMenuInput& state, bool ru) {
  const bool create = state.spare && state.under_limit;
  return {
      {TabAction::NewRight, ru ? "Новая вкладка справа" : "New tab to the right", create},
      {TabAction::Reload, ru ? "Перезагрузить" : "Reload", true, true, 'R'},
      {TabAction::Duplicate, ru ? "Дублировать" : "Duplicate tab", create},
      {TabAction::Mute, state.muted ? (ru ? "Включить звук на вкладке" : "Unmute tab") :
                                (ru ? "Отключить звук на вкладке" : "Mute tab"), state.web},
      {TabAction::Close, ru ? "Закрыть" : "Close", state.more || state.spare || !state.keep_last, true, 'W'},
      {TabAction::CloseOthers, ru ? "Закрыть другие вкладки" : "Close other tabs", state.more},
      {TabAction::CloseRight, ru ? "Закрыть вкладки справа" : "Close tabs to the right", state.right},
      {TabAction::Reopen, ru ? "Открыть закрытую вкладку" : "Reopen closed tab",
          create && state.reopen, true, 'T'}};
}

struct TabSelection {
  TabId target = 0;
  std::vector<TabId> order;

  bool Matches(const TabModel& model) const {
    const auto& tabs = model.tabs();
    return target > 0 && model.CanChangeOrder() && order.size() == tabs.size() &&
           std::equal(order.begin(), order.end(), tabs.begin(),
                      [](TabId id, const Tab& tab) { return id == tab.id; }) &&
           std::any_of(tabs.begin(), tabs.end(), [this](const Tab& t) {
             return t.id == target && t.phase == Phase::Ready;
           });
  }

  // Compute the exact list from the order shown to the user, not from
  // whichever tab becomes active while the native menu is on screen.
  std::vector<TabId> ToClose(TabAction action) const {
    std::vector<TabId> result;
    bool right = false;
    for (const auto id : order) {
      if (id == target) {
        if (action == TabAction::Close) result.push_back(id);
        right = true;
      } else if (action == TabAction::CloseOthers || (right && action == TabAction::CloseRight)) {
        result.push_back(id);
      }
    }
    if (!right) result.clear();
    return result;
  }
};

class StripContext {
 public:
  using Clock = std::chrono::steady_clock;

  void Reset() {
    selection_ = {};
    opened_ = false;
  }

  bool Point(const TabModel& model, TabId id, Clock::time_point now) {
    Reset();
    if (!id) return true;  // pointer landed outside a tab
    TabSelection candidate;
    candidate.target = id;
    for (const auto& t : model.tabs()) candidate.order.push_back(t.id);
    if (!candidate.Matches(model)) return false;
    selection_ = std::move(candidate);
    at_ = now;
    return true;
  }

  TabId Begin(const TabModel& model, Clock::time_point now) {
    if (opened_ || now < at_ || now - at_ >= std::chrono::seconds(5) ||
        !selection_.Matches(model)) {
      Reset();
      return 0;
    }
    opened_ = true;
    return selection_.target;
  }

  std::optional<TabSelection> Take(const TabModel& model) {
    const bool valid = opened_ && selection_.Matches(model);
    auto snapshot = std::move(selection_);
    Reset();
    if (!valid) return std::nullopt;
    return snapshot;
  }

 private:
  TabSelection selection_;
  Clock::time_point at_{};
  bool opened_ = false;
};

}  // namespace rooted::linux_pilot
