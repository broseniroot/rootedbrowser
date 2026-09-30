#pragma once
// BUGS-r8955 §10: Windows taskbar identity and jump list (Win32 Shell API,
// modelled on chrome/browser/win/jumplist.cc). Not a CEF feature.
#include <deque>
#include <string>

// Must run before the first window is created: groups every ROOTED window
// under one taskbar button and binds the jump list to that identity.
void RootedJumpListSetAppId();
// Debounced (3 s) rebuild of «Задачи» + «Недавно закрытые». UI thread only.
void RootedJumpListScheduleUpdate(const std::deque<std::string>& recently_closed);
// Immediate rebuild (startup / shutdown).
void RootedJumpListUpdateNow(const std::deque<std::string>& recently_closed);

inline constexpr wchar_t kRootedAppUserModelId[] = L"Rooted.Browser";
