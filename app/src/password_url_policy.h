#pragma once
#include <string>

namespace rooted {
// Components must come from CEF's URL parser, never an ad-hoc host parser.
// Only hex digit case is equivalent; do not decode %2F or strip a non-root slash.
inline std::string PasswordEscapeCase(std::string value) {
  auto hex = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); };
  auto upper = [](char c) { return c >= 'a' && c <= 'f' ? static_cast<char>(c - 'a' + 'A') : c; };
  for (size_t i = 0; i + 2 < value.size(); ++i) {
    if (value[i] == '%' && hex(value[i+1]) && hex(value[i+2])) {
      value[i+1] = upper(value[i+1]); value[i+2] = upper(value[i+2]); i += 2;
    }
  }
  return value;
}
inline std::string PasswordURLKey(const std::string& origin, const std::string& path,
    const std::string& query, bool has_query, const std::string& fragment, bool has_fragment) {
  if (origin.empty()) return {};
  return origin + PasswordEscapeCase(path.empty() ? "/" : path) +
      (has_query ? "?" + PasswordEscapeCase(query) : "") +
      (has_fragment ? "#" + PasswordEscapeCase(fragment) : "");
}
}  // namespace rooted
