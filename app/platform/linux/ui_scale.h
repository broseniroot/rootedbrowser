#pragma once

#include <algorithm>
#include <cmath>
#include <string_view>

#include "../../src/omnibox_policy.h"
#include "chrome_dock.h"
#include "include/cef_base.h"

namespace rooted::linux_pilot {

// Only trusted controls use this scale. CefWindow bounds and CEF Views
// coordinates are already DIPs. Never multiply by the monitor DPR here:
// the compositor applies that transform once when it rasterizes the view.
class UiScale final {
 public:
  static constexpr bool Valid(std::string_view value) { return Parse(value) != 0; }
  explicit constexpr UiScale(std::string_view value = "auto")
      : percent_(Valid(value) ? Parse(value) : 100) {}
  constexpr int percent() const { return percent_; }

  // Same conversion as Windows RootedUiZoomLevel (app/src/design.cc).
  double ZoomLevel() const {
    return percent_ == 100 ? 0.0 : std::log(percent_ / 100.0) / std::log(1.2);
  }

  // Bound page-supplied coordinates before rounding. Clamp only coordinates,
  // not native window sizes, which must describe the actual desktop.
  int Dip(double css) const {
    if (!std::isfinite(css)) return 0;
    return static_cast<int>(std::lround(std::clamp(css, -10000., 10000.) * percent_ / 100.));
  }

  constexpr int StripHeight(bool show_bar) const {
    // 34 px tabs + 30 px toolbar (+ 26 px bookmarks). Round upward so a
    // fractional last row is not clipped; avoid rounding three separate rows.
    return ((show_bar ? 90 : 64) * percent_ + 99) / 100;
  }

  int SideStripWidth(int window_width) const {
    // Match the Windows default 264 CSS px, but keep up to 320 DIPs for
    // the site (at least half the viewport on very small displays).
    if (window_width <= 1) return std::max(window_width, 0);
    return std::min(Dip(264), window_width - std::min(320, window_width / 2));
  }

  // The actual Chrome view is a native child, not an overlapping webpage
  // element. Place each panel entirely on the content side of that child.
  CefRect DockPopup(ChromeDock dock, const CefRect& chrome, int width, int height,
                    int desired_width, int desired_height, int offset = 0) const {
    if (chrome.IsEmpty() || width <= 0 || height <= 0 || dock == ChromeDock::Top) return {};
    const int margin = Dip(8);
    if (dock == ChromeDock::Bottom) {
      const int w = std::min(Dip(desired_width), width - 2 * margin);
      const int h = std::min(Dip(desired_height), chrome.y - 2 * margin);
      if (w <= 0 || h <= 0) return {};
      return CefRect(width - w - margin, chrome.y - h - margin, w, h);
    }
    const int start = dock == ChromeDock::Left ? chrome.x + chrome.width : 0;
    const int end = dock == ChromeDock::Right ? chrome.x : width;
    const int top = std::clamp(offset, margin, std::max(margin, height - 2 * margin));
    const int w = std::min(Dip(desired_width), end - start - 2 * margin);
    const int h = std::min(Dip(desired_height), height - top - margin);
    if (w <= 0 || h <= 0) return {};
    return CefRect(dock == ChromeDock::Left ? start + margin : end - w - margin, top, w, h);
  }

  CefRect DockSuggestions(ChromeDock dock, const CefRect& chrome, int width, int height,
                          double x, double top, double bottom, double css_width,
                          int rows, int measured_css) const {
    if (dock == ChromeDock::Top) return Suggestions(width, height, x, bottom, css_width, rows, measured_css);
    if (chrome.IsEmpty() || width <= 0 || height <= 0 || rows < 1 || rows > 12 || css_width <= 0 ||
        !std::isfinite(x) || !std::isfinite(top) || !std::isfinite(bottom) || !std::isfinite(css_width))
      return {};
    const int css = std::min(392, measured_css > 0 ? measured_css : 48 + rows * 44);
    if (VerticalDock(dock)) {
      // A measured popup can use the space alongside the address field,
      // but never move into the trusted controls or below the last margin.
      const int room = height - Dip(css + 8);
      const int y = std::min(chrome.y + Dip(top), room);
      return DockPopup(dock, chrome, width, height, 320, css, y);
    }
    const int anchor = std::min(chrome.y, chrome.y + Dip(top));
    if (anchor <= Dip(8)) return {};
    const int margin = std::min(Dip(8), width / 4);
    const int w = std::min(width - 2 * margin, std::max(Dip(320), Dip(css_width)));
    const int left = std::clamp(chrome.x + Dip(x), margin, std::max(margin, width - w - margin));
    const int end = anchor - Dip(4);
    const int h = std::min(Dip(css), end - margin);
    return w > 0 && h > 0 ? CefRect(left, end - h, w, h) : CefRect{};
  }

