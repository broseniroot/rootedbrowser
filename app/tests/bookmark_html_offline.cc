// Executes the production bounded parser; no browser, Windows or user files.
#include "../src/bookmark_html.h"
#include <cassert>
#include <iostream>
#include <sstream>
#include <random>
int main() {
  using namespace rooted;
  int tests = 0;
  const auto parse = [](const std::string& html) { return ParseBookmarkHtml(html, [] { return false; }); };
  const auto check = [&](bool good) { assert(good); ++tests; };
  auto r = parse("<!DOCTYPE NETSCAPE-Bookmark-file-1><DL><p><DT><A HREF=\"https://example.test/?a=1&amp;b=2\">A &amp; B</A></DL>");
  check(r.error.empty() && r.bookmarks.size() == 1 && r.bookmarks[0].url == "https://example.test/?a=1&b=2" && r.bookmarks[0].title == "A & B");
  r = parse("<a href='http://example.test/'>line\n<b>two</b></a><A HREF=https://other.test/>Other</A>");
  check(r.bookmarks.size() == 2 && r.bookmarks[0].title == "line\ntwo");
  check(DecodeBookmarkHtml("&amp;lt; &#39; &#x1f600; &unknown;") == "&lt; ' \xf0\x9f\x98\x80 &unknown;");
  check(DecodeBookmarkHtml("&#0;&#xD800;") == "\xef\xbf\xbd\xef\xbf\xbd");
  check(DecodeBookmarkHtml("&#9999999999999999; &#xzz; &") == "&#9999999999999999; &#xzz; &");
  r = parse("<!--<a href='https://bad.test/'>bad</a>--><script><a href='https://bad.test/'>bad</a></script><style><a href='https://bad.test/'>bad</a></style><a href='https://ok.test/'>ok</a>");
  check(r.bookmarks.size() == 1 && r.bookmarks[0].url == "https://ok.test/");
  for (const auto* url : {"javascript:alert(1)", "data:text/html,bad", "file:///tmp/x", "rooted://settings", "https://", "https:///bad", "https://name:secret@host/", "https://host/a&#10;b", "https://host/a\\b", "https://host/a b"}) {
    r = parse(std::string("<a href='") + url + "'>x</a>"); check(r.bookmarks.empty() && r.skipped == 1);
  }
  check(BookmarkWebUrl("HTTPS://example.test/"));
  r = parse("<a xhref='https://bad.test/' href='https://ok.test/' href='https://other.test/'>ok</a>");
  check(r.bookmarks.size() == 1 && r.bookmarks[0].url == "https://ok.test/");
  r = parse("<a data-note='x>y' href='https://ok.test/'>ok</a>");
  check(r.bookmarks.size() == 1 && r.bookmarks[0].title == "ok");
  r = parse("<a href='https://ok.test/'>" + std::string(kBookmarkTitleBytes + 1, 'x') + "</a><a href='https://next.test/'>next</a>");
  check(r.bookmarks.size() == 1 && r.skipped == 1);
  r = parse("<a href='https://ok.test/" + std::string(kBookmarkUrlBytes, 'x') + "'>x</a>");
  check(r.bookmarks.empty() && r.skipped == 1);
  std::string many;
  for (size_t i = 0; i < kBookmarkHtmlLinks; ++i) many += "<a href='https://ok.test/'>x</a>";
  check(parse(many).bookmarks.size() == kBookmarkHtmlLinks);
  check(parse(many + "<a href='https://extra.test/'>x</a>").error == "too_many_bookmarks");
  check(parse(std::string(kBookmarkHtmlBytes + 1, 'x')).error == "bookmarks_file_too_large");
  std::istringstream exact(std::string(kBookmarkHtmlBytes, 'x'));
  check(ReadBookmarkHtml(exact, [] { return false; }).error.empty());
  std::istringstream oversized(std::string(kBookmarkHtmlBytes + 1, 'x'));
  check(ReadBookmarkHtml(oversized, [] { return false; }).error == "bookmarks_file_too_large");
  std::istringstream broken; broken.setstate(std::ios::badbit);
  check(ReadBookmarkHtml(broken, [] { return false; }).error == "bookmarks_read_failed");
  check(ParseBookmarkHtml(many, [] { return true; }).error == "cancelled");
  int calls = 0;
  r = ParseBookmarkHtml(many, [&] { return ++calls > 5; });
  check(r.error == "cancelled" && r.bookmarks.empty());
  check(parse("<a href='https://ok.test/'>" + std::string(1000000, 'x') + "</a>").skipped == 1);
  check(parse("<a " + std::string(1000000, 'x')).bookmarks.empty());
  // Deterministic malformed-input smoke; production parser, not a second model.
  std::mt19937 random(8930);
  const std::string alphabet = "<>=/\"'&;#aAHREF012 \r\nscript";
  for (int n = 0; n < 5000; ++n) {
    std::string input; for (unsigned len = random() % 400; len; --len) input += alphabet[random() % alphabet.size()];
    const auto value = parse(input); assert(value.bookmarks.size() <= kBookmarkHtmlLinks);
    for (const auto& b : value.bookmarks) assert(BookmarkWebUrl(b.url) && b.title.size() <= kBookmarkTitleBytes);
  }
  check(true);
  std::cout << "Production HTML parser: " << tests << " checks passed, including 5000 deterministic malformed inputs.\n";
}
