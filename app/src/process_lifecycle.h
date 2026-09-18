#pragma once
#include "include/cef_command_line.h"
// Job contains only CEF helper processes launched by this instance, not the
// browser process itself, unrelated browsers, or applications opened by users.
void RootedInitializeProcessLifecycle();
void RootedPrepareChildCommand(CefRefPtr<CefCommandLine> command);
void RootedEnterChildLifecycle(CefRefPtr<CefCommandLine> command);
void RootedArmExitDeadline();
void RootedCancelExitDeadline();
void RootedFinishProcessLifecycle();