  int ChatWidth(int width) const {
    // Windows shell.h / Resize: base dock 410, reserve 320 for the page.
    // Use UI scale once. If the composer would have less than 280 CSS px,
    // do not put an unusable sliver of UI over the page.
    const int page = std::max(320, Dip(320));
    if (width <= page) return 0;
    const int room = width - page;
    return room >= Dip(280) ? std::min(room, Dip(410)) : 0;
  }

  CefRect Menu(int width, int height) const {
    return Card(width, height, Dip(34 + 4), 322, 422);
  }

  CefRect Confirm(int width, int height, bool downloads) const {
    // Same centered card as Windows ShowCloseConfirm. Clamp to the actual
    // client area; do not scale its DIP dimensions a second time.
    if (width <= 0 || height <= 0) return {};
    const int w = std::min(width, Dip(460));
    const int h = std::min(height, Dip(downloads ? 268 : 240));
    return CefRect((width - w) / 2, (height - h) / 2, w, h);
  }

  CefRect Session(int width, int available_height) const {
    // Relative to the content area, below the strip. The ordinary Windows
    // banner is 68 CSS px with an 8 px inset. Narrow layouts retain the
    // explanation and actions instead of hiding what Restore will do.
    if (width <= 0 || available_height <= 0) return {};
    const int margin = Dip(8);
    const int x = std::min(margin, (width - 1) / 2);
    const int y = std::min(margin, (available_height - 1) / 2);
    const int w = width - 2 * x;
    const int css = w > Dip(760) ? 68 : w > Dip(520) ? 116 : w > Dip(360) ? 180 : 246;
    return CefRect(x, y, w, std::min(available_height - 2 * y, Dip(css)));
  }

  CefRect Downloads(int width, int height, bool show_bar) const {
    return Card(width, height, StripHeight(show_bar) + Dip(4), 406, 450);
  }

  CefRect Suggestions(int width, int height, double x, double bottom, double css_width,
                      int rows, int measured_css) const {
    if (width <= 0 || height <= 0 || rows < 1 || rows > 12 || css_width <= 0 ||
        !std::isfinite(x) || !std::isfinite(bottom) || !std::isfinite(css_width)) return {};
    // Use the shared omnibox collision policy. Its DPI parameter describes
    // CSS-to-layout scaling here, not the display's physical DPI.
    const auto box = rooted::PlaceOmnibox(width, height, Dip(x), Dip(bottom),
                                          Dip(css_width), Dip(96));
    const int css = std::min(392, measured_css > 0 ? measured_css : 48 + rows * 44);
    return CefRect(box.x, box.y, box.width, std::min(box.height, Dip(css)));
  }

 private:
  // A saved Windows value of "100" displays as auto. Reject other numeric
  // spellings instead of accepting an arbitrary zoom or platform flag.
  static constexpr int Parse(std::string_view v) {
    return v == "auto" || v == "100" ? 100 : v == "80" ? 80 : v == "90" ? 90 :
           v == "110" ? 110 : v == "125" ? 125 : v == "150" ? 150 :
           v == "175" ? 175 : v == "200" ? 200 : 0;
  }

  CefRect Card(int width, int height, int top, int css_width, int css_height) const {
    const int margin = Dip(8);
    if (width <= margin * 2 || height <= top + margin) return {};
    const int w = std::min(Dip(css_width), width - 2 * margin);
    const int h = std::min(Dip(css_height), height - top - margin);
    return CefRect(width - w - margin, top, w, h);
  }

  int percent_;
};

}  // namespace rooted::linux_pilot
