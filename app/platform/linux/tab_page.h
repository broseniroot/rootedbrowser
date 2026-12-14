#pragma once

#include <string>

namespace rooted::linux_pilot {

inline constexpr char kStripUrl[] = "rooted://app/index.html";
inline constexpr int kStripHeight = 56;

// The generated index is shared with Windows. Only this in-memory copy is bound
// to the local-only strip. Fail closed on a changed or ambiguous template.
std::string MakeStrip(std::string html, const std::string& locale);

bool SupportsLocalPage(const std::string& script);
std::string MakeTabContent(std::string html, const std::string& locale);

struct StripAsset {
  const char* file;
  const char* mime;
};

const StripAsset* FindStripAsset(const std::string& url);

}  // namespace rooted::linux_pilot
