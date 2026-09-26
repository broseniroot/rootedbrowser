#pragma once

#include <windows.h>

#include <string>

#include "include/cef_scheme.h"

std::wstring ExeDirW();
// Same scope for the native empty canvas and the document's boot theme.
std::string RootedUiScopeForUrl(const std::string& url);
// Pretty section URLs (rooted://settings, rooted://history…) → the shared
// rooted://app/<page>.html form; any other URL is returned unchanged.
std::string RootedCanonicalUiUrl(const std::string& url);

// Serves the HTML chrome (tabs/omnibox UI) for rooted://app/* from disk.
// Files live in <exe_dir>\ui (copied there by the build).
class UiSchemeFactory : public CefSchemeHandlerFactory {
 public:
  explicit UiSchemeFactory(std::wstring root) : root_(std::move(root)) {}

  CefRefPtr<CefResourceHandler> Create(
      CefRefPtr<CefBrowser> browser,
      CefRefPtr<CefFrame> frame,
      const CefString& scheme_name,
      CefRefPtr<CefRequest> request) override;

 private:
  std::wstring root_;

  IMPLEMENT_REFCOUNTING(UiSchemeFactory);
  DISALLOW_COPY_AND_ASSIGN(UiSchemeFactory);
};
