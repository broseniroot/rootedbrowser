// Renderer side of the H.264/AAC compatibility path
// (docs/MEDIA-CODECS-PLAN.md §9 steps 7-8). In OnContextCreated, before any
// page script, http(s) frames of the allowed sites (--rooted-codec-sites,
// set by codec_bridge.cc) get the MSE shim (app/ui-source/codec-shim.js,
// embedded as codec_shim.generated.h). The shim receives the native
// transport (open / append / reset / eos / close / selfTest) privately: no
// page-visible global except the read-only `__rootedCodec` debug object
// (available(), selfTest()). Data goes to the browser process as
// CefProcessMessage (shared memory above 64 KB); results come back as
// Promises resolved in the same V8 context.
#pragma once

#include "include/cef_browser.h"
#include "include/cef_process_message.h"
#include "include/cef_v8.h"

void RootedCodecContextCreated(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                               CefRefPtr<CefV8Context> context);
void RootedCodecContextReleased(CefRefPtr<CefV8Context> context);
// Before the message router; true when the message was a codec reply.
bool RootedCodecRendererMessage(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                                CefProcessId source, CefRefPtr<CefProcessMessage> message);
