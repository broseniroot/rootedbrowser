#pragma once
// 8.9.10.12: the session-restore strip rendered off-screen (CEF OSR) into a
// per-pixel-alpha layered child window. The whole show/hide motion (orb ->
// strip -> content, and back) is CSS in session.html, composited by Chromium
// in one surface and presented on vsync, so it is exactly as smooth as the
// HTML demo: anti-aliased shape, real transparency (glow over the page), no
// window region and no native/page clock mismatch. Windowed rendering stays
// as the fallback (kill switch: %LOCALAPPDATA%\Rooted\session-osr-off).
#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "include/cef_browser.h"
#include "include/cef_display_handler.h"
#include "include/cef_render_handler.h"

// Decided once, before CefInitialize (CefSettings.windowless_rendering_enabled).
bool RootedSessionOsrDecide(const std::wstring& data_dir);
bool RootedSessionOsrEnabled();

class RootedSessionOsr : public CefRenderHandler, public CefDisplayHandler {
 public:
  // Null when the layered child window cannot be created (caller falls back
  // to the windowed strip).
  static CefRefPtr<RootedSessionOsr> Create(HWND parent);
  ~RootedSessionOsr() override;

  HWND hwnd() const { return hwnd_; }
  // Monitor refresh rate for CefBrowserSettings.windowless_frame_rate.
  int FrameRate() const;
  void Attach(CefRefPtr<CefBrowser> browser);
  void Detach();  // browser closed: stop frames, destroy the window
  // Physical pixels, client coordinates of the parent window.
  void SetBounds(int x, int y, int width, int height);
  void Show(bool show);
  void Raise();

  // CefRenderHandler
  void GetViewRect(CefRefPtr<CefBrowser> browser, CefRect& rect) override;
  bool GetScreenInfo(CefRefPtr<CefBrowser> browser, CefScreenInfo& info) override;
  bool GetScreenPoint(CefRefPtr<CefBrowser> browser, int view_x, int view_y, int& screen_x, int& screen_y) override;
  void OnPaint(CefRefPtr<CefBrowser> browser, PaintElementType type, const RectList& dirty, const void* buffer, int width, int height) override;
  // CefDisplayHandler
  bool OnCursorChange(CefRefPtr<CefBrowser> browser, CefCursorHandle cursor, cef_cursor_type_t type, const CefCursorInfo& custom) override;

 private:
  explicit RootedSessionOsr(HWND parent);
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT Handle(UINT message, WPARAM wparam, LPARAM lparam);
  double Scale() const;
  int Modifiers() const;
  void Mouse(UINT message, LPARAM lparam);
  void StartFrames();
  void StopFrames();
  void PacerLoop();
  void ReleaseBitmap();

  HWND parent_ = nullptr, hwnd_ = nullptr;
  CefRefPtr<CefBrowser> browser_;
  int width_ = 1, height_ = 1;
  double scale_ = 1.0;
  bool shown_ = false, tracking_ = false, mouse_down_ = false;
  HCURSOR cursor_ = nullptr;
  HDC memory_dc_ = nullptr;
  HBITMAP bitmap_ = nullptr, old_bitmap_ = nullptr;
  void* bits_ = nullptr;
  int bitmap_w_ = 0, bitmap_h_ = 0;
  // Vsync pacer: DwmFlush on a worker thread, one external begin frame per
  // composition pass (posted, never queued twice).
  std::mutex lock_;
  std::condition_variable wake_;
  bool frames_ = false, quit_ = false;
  std::atomic<bool> queued_{false};
  std::thread pacer_;

  IMPLEMENT_REFCOUNTING(RootedSessionOsr);
  DISALLOW_COPY_AND_ASSIGN(RootedSessionOsr);
};
