// No browser, profile scan or network. All files and the only HOME are synthetic.
#include "bookmark_html.h"

#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using rooted::linux_pilot::ReadBookmarkHtml;
int checks = 0;
#define CHECK(condition)                                                       \
  do {                                                                         \
    ++checks;                                                                  \
    if (!(condition)) {                                                        \
      std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #condition);        \
      return false;                                                            \
    }                                                                          \
  } while (false)

const std::string header = "<!DOCTYPE NETSCAPE-Bookmark-file-1>\r\n";
const std::string first = "<DT><A HREF=\"https://one.invalid/?k=1&amp;v=2\" ADD_DATE=\"0\" "
                          "ICON=\"data:image/png;base64,unused\">Мир &amp; &#x1F331;</A>\r\n";
const std::string sample = header + "<DL><p>\n" + first + "</DL><p>\n";

bool Write(const fs::path& file, const std::string& bytes) {
  std::ofstream out(file, std::ios::binary);
  out.write(bytes.data(), bytes.size());
  out.close();
  return out.good() && chmod(file.c_str(), 0600) == 0;
}

bool Paths(const fs::path& base, const fs::path& home, const fs::path& file) {
  const auto folder = file.parent_path();
  CHECK(Write(file, sample));
  const auto outside = base / "outside.html";
  const auto sibling = folder / "other.html";
  CHECK(Write(outside, sample) && Write(sibling, sample));
  CHECK(setenv("HOME", (home.string() + "///").c_str(), 1) == 0);
  CHECK(ReadBookmarkHtml(file));
  CHECK(!ReadBookmarkHtml(outside));
  CHECK(!ReadBookmarkHtml(""));
  CHECK(!ReadBookmarkHtml(file.filename()));
  CHECK(!ReadBookmarkHtml(file.string() + '\0' + ".html"));
  CHECK(!ReadBookmarkHtml("file://" + file.string()));
  CHECK(!ReadBookmarkHtml("https://one.invalid/export.html"));
  CHECK(!ReadBookmarkHtml(folder / "missing.html"));
  CHECK(!ReadBookmarkHtml(folder / "." / file.filename()));
  CHECK(!ReadBookmarkHtml(folder / ".." / folder.filename() / file.filename()));
  CHECK(!ReadBookmarkHtml(folder.string() + "//" + file.filename().string()));
  CHECK(!ReadBookmarkHtml(home.string() + "-copy/other.html"));
  for (const auto* name : {"export", "export.csv", "file.txt", "export.html.desktop", ".bookmarks.html",
                           " export.htm", "a\\b.html", "a:b.html", ".html", "a.html ", "a\n.html",
                           "a\u202e.html", "a\u200b.html", "a\xff.html"}) {
    const auto bad = folder / name;
    CHECK(Write(bad, sample) && !ReadBookmarkHtml(bad));
  }
  for (const auto* name : {".private", "rooted-linux-pilot", "bin", "etc", "SystemD", "applications"}) {
    const auto dir = home / name;
    CHECK(mkdir(dir.c_str(), 0700) == 0 && Write(dir / "b.html", sample));
    CHECK(!ReadBookmarkHtml(dir / "b.html"));
  }
  for (const auto* name : {"XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME",
                           "XDG_STATE_HOME", "XDG_RUNTIME_DIR"}) {
    const auto raw = home / "unused/.." / folder.filename();
    CHECK(setenv(name, raw.c_str(), 1) == 0);
    CHECK(!ReadBookmarkHtml(file));
    CHECK(unsetenv(name) == 0);
  }
  CHECK(ReadBookmarkHtml(file));
  fs::create_directory_symlink(folder, home / "linked");
  fs::create_symlink(outside, folder / "link.html");
  fs::create_symlink(file, folder / "inside.html");
  CHECK(!ReadBookmarkHtml(home / "linked" / file.filename()));
  CHECK(!ReadBookmarkHtml(folder / "link.html"));
  CHECK(!ReadBookmarkHtml(folder / "inside.html"));
  fs::create_hard_link(file, folder / "hard.html");
  CHECK(!ReadBookmarkHtml(folder / "hard.html") && !ReadBookmarkHtml(file));
  CHECK(fs::remove(folder / "hard.html"));
  CHECK(mkfifo((folder / "pipe.html").c_str(), 0600) == 0);
  CHECK(!ReadBookmarkHtml(folder / "pipe.html"));
  CHECK(mkdir((folder / "directory.html").c_str(), 0700) == 0);
  CHECK(!ReadBookmarkHtml(folder / "directory.html"));
  for (auto bits : {0000, 0620, 0602, 0646, 0700, 0610, 0601, 0755}) {
    CHECK(chmod(file.c_str(), bits) == 0 && !ReadBookmarkHtml(file));
  }
  for (auto bits : {0400, 0600, 0640, 0644})
    CHECK(chmod(file.c_str(), bits) == 0 && ReadBookmarkHtml(file));
  CHECK(chmod(folder.c_str(), 0770) == 0 && !ReadBookmarkHtml(file));
  CHECK(chmod(folder.c_str(), 0500) == 0 && ReadBookmarkHtml(file));
  CHECK(chmod(folder.c_str(), 0700) == 0);
  CHECK(chmod(home.c_str(), 0770) == 0 && !ReadBookmarkHtml(file));
  CHECK(chmod(home.c_str(), 0700) == 0 && ReadBookmarkHtml(file));

  // Watch only the unselected sibling. Opening it ourselves afterwards
  // verifies that the absence of events is meaningful on this filesystem.
  const int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  CHECK(fd >= 0);
  CHECK(inotify_add_watch(fd, sibling.c_str(), IN_OPEN | IN_ACCESS | IN_MODIFY) >= 0);
  char events[512];
  CHECK(ReadBookmarkHtml(file));
  CHECK(read(fd, events, sizeof(events)) == -1 && errno == EAGAIN);
  CHECK(ReadBookmarkHtml(sibling));
  CHECK(read(fd, events, sizeof(events)) > 0 && close(fd) == 0);
  CHECK(unsetenv("HOME") == 0 && !ReadBookmarkHtml(file));
  CHECK(setenv("HOME", home.c_str(), 1) == 0);
  return true;
}

