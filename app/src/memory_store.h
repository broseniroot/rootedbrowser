#pragma once
#include "ai.h"
#include <string>
// No arbitrary path/OS access. Logical filenames in an encrypted per-chat store.
bool RootedMemoryID(const std::string& id);
bool RootedMemoryDelete(const std::string& id);
void RootedMemory(const std::string& id,const std::string& op,CefRefPtr<CefDictionaryValue> args,CefRefPtr<AiCallback> cb,bool runtime);
