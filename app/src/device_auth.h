#pragma once
#include <windows.h>
#include <functional>
#include <string>

// TID_UI -> Windows-owned verification -> exactly one TID_UI completion.
// No device credential enters CEF/JavaScript, the vault, logs or disk.
// Verification never grants authority by itself; callers recheck their live page.
void RootedVerifyDevice(HWND owner, std::function<void(bool, const std::string&)> completion);
