#include "bookmark_html.h"

#include <cerrno>
#include <string_view>
#include <utility>

#include "../../src/bookmark_html.h"
#include "selected_file.h"

namespace rooted::linux_pilot {
namespace {
using namespace selected_file;
constexpr size_t kFileLimit = 4 * 1024 * 1024;
constexpr size_t kLinkLimit = 1000;
constexpr size_t kTitleLimit = 1024;

// The dialog supplies a pathname, not a trusted stream. Revalidate both
// ends of the read. Never open a FIFO, device, link or another user's file.
bool Regular(const struct stat& st) {
  return S_ISREG(st.st_mode) && st.st_uid == geteuid() && st.st_nlink == 1 &&
         (st.st_mode & 0400) && !(st.st_mode & (07000 | 0111 | 0022)) &&
         st.st_size > 0 && st.st_size <= static_cast<off_t>(kFileLimit);
}

bool Matches(const struct stat& before, const struct stat& after) {
  return Regular(after) && SameNode(before, after) &&
         before.st_mode == after.st_mode && before.st_size == after.st_size &&
         before.st_mtim.tv_sec == after.st_mtim.tv_sec &&
         before.st_mtim.tv_nsec == after.st_mtim.tv_nsec &&
         before.st_ctim.tv_sec == after.st_ctim.tv_sec &&
         before.st_ctim.tv_nsec == after.st_ctim.tv_nsec;
}

bool ReadSelected(const std::string& path, std::string& text) {
  Selection selected;
  if (!selected.OpenParent(path, Intent::ReadExport)) return false;
  const auto* leaf = selected.filename.c_str();
  // Even the metadata-only probe must not cross a mount at the leaf.
  constexpr int probe = O_PATH | O_CLOEXEC | O_NOFOLLOW;
  Fd meta(OpenLocal(selected.parent.Get(), leaf, probe));
  struct stat named {}, held {};
  if (fstat(meta.Get(), &named) || !Regular(named)) return false;
  Fd file(OpenLocal(selected.parent.Get(), leaf,
                    O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOCTTY | O_NOFOLLOW));
  if (fstat(file.Get(), &held) || !Matches(named, held)) return false;

  // One extra byte for EOF detection; never follow a growing export.
  text.resize(static_cast<size_t>(held.st_size) + 1);
  size_t used = 0;
  while (used < text.size()) {
    const auto count = read(file.Get(), text.data() + used, text.size() - used);
    if (count < 0 && errno == EINTR) continue;
    if (count < 0) return false;
    if (!count) break;
    used += static_cast<size_t>(count);
  }
  if (used + 1 != text.size()) return false;
  text.resize(used);

  Selection current;
  struct stat parent {}, again {}, final_file {}, final_name {};
  if (fstat(file.Get(), &final_file) || !Matches(held, final_file) ||
      !current.OpenParent(path, Intent::ReadExport) ||
      fstat(selected.parent.Get(), &parent) ||
      fstat(current.parent.Get(), &again) || !SameNode(parent, again)) return false;
  Fd last(OpenLocal(current.parent.Get(), leaf, probe));
  return fstat(last.Get(), &final_name) == 0 && Matches(held, final_name);
}
}  // namespace

std::optional<BookmarkInput> ReadBookmarkHtml(const std::string& selected) {
  std::string contents;
  if (!ReadSelected(selected, contents)) return std::nullopt;

  std::string_view document(contents);
  if (document.substr(0, 3) == "\xef\xbb\xbf") document.remove_prefix(3);
  while (!document.empty() && HtmlSpace(document.front())) document.remove_prefix(1);
  constexpr std::string_view header = "<!doctype netscape-bookmark-file-1>";
  if (!HtmlEquals(document.substr(0, header.size()), header) ||
      !selected_file::ValidText(document, true)) return std::nullopt;

  // Same bounded, non-executing parser as Windows. In particular decode
  // entities just once, ignore scripts/styles/comments and never load icons.
  auto parsed = rooted::ParseBookmarkHtml(document, [] { return false; });
  if (!parsed.error.empty() || parsed.bookmarks.size() + parsed.skipped > kLinkLimit)
    return std::nullopt;
  BookmarkInput out;
  out.skipped = parsed.skipped;
  for (auto& entry : parsed.bookmarks) {
    if (entry.title.size() > kTitleLimit || !selected_file::ValidText(entry.url) ||
        !selected_file::ValidText(entry.title)) {
      ++out.skipped;
      continue;
    }
    out.entries.push_back({std::move(entry.url), std::move(entry.title)});
  }
  return out;
}

}  // namespace rooted::linux_pilot
