#pragma once
#include <windows.h>
class RootedShell;
void RootedLayoutDevTools(RootedShell*,int,RECT&);
void RootedRefreshDevTools(RootedShell*);
void RootedCloseDevTools(RootedShell*);

void RootedRequestDevToolsLayout(RootedShell*);

void RootedTransferDevTools(RootedShell*,RootedShell*,int browserId);
