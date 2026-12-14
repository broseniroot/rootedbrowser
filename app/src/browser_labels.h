#pragma once
#include <string>
#include <string_view>
#include "ui_profile.h"

// Snapshot one locale for the entire menu, including accelerator-bearing items.
// The labels contain only application-owned copy; never translate selected text.
class RootedBrowserLabels {
 public:
  explicit constexpr RootedBrowserLabels(std::string_view locale)
      : russian_(locale == "ru-RU") {}

  template <class Char>
  constexpr const Char* operator()(const Char* english, const Char* russian) const {
    return russian_ ? russian : english;
  }

  std::wstring Search(const std::wstring& selection, const std::wstring& engine) const {
    // Win32 menu captions use & to mark a mnemonic. Escape the display copy,
    // not the selection used by the search command.
    std::wstring caption;
    for (const wchar_t ch : selection) {
      if (ch == L'&') caption += L'&';
      caption += ch;
    }
    return russian_ ? L"Искать «" + caption + L"» в " + engine
                    : L"Search " + engine + L" for “" + caption + L"”";
  }

 private:
  bool russian_;
};

inline RootedBrowserLabels BrowserLabels() {
  return RootedBrowserLabels(RootedUi().locale());
}
