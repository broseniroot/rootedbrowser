#pragma once

#include <cstddef>
#include <optional>
#include <string>

#include "include/cef_base.h"
#include "tab_model.h"

namespace rooted::linux_pilot {

inline constexpr std::size_t kTabLimit = 12;

struct TabReply {
  Effects effects;
  bool ready = false;
  bool focus = false;
};

// Browser UI thread, after the host has verified the strip browser and its
// current main frame. The host supplies physical view capacity, including
// pending creations and retirements. This is separate from the visible limit.
// A declined request has no effects. Consume effects once;
// focus targets the current active view, never a delayed creation callback.
std::optional<TabReply> DispatchTab(TabModel& model, const CefString& request,
                                    bool can_create = true);

// A fresh event for the strip, not the IPC acknowledgement. The host also
// republishes this after view callbacks; the renderer cannot send callbacks.
std::string TabsJson(const TabModel& model, const std::string& locale);

}  // namespace rooted::linux_pilot
