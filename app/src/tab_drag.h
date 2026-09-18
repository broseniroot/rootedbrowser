#pragma once
#include <windows.h>
#include <cstdint>
class RootedShell;
bool RootedBeginTabDrag(RootedShell*,int64_t,int,int,int,int);
void RootedCancelTabDrag(RootedShell*);
// Coordinates are physical screen pixels, including negative monitor origins.
RootedShell* RootedCreateTransferWindow(POINT);
