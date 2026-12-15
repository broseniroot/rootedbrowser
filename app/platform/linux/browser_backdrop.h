#pragma once

#include <string_view>

#include "include/cef_base.h"

namespace rooted::linux_pilot {

// Shared ROOTED canvas values (--bg in app/ui-source/common.css). The
// native colour is only an input for matching the user's System setting.
constexpr cef_color_t BrowseCanvas(std::string_view theme, cef_color_t native_background) {
  const bool native_light = CefColorGetA(native_background) == 255 &&
      299 * CefColorGetR(native_background) + 587 * CefColorGetG(native_background) +
      114 * CefColorGetB(native_background) >= 128000;
  return theme == "light" || (theme == "system" && native_light) ? 0xfff3f5ef : 0xff131916;
}

// CEF applies this not only before the first frame, but also to documents
// with an unspecified background. Never apply the local canvas to websites
// or to popups whose surfaces have their own presentation.
constexpr cef_color_t BrowseFirstFrame(bool local_document, bool overlay, cef_color_t canvas) {
  return local_document && !overlay ? canvas : 0;
}

}  // namespace rooted::linux_pilot
