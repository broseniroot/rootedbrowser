#pragma once
// Installer integration, stage 1 of docs/INSTALLER-PLAN.md: launch argument
// normalisation, profile marker, one-shot setup handoff, default-browser
// state, shortcut icons and the uninstall-prepare switch. No CEF types here so
// the early switches run before CefInitialize.
#include <windows.h>
#include <string>

// "%1" from the registered command (`rooted.exe -- "%1"`): an existing local
// file path becomes a file:/// URL, anything else (http(s), rooted://, …)
// passes through unchanged. Surrounding quotes are dropped.
std::wstring RootedNormalizeLaunchArgument(const std::wstring& raw);

// <dataDir>\.rooted-profile: {"product":"ROOTED","schema":1,"lastVersion":..}.
// The installer looks for it to offer «continue with data» / «clean profile».
void RootedWriteProfileMarker(const std::wstring& data_dir);

// HKCU\Software\Rooted\Setup, written by the installer and consumed once on
// the first start after install (values are deleted after reading).
struct RootedSetupHandoff {
  bool present = false;
  bool profile_reused = false;     // «продолжить с данными»: never auto-import
  std::wstring import_from;        // browser id for the import wizard, or empty
  bool transfer_extension = false; // show transfer-extension instructions
};
// Inspect installer preferences without consuming them on a private, URL,
// restore or interrupted first launch.
RootedSetupHandoff RootedPeekSetupHandoff();
RootedSetupHandoff RootedConsumeSetupHandoff();
// Pending handoff for the UI, as JSON (empty object once consumed by the UI).
std::string RootedSetupHandoffJson();
void RootedSetupHandoffClear();

// Default browser (settings page). state: "default" | "registered" (installed
// but not default) | "unregistered" (portable build, no registry entries).
std::string RootedDefaultBrowserStateJson();
bool RootedOpenDefaultBrowserSettings();

// Keeps Start menu / Desktop / pinned shortcuts that point at this exe on the
// current custom logo icon (dynamic theme icon).
void RootedUpdateShortcutIcons(const std::wstring& icon_path);

// `rooted.exe --rooted-uninstall-prepare`: run by the uninstaller before files
// are removed. Clears the jump list and pinned-icon cache files; never touches
// user data. Returns the process exit code.
int RootedUninstallPrepareMain();
