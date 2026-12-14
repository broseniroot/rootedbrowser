#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace rooted::linux_pilot {

struct BookmarkEntry {
  std::string url;
  std::string title;
};

struct BookmarkInput {
  std::vector<BookmarkEntry> entries;
  size_t skipped = 0;
};

// Call on a file worker, only after one explicit native chooser result.
// No rendering, profile lookup, external request or insertion here. The
// caller still must canonicalize using CEF, show a preview and recheck
// the active document, consent, duplicates and capacity before applying.
std::optional<BookmarkInput> ReadBookmarkHtml(const std::string& selected);

}  // namespace rooted::linux_pilot
