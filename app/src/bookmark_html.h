#pragma once
// Bounded, non-executing Netscape bookmark HTML reader. Not a general HTML DOM.
// No regex recursion, scripts, network access or storage side effects.
#include <cstdint>
#include <istream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rooted {
constexpr size_t kBookmarkHtmlBytes = 8 * 1024 * 1024;
constexpr size_t kBookmarkHtmlLinks = 10000;
constexpr size_t kBookmarkUrlBytes = 8192;
constexpr size_t kBookmarkTitleBytes = 4096;
struct HtmlBookmark { std::string url, title; };
struct BookmarkHtmlResult {
  std::vector<HtmlBookmark> bookmarks;
  size_t skipped = 0;
  std::string error;
};
inline char HtmlLower(char c) { return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c; }
inline bool HtmlSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f'; }
inline bool HtmlEquals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) if (HtmlLower(a[i]) != b[i]) return false;
  return true;
}
inline void HtmlUtf8(std::string& out, uint32_t cp) {
  if (!cp || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) cp = 0xfffd;
  if (cp < 0x80) out += char(cp);
  else if (cp < 0x800) { out += char(0xc0 | (cp >> 6)); out += char(0x80 | (cp & 63)); }
  else if (cp < 0x10000) { out += char(0xe0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 63)); out += char(0x80 | (cp & 63)); }
  else { out += char(0xf0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 63)); out += char(0x80 | ((cp >> 6) & 63)); out += char(0x80 | (cp & 63)); }
}
inline std::string DecodeBookmarkHtml(std::string_view input) {
  std::string out;
  for (size_t i = 0; i < input.size(); ++i) {
    if (input[i] != '&') { out += input[i]; continue; }
    size_t end = i + 1;
    while (end < input.size() && end - i <= 12 && input[end] != ';') ++end;
    if (end == input.size() || end - i > 12) { out += '&'; continue; }
    const auto entity = input.substr(i + 1, end - i - 1);
    uint32_t cp = 0;
    bool known = true;
    if (HtmlEquals(entity, "amp")) cp = '&';
    else if (HtmlEquals(entity, "quot")) cp = '"';
    else if (HtmlEquals(entity, "apos")) cp = '\'';
    else if (HtmlEquals(entity, "lt")) cp = '<';
    else if (HtmlEquals(entity, "gt")) cp = '>';
    else if (HtmlEquals(entity, "nbsp")) cp = 160;
    else if (!entity.empty() && entity[0] == '#') {
      size_t pos = 1; unsigned base = 10;
      if (pos < entity.size() && HtmlLower(entity[pos]) == 'x') { base = 16; ++pos; }
      known = pos < entity.size();
      for (; pos < entity.size() && known; ++pos) {
        const char c = HtmlLower(entity[pos]);
        const unsigned digit = c >= '0' && c <= '9' ? unsigned(c - '0') :
            (c >= 'a' && c <= 'f' ? unsigned(c - 'a' + 10) : 16);
        if (digit >= base || cp > (0x10ffffU - digit) / base) known = false;
        else cp = cp * base + digit;
      }
    } else known = false;
    if (known) { HtmlUtf8(out, cp); i = end; } else out += '&';
  }
  return out; // Single pass: &amp;lt; must remain &lt;, not turn into '<'.
}
inline bool BookmarkWebUrl(const std::string& url) {
  if (url.empty() || url.size() > kBookmarkUrlBytes) return false;
  size_t prefix = 0;
  if (url.size() >= 8 && HtmlEquals(std::string_view(url).substr(0, 8), "https://")) prefix = 8;
  else if (url.size() >= 7 && HtmlEquals(std::string_view(url).substr(0, 7), "http://")) prefix = 7;
  if (!prefix || prefix == url.size()) return false;
  const auto end = url.find_first_of("/?#", prefix);
  const auto authority = url.substr(prefix, end == std::string::npos ? end : end - prefix);
  if (authority.empty() || authority.find('@') != std::string::npos) return false;
  for (unsigned char c : url) if (c <= 0x20 || c == 0x7f || c == '\\' || c == '"' || c == '<' || c == '>') return false;
  return true; // The native import worker additionally validates with CefParseURL.
}
template<class Cancelled>
BookmarkHtmlResult ParseBookmarkHtml(std::string_view html, Cancelled cancelled) {
  BookmarkHtmlResult result;
  if (html.size() > kBookmarkHtmlBytes) { result.error = "bookmarks_file_too_large"; return result; }
  std::string url, title, raw;
  bool anchor = false, overflow = false;
  size_t anchors = 0;
  auto finish = [&]() {
    if (!anchor) return;
    auto decodedUrl = DecodeBookmarkHtml(url), decodedTitle = DecodeBookmarkHtml(title);
    if (overflow || decodedTitle.size() > kBookmarkTitleBytes || !BookmarkWebUrl(decodedUrl)) ++result.skipped;
    else result.bookmarks.push_back({std::move(decodedUrl), std::move(decodedTitle)});
    anchor = false; url.clear(); title.clear(); overflow = false;
  };
  for (size_t i = 0; i < html.size();) {
    if (cancelled()) { result.bookmarks.clear(); result.error = "cancelled"; return result; }
    if (html[i] != '<') {
      size_t end = html.find('<', i); if (end == std::string_view::npos) end = html.size();
      if (anchor && raw.empty()) {
        if (end - i > kBookmarkTitleBytes - title.size()) overflow = true;
        else title.append(html.substr(i, end - i));
      }
      i = end; continue;
    }
    if (raw.empty() && html.substr(i, 4) == "<!--") {
      const size_t end = html.find("-->", i + 4); i = end == std::string_view::npos ? html.size() : end + 3; continue;
    }
    size_t end = i + 1; char quote = 0;
    for (; end < html.size(); ++end) {
      const char c = html[end];
      if (quote) { if (c == quote) quote = 0; }
      else if (c == '\'' || c == '"') quote = c;
      else if (c == '>') break;
    }
    if (end == html.size()) break;
    auto tag = html.substr(i + 1, end - i - 1); i = end + 1;
    size_t p = 0; while (p < tag.size() && HtmlSpace(tag[p])) ++p;
    const bool closing = p < tag.size() && tag[p] == '/'; if (closing) ++p;
    const size_t start = p;
    while (p < tag.size() && !HtmlSpace(tag[p]) && tag[p] != '/') ++p;
    const auto name = tag.substr(start, p - start);
    if (!raw.empty()) { if (closing && HtmlEquals(name, raw)) raw.clear(); continue; }
    if (!closing && (HtmlEquals(name, "script") || HtmlEquals(name, "style"))) {
      raw = HtmlEquals(name, "script") ? "script" : "style"; continue;
    }
    if (!HtmlEquals(name, "a")) continue;
    if (closing) { finish(); continue; }
    finish();
    if (++anchors > kBookmarkHtmlLinks) { result.bookmarks.clear(); result.error = "too_many_bookmarks"; return result; }
    anchor = true; bool hasHref = false;
    while (p < tag.size()) {
      while (p < tag.size() && (HtmlSpace(tag[p]) || tag[p] == '/')) ++p;
      const size_t attrStart = p;
      while (p < tag.size() && !HtmlSpace(tag[p]) && tag[p] != '=' && tag[p] != '/') ++p;
      if (p == attrStart) { ++p; continue; }
      const auto attr = tag.substr(attrStart, p - attrStart);
      while (p < tag.size() && HtmlSpace(tag[p])) ++p;
      if (p == tag.size() || tag[p] != '=') continue;
      ++p; while (p < tag.size() && HtmlSpace(tag[p])) ++p;
      char q = 0; if (p < tag.size() && (tag[p] == '\'' || tag[p] == '"')) q = tag[p++];
      const size_t valueStart = p;
      while (p < tag.size() && (q ? tag[p] != q : !HtmlSpace(tag[p]))) ++p;
      if (HtmlEquals(attr, "href") && !hasHref) {
        hasHref = true;
        if (p - valueStart > kBookmarkUrlBytes) overflow = true;
        else url.assign(tag.substr(valueStart, p - valueStart));
      }
      if (q && p < tag.size()) ++p;
    }
  }
  finish();
  return result;
}
template<class Cancelled>
BookmarkHtmlResult ReadBookmarkHtml(std::istream& file, Cancelled cancelled) {
  std::string html; char buffer[16384];
  while (file) {
    if (cancelled()) { BookmarkHtmlResult r; r.error = "cancelled"; return r; }
    file.read(buffer, sizeof(buffer));
    const size_t count = static_cast<size_t>(file.gcount());
    if (count > kBookmarkHtmlBytes - html.size()) { BookmarkHtmlResult r; r.error = "bookmarks_file_too_large"; return r; }
    html.append(buffer, count);
  }
  if (file.bad() || (!file.eof() && file.fail())) { BookmarkHtmlResult r; r.error = "bookmarks_read_failed"; return r; }
  return ParseBookmarkHtml(html, cancelled);
}
} // namespace rooted
