#pragma once
#include <windows.h>
class RootedShell;
void RootedLayoutDevTools(RootedShell*,int,RECT&);
void RootedRefreshDevTools(RootedShell*);
void RootedCloseDevTools(RootedShell*);
// Closes the DevTools window inspecting this browser (tab is being closed).
void RootedCloseDevToolsForBrowser(int browserId);

void RootedRequestDevToolsLayout(RootedShell*);

void RootedTransferDevTools(RootedShell*,RootedShell*,int browserId);
