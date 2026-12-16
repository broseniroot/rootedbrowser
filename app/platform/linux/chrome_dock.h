#pragma once

#include <optional>
#include <string_view>

namespace rooted::linux_pilot {

enum class ChromeDock { Top, Bottom, Left, Right };

inline constexpr std::optional<ChromeDock> ParseChromeDock(std::string_view value) {
  if (value == "top") return ChromeDock::Top;
  if (value == "bottom") return ChromeDock::Bottom;
  if (value == "left") return ChromeDock::Left;
  if (value == "right") return ChromeDock::Right;
  return std::nullopt;
}

inline constexpr const char* ChromeDockName(ChromeDock dock) {
  switch (dock) {
    case ChromeDock::Top: return "top";
    case ChromeDock::Bottom: return "bottom";
    case ChromeDock::Left: return "left";
    case ChromeDock::Right: return "right";
  }
  return "top";
}

inline constexpr bool VerticalDock(ChromeDock dock) {
  return dock == ChromeDock::Left || dock == ChromeDock::Right;
}

inline constexpr bool TrailingDock(ChromeDock dock) {
  return dock == ChromeDock::Bottom || dock == ChromeDock::Right;
}

}  // namespace rooted::linux_pilot
