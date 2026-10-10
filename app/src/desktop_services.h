#pragma once
#include <windows.h>
#include <string>
#include <memory>
#include <vector>
#include "ai.h"
class RootedShell;
constexpr UINT kRootedNotificationMessage=WM_APP+207;
bool RootedNotificationSettings(CefRefPtr<CefDictionaryValue>,CefRefPtr<AiCallback>);
void RootedNotifyReply(RootedShell*,HWND,bool hidden,const std::string& title,bool waiting=false,const std::string& summary="");
void RootedNotificationsCancel();
// options — варианты ответа от askUser: уходят в Telegram списком и inline-кнопками.
void RootedStartFeedback(HWND,const std::string& id,const std::string& question,const std::vector<std::string>& options={});
// Управление ИИ-чатом из Telegram (v8.9.3): ответы бота и регистрация окна,
// которое принимает команды. Работает только для личного числового chat_id.
void RootedTelegramReply(const std::string& text);
struct RootedHttpRun;
void RootedTelegramFile(HWND,CefRefPtr<CefDictionaryValue>,std::shared_ptr<RootedHttpRun>,CefRefPtr<AiCallback>);
void RootedTelegramControlSync(HWND);
void RootedCancelFeedback(HWND);
// Unregister before asynchronous HWND/CEF destruction, including control routing.
void RootedTelegramWindowClosed(HWND);
void RootedNotificationsResume();
void RootedRemoveNotification(HWND);
// Local module notifications never leave the device or use Telegram/Discord.
void RootedModuleNotify(const std::string& title,const std::string& text);
// Background AI task alert: tray balloon + enabled Telegram/Discord channels.
void RootedNotifyBackground(const std::string& title,const std::string& text);
void RootedApplyPageScrollbars(CefRefPtr<CefFrame>);
struct RootedColors{COLORREF bg,raised,text,line,accent;};
RootedColors RootedCurrentColors();
// Цвет подложки нативных окон (меню, попапы, оверлеи) в формате ARGB для CEF.
// Берётся из активной Design-темы, чтобы по краям скруглений не просвечивал
// зашитый в код зелёный фон.
unsigned int RootedThemeSurfaceArgb(const std::string& scope = "chrome");

// Pre-paint theme for internal pages. Served rooted:// HTML gets the resolved
// theme/accent attributes and the user's design tokens before the document is
// parsed, which is what removes the default-theme flash on startup, on new
// tabs, on tab switches and in every panel or menu.
// Thread-safe snapshot of the exact dynamic icon used by the window/taskbar.
std::wstring RootedCurrentIconPath();
std::string RootedThemeBootAttributes();
std::string RootedThemeBootStyle(const std::string& scope = std::string());

void RootedApplyAllScrollbars(CefRefPtr<CefBrowser>);
