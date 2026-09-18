#pragma once
#include <algorithm>
namespace rooted {
// Stable page viewport while a fixed-width AI window slides over its right edge.
// Native final layout is committed once on completion, never once per frame.
inline int AIPageRight(int left, int right, int visible_panel, bool moving) {
  return (std::max)(left, right - (moving ? 0 : (std::max)(0, visible_panel)));
}
}
