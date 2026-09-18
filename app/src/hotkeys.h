#pragma once
#include <string>
#include "include/internal/cef_types_wrappers.h"
class RootedShell;
struct RootedHotkeyBinding {std::string id;std::string action;std::string label;int modifiers=0;int key_code=0;bool enabled=true;bool custom=false;};
bool RootedHotkeysHandle(RootedShell*,const CefKeyEvent&);
bool RootedHotkeysTrigger(RootedShell*,const std::string&,std::string* error=nullptr);
std::string RootedHotkeysJson();
bool RootedHotkeysAdd(const std::string& action,const std::string& keys,std::string* error=nullptr);
bool RootedHotkeysRebind(const std::string& id,const std::string& keys,std::string* error=nullptr);
bool RootedHotkeysReset(const std::string& id,std::string* error=nullptr);
bool RootedHotkeysRemove(const std::string& id,std::string* error=nullptr);
void RootedHotkeysResetAll();
