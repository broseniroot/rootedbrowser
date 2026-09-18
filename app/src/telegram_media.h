#pragma once
#include "ai.h"
#include "async_http.h"
// Native-only: config contains the bot secret, never exposed to the renderer.
void RootedSendTelegramFile(HWND owner,CefRefPtr<CefDictionaryValue> args,
    CefRefPtr<CefDictionaryValue> config,std::shared_ptr<RootedHttpRun> configRun,
    std::shared_ptr<RootedHttpRun> taskRun,CefRefPtr<AiCallback> callback);
