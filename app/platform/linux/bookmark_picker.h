#pragma once

#include <vector>

#include "include/internal/cef_string.h"
#include "include/internal/cef_types.h"

namespace rooted::linux_pilot {

// One native RunFileDialog request, never a renderer's file input. The caller
// also checks that the same live Import document still owns the choosing ticket.
class BookmarkPicker {
 public:
  const char* Arm(int ticket, bool ru) {
    ticket_ = ticket;
    title_ = ru ? "ROOTED · Выбрать HTML-закладки" : "ROOTED · Choose HTML bookmarks";
    first_ = true;
    return title_;
  }

  bool Accept(int ticket, cef_file_dialog_mode_t mode, const CefString& title,
              const CefString& hint, const std::vector<CefString>& filters) {
    if (ticket <= 0 || ticket != ticket_ || mode != FILE_DIALOG_OPEN || title != title_ ||
        filters.size() != 2 || filters[0] != ".html" || filters[1] != ".htm") return false;
    // CEF 144 invokes OnFileDialog before and after FileSelectHelper. Only
    // the second pass may supply Chromium's last directory. It is a display
    // hint, NOT the selected file; no part of it is read, logged or returned.
    if (!hint.empty() && (first_ || hint.c_str()[0] != '/')) return false;
    if (!first_) ticket_ = 0;
    first_ = false;
    return true;
  }

 private:
  int ticket_ = 0;
  const char* title_ = "";
  bool first_ = false;
};

}  // namespace rooted::linux_pilot
