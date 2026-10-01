#pragma once
// BUGS-r8955 §10: Windows taskbar identity and jump list (Win32 Shell API,
// modelled on chrome/browser/win/jumplist.cc). Not a CEF feature.
#include <deque>
#include <string>

// No explicit AppUserModelID (see jumplist.cc): ROOTED shares the identity of
// the user's pinned shortcut, so the jump list appears on that one button.
// Debounced (3 s) rebuild of «Часто посещаемые» + «Недавно закрытые» +
// «Задачи» (new tab/window/private window, sections). UI thread only.
void RootedJumpListSetAppId();  // stamp kRootedAppUserModelId on this process
void RootedJumpListScheduleUpdate(const std::deque<std::string>& recently_closed);
// History changed («Часто посещаемые»): debounced rebuild, closed list kept.
void RootedJumpListTouch();
// Immediate rebuild (startup / shutdown).
void RootedJumpListUpdateNow(const std::deque<std::string>& recently_closed);

// Only used to recognise the round-3 Start menu shortcut for removal.
inline constexpr wchar_t kRootedLegacyAppUserModelId[] = L"Rooted.Browser";
