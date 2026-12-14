#pragma once
// 8.9.10.13 (OSR-PLAN stage 4): «выключение кинескопа» when a window closes
// (docs/osr-demos/rooted-popups-motion-demo, @keyframes crtoff + crtflash,
// 680 ms; keyframes 40/66/100 % with cubic-bezier(.6,0,.4,1) per segment as in
// the demo). The client area is captured (PrintWindow) right before the
// window hides; a topmost click-through layered window on its own thread plays
// the snapshot collapsing into a line and a point. Blank capture, motion off
// or kill switch osr-close-off = the old instant hide.
#include <windows.h>

// Captures and starts the CRT; returns once the first frame is on screen
// (≤ 120 ms) so the caller can hide the real window without a gap.
bool RootedCrtStart(HWND main);
// Before CefShutdown: lets running CRTs finish (≤ 1 s in total).
void RootedCrtWait();
