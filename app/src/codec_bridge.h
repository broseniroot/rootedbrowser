// Browser-process side of the H.264/AAC compatibility path
// (docs/MEDIA-CODECS-PLAN.md §9 step 6): starts rooted_codec_host.exe on
// demand (restricted low-integrity token, Job Object, private named pipe),
// routes page sessions to it and posts replies back to the renderer.
//
// Threading: every function here runs on the CEF UI thread. The pipe has its
// own reader and writer threads; replies come back via CefPostTask(TID_UI).
#pragma once

#include <string>

#include "include/cef_browser.h"
#include "include/cef_command_line.h"
#include "include/cef_process_message.h"

// Settings «Совместимость H.264/AAC» (codecCompat, default on), «Автоматически
// на всех сайтах» (codecAuto, default on), the site list for the manual mode
// (codecSites) and the exclusions of the automatic mode (codecExclude,
// "none" = no exclusions). All validated by storage.cc.
inline constexpr char kRootedCodecDefaultSites[] =
    "twitch.tv,vkvideo.ru,vk.com,rutube.ru,ok.ru";
inline constexpr char kRootedCodecDefaultExclude[] = "youtube.com,youtube-nocookie.com";
bool RootedCodecValidSites(const std::string& value);
bool RootedCodecValidExclude(const std::string& value);
bool RootedCodecValidCaps(const std::string& value);

// RootedApp::OnContextInitialized: schedules the one-time decoder probe.
void RootedCodecInitialize();

// RootedApp::OnBeforeChildProcessLaunch: renderers get
// --rooted-codec-sites (empty = off, "*" = every site), --rooted-codec-exclude
// (automatic mode only) and --rooted-codec-caps (h264,aac,...).
void RootedCodecPrepareChildCommand(CefRefPtr<CefCommandLine> command);

// ContentClient::OnProcessMessageReceived, before generic dispatch.
bool RootedCodecBrowserMessage(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                               CefProcessId source, CefRefPtr<CefProcessMessage> message);

// ContentClient::OnBeforeClose / OnRenderProcessTerminated.
void RootedCodecBrowserGone(int browser_id);