bool Parser(const fs::path& file) {
  const auto valid = ReadBookmarkHtml(file);
  CHECK(valid && !valid->skipped && valid->entries.size() == 1);
  CHECK(valid->entries[0].url == "https://one.invalid/?k=1&v=2");
  CHECK(valid->entries[0].title == "Мир & 🌱");
  const auto mixed = file.parent_path() / "export.HtM";
  std::string html = "\xef\xbb\xbf \n<!doctype netscape-bookmark-file-1>\n<DL><p>\n";
  html += "<!--" + first + "--><script>" + first + "</script><style>" + first + "</style>";
  html += first + "<DT><a href='http://two.invalid/'>A &amp;lt; B</a>\n";
  html += "<DT><a href=http://three.invalid/>C</a><DD>folder note\n";
  html += "<DT><a href='https://four.invalid/'><b>Four</b></a>\n";
  html += "<DT><a href='https://one.invalid/?k=1&amp;v=2'>duplicate</a>\n";
  const std::vector<std::string> rejected = {
      "", "ftp://x.invalid", "file:///local", "data:text/plain,text", "javascript:void(0)",
      "rooted://settings", "https://user:pw@one.invalid/", "//relative", "about:blank",
      "https://", "http:///empty", "http://one.invalid/a b", "http://one.invalid/&#9;b",
      "https://one.invalid/\u202e", "https://one.invalid/" + std::string(8192, 'x')};
  for (const auto& url : rejected)
    html += "<DT><a href='" + url + "'>skip</a>\n";
  for (auto n : {1024, 1025, 4097})
    html += "<DT><a href='https://size.invalid/'>" + std::string(n, 'a') + "</a>\n";
  html += "<DT><a href='https://title.invalid/'>hidden&#x202e;direction</a>\n";
  CHECK(Write(mixed, html + "</DL>"));
  const auto parsed = ReadBookmarkHtml(mixed);
  CHECK(parsed && parsed->entries.size() == 6 && parsed->skipped == rejected.size() + 3);
  CHECK(parsed->entries[1].title == "A &lt; B" && parsed->entries[2].title == "C");
  CHECK(parsed->entries[3].title == "Four" && parsed->entries[4].url == valid->entries[0].url);
  CHECK(parsed->entries[5].title == std::string(1024, 'a'));

  for (const auto& text : std::vector<std::string>{
           "", first, "<html>" + sample, "<!--" + header + "-->" + first,
           "<!DOCTYPE HTML>\n" + first, "<!DOCTYPE NETSCAPE-Bookmark-file-11>\n" + first,
           sample + '\0', sample + "\x01", sample + "\xc0\x80", sample + "\xf5\x80\x80\x80",
           sample + "\xe0\x80\x80", sample + "\xed\xa0\x80", sample + "\xf4\x90\x80\x80",
           sample + "\xf0\x80\x80\x80", sample + "\xc2", sample + "\xc2Z"}) {
    CHECK(Write(file, text) && !ReadBookmarkHtml(file));
  }

  std::string many = header;
  for (int i = 0; i < 1000; ++i) many += first;
  CHECK(Write(file, many));
  const auto full = ReadBookmarkHtml(file);
  CHECK(full && full->entries.size() == 1000 && !full->skipped);
  CHECK(Write(file, many + first) && !ReadBookmarkHtml(file));
  CHECK(Write(file, many + "<A>no href</A>") && !ReadBookmarkHtml(file));
  many.resize(4 * 1024 * 1024, ' ');
  CHECK(Write(file, many) && ReadBookmarkHtml(file));
  CHECK(Write(file, many + " ") && !ReadBookmarkHtml(file));
  CHECK(fs::file_size(file) == many.size() + 1);
  return true;
}
}  // namespace

int main() {
  char pattern[] = "/tmp/rooted-bookmark-test-XXXXXX";
  const char* tmp = mkdtemp(pattern);
  if (!tmp) return 1;
  const fs::path base(tmp), home = base / "Проба", folder = home / "Мои файлы";
  const auto file = folder / "Ссылки.HTML";
  for (const auto* key : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME",
                          "XDG_CACHE_HOME", "XDG_RUNTIME_DIR"})
    unsetenv(key);
  const bool ok = mkdir(home.c_str(), 0700) == 0 && mkdir(folder.c_str(), 0700) == 0 &&
                  Paths(base, home, file) && Parser(file);
  fs::remove_all(base);
  if (!ok) return 1;
  std::printf("PASS %d selected bookmark file checks; shared parser, limits, isolation, no browser\n", checks);
  return 0;
}
