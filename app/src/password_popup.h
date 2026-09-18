#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

// Trusted native windows, not DOM injected into a website. Never accept a secret.
void RootedPasswordSavePopup(int browser_id, HWND owner, const RECT& anchor,
    const std::string& site, const std::string& username,
    std::function<void(bool, const std::string&)> completion);
bool RootedPasswordSuggestPopup(int browser_id, HWND owner, const RECT& anchor,
    const std::string& site, const std::vector<std::string>& usernames, std::function<void(int)> choose);
// Forward only trusted, document-bound page keyboard choices. No focus stealing.
bool RootedPasswordSuggestKey(int browser_id, const std::string& key);
void RootedPasswordClosePopup(int browser_id, bool suggestions_only = false);
