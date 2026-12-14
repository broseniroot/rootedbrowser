#pragma once

#include <algorithm>

#include "include/views/cef_window.h"

namespace rooted::linux_pilot {

// CefDisplay::GetWorkArea and CefWindow::CenterWindow both use DIPs. A second
// division by the desktop scale would shrink the window twice on HiDPI.
inline CefSize PilotWindowSize(const CefRect& work) {
  const auto extent = [](int available, int preferred, int minimum) {
    if (available <= 0) return preferred;
    // Leave room for the frame and compositor on small laptop displays.
    return std::min({preferred, available, std::max(minimum, available - 48)});
  };
  return CefSize(extent(work.width, 1080, 640), extent(work.height, 740, 420));
}

// A 1280x720 panel at 200% may have at most 640x360 usable DIPs.
// Do not let a fixed minimum override the work-area-aware placement.
inline CefSize PilotMinimumSize(const CefRect& work) {
  const auto initial = PilotWindowSize(work);
  return CefSize(std::min(640, initial.width), std::min(420, initial.height));
}

CefSize PilotWindowMinimum(CefRefPtr<CefView> view);
void CenterPilotWindow(CefRefPtr<CefWindow> window);

}  // namespace rooted::linux_pilot
