#pragma once

#include <string>

#include "include/cef_values.h"

// Native half of Rooted Design API v1. The active JSON document and named
// design profiles are stored separately from ordinary browser settings.
struct RootedDesignGeometry {
  std::string tabs_position = "top";  // top | bottom | left | right
  int tab_height = 34;                // CSS px
  int toolbar_height = 30;
  int bookmarks_height = 26;
  int chrome_width = 264;             // vertical mode, CSS px
};

// E3 (8.9.9.9): «Масштаб интерфейса» (settings key uiScale). Scales only the
// browser's own surfaces (window chrome, tabs, toolbar, AI panel, menus,
// popups, rooted:// pages) — never websites, which keep their own zoom.
// RootedUiScale() is 1.0 for "auto" (follow Windows). RootedUiDpi() is the
// window DPI multiplied by that factor and must be used wherever native code
// converts the UI's CSS px to physical pixels. RootedUiZoomLevel() is the CEF
// zoom level (1.2^level) applied to every trusted UI browser.
struct HWND__;
double RootedUiScale();
unsigned int RootedUiDpi(HWND__* window);
double RootedUiZoomLevel();

// Returns the canonical, validated active document. Never returns invalid JSON.
std::string RootedDesignJson();

// Optimistic-concurrency writes. expected_revision < 0 disables the revision
// check. The validator limits depth/bytes and blocks active content. Remote
// loading is accepted only by typography.fontUrl for HTTPS font resources.
bool RootedDesignSave(CefRefPtr<CefDictionaryValue> design,
                      int expected_revision,
                      std::string* saved_json,
                      std::string* error);
bool RootedDesignPatch(CefRefPtr<CefDictionaryValue> patch,
                       int expected_revision,
                       std::string* saved_json,
                       std::string* error);
// Dry-run validation: identical rules to a write, but nothing is persisted.
// revision receives the revision the check ran against (for expectedRevision).
bool RootedDesignValidate(CefRefPtr<CefDictionaryValue> design,
                          int* revision,
                          std::string* error);
bool RootedDesignValidatePatch(CefRefPtr<CefDictionaryValue> patch,
                               int* revision,
                               std::string* error);
bool RootedDesignReset(int expected_revision,
                       std::string* saved_json,
                       std::string* error);

// Named profiles are snapshots of complete valid designs. The public list
// contains metadata only; profile bodies stay in the native profile store.
std::string RootedDesignProfilesJson();
bool RootedDesignProfileSave(const std::string& id,const std::string& name,
                             CefRefPtr<CefDictionaryValue> design,int expected_revision,
                             std::string* saved_design_json,std::string* profiles_json,std::string* error);
bool RootedDesignProfileRename(const std::string& id,
                               const std::string& name,
                               std::string* profiles_json,
                               std::string* error);
bool RootedDesignProfileDelete(const std::string& id,
                               std::string* profiles_json,
                               std::string* error);
bool RootedDesignProfileActivate(const std::string& id,
                                 int expected_design_revision,
                                 std::string* saved_design_json,
                                 std::string* profiles_json,
                                 std::string* error);

RootedDesignGeometry RootedDesignCurrentGeometry();

// Parsed snapshot of the active document, re-parsed only when it changes.
// Shared and READ-ONLY: never modify it (use Copy(false) for a mutable copy).
// Use it instead of CefParseJSON(RootedDesignJson()) on hot paths.
CefRefPtr<CefDictionaryValue> RootedDesignDocument();

// A CSS token from the current document (for native drag/devtools colors).
// Empty means "use the built-in palette".
std::string RootedDesignToken(const std::string& name);
void RootedDesignIconPalette(std::string* foreground,std::string* background);
