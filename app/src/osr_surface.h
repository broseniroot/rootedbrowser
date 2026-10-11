#pragma once
// 8.9.10.13 (OSR-PLAN stage 0): generic off-screen (CEF windowless) surface.
// A per-pixel-alpha layered window (child of the browser window, or an owned
// top-level popup for the omnibox) shows frames composed by its owner from the
// last CEF paint. Grown out of the 8.9.10.12 session strip, which is now one
// of its subclasses (RootedSessionOsr): same DIB + UpdateLayeredWindow output
// and DwmFlush vsync pacer, plus the input the strip did not need: wheel, right/middle buttons, double/triple
// clicks, full keyboard, <select> popups (PET_POPUP), context menu (disabled),
// click-through outside the card and during motion.
//
// Kill switches (files in %LOCALAPPDATA%\Rooted\, read once at startup):
//   osr-off          everything below
//   session-osr-off  session-restore strip -> windowed (RootedSessionOsr)
//   osr-popups-off   menu / downloads / shields / close confirm -> windowed
//   osr-omnibox-off  omnibox suggestions -> windowed host
//   osr-ai-off       AI chat snapshot motion -> native window motion
//   osr-close-off    no CRT on window close
// Events go to %LOCALAPPDATA%\Rooted\osr.log (one line each).
#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "include/cef_browser.h"
#include "include/cef_context_menu_handler.h"
#include "include/cef_display_handler.h"
#include "include/cef_render_handler.h"
#include "include/cef_request_handler.h"
#include "osr_motion.h"

// Before CefInitialize. True when any windowless feature is on.
bool RootedOsrDecide(const std::wstring& data_dir);
// "popups" | "omnibox" | "ai" | "close" | "session"
bool RootedOsrFeature(const char* feature);
void RootedOsrLog(const std::string& line);

// 8.9.10.16: also a CefRequestHandler, only to log renderer hangs / crashes of
// the rooted://app pages that live in OSR windows (osr.log), see OSR-PLAN §10.12.
class RootedOsrSurface : public CefRenderHandler, public CefDisplayHandler, public CefContextMenuHandler, public CefRequestHandler {
 public:
  struct Options {
    bool top_level = false;  // owned WS_POPUP (omnibox) instead of a child window
    bool activate = true;    // clicks give keyboard focus (false: MA_NOACTIVATE)
    bool click_through = false;  // WS_EX_TRANSPARENT: never takes the mouse (AI stage)
  };
  ~RootedOsrSurface() override;

  HWND hwnd() const { return hwnd_; }
  HWND parent() const { return parent_; }
  int FrameRate() const;
  double Scale() const;
  void Attach(CefRefPtr<CefBrowser> browser);
  void Detach();  // browser closed: stop frames, destroy the window
  CefRefPtr<CefBrowser> browser() const { return browser_; }

  // Output window in parent client px (child) or screen px (top level), and
  // the CEF view inside it (output-local px).
  void SetOutput(const RECT& output, const RECT& view);
  RECT output() const { return output_; }
  RECT view() const { return view_; }
  // Input outside `hit` (output-local) is transparent, or goes to the
  // backdrop callback when one is set. Empty rect = no input at all.
  void SetHitRect(const RECT& hit) { hit_ = hit; }
  void SetInputEnabled(bool on) { input_ = on; }
  void SetBackdropClick(std::function<void()> f) { backdrop_ = std::move(f); }
  // `why` goes to osr.log with the transition (8.9.10.16).
  void ShowWindowNow(bool show, const char* why = nullptr);
  bool WindowShown() const { return window_shown_; }
  void Raise();
  // CEF frames (begin frames) and the owner's vsync tick.
  void SetCefFrames(bool on);
  void SetTicking(bool on);
  // 8.9.10.16: hidden = no begin frames. Chromium's WasHidden(true) is sent
  // only once, at Attach, before any begin frame: hiding a view while an
  // external begin frame was in flight left CEF waiting for that frame's
  // completion forever, and the view never painted again (the 8.9.10.13-.15
  // omnibox «моргнула и пропала» and the dead popups after «Отмена»).
  void SetHidden(bool hidden);
  void Repaint(const char* why = nullptr);  // ask the view for a fresh frame (watched)
  bool Hidden() const { return hidden_; }
  // 8.9.10.15: name for osr.log lines about input (button presses).
  void SetLogName(const std::string& name) { log_name_ = name; }
  void Present(const rooted::osr::Image& image);  // output-sized image

  // Last view frame (premultiplied BGRA, view size), PET_POPUP composited.
  const std::vector<uint32_t>& frame() const { return frame_; }
  int frame_w() const { return frame_w_; }
  int frame_h() const { return frame_h_; }
  uint64_t frame_serial() const { return frame_serial_; }
  // 8.9.10.16 diagnostics: begin frames sent and view paints received.
  uint64_t begin_frames() const { return bf_sent_; }
  uint64_t paints() const { return paints_; }
  std::string Counters() const;
  void Log(const std::string& line);  // "<log name>: line" (own budget)

  // CefRenderHandler
  void GetViewRect(CefRefPtr<CefBrowser> browser, CefRect& rect) override;
  bool GetScreenInfo(CefRefPtr<CefBrowser> browser, CefScreenInfo& info) override;
  bool GetScreenPoint(CefRefPtr<CefBrowser> browser, int view_x, int view_y, int& screen_x, int& screen_y) override;
  void OnPopupShow(CefRefPtr<CefBrowser> browser, bool show) override;
  void OnPopupSize(CefRefPtr<CefBrowser> browser, const CefRect& rect) override;
  void OnPaint(CefRefPtr<CefBrowser> browser, PaintElementType type, const RectList& dirty, const void* buffer, int width, int height) override;
  // CefDisplayHandler
  bool OnCursorChange(CefRefPtr<CefBrowser> browser, CefCursorHandle cursor, cef_cursor_type_t type, const CefCursorInfo& custom) override;
  // 8.9.10.16 (OSR-PLAN leftovers): windowless views get no native tooltip —
  // title="…" was silent in OSR popups. A tracking tooltip near the cursor.
  bool OnTooltip(CefRefPtr<CefBrowser> browser, CefString& text) override;
  // CefRequestHandler (8.9.10.16): diagnostics only.
  bool OnRenderProcessUnresponsive(CefRefPtr<CefBrowser> browser, CefRefPtr<CefUnresponsiveProcessCallback> callback) override;
  void OnRenderProcessResponsive(CefRefPtr<CefBrowser> browser) override;
  void OnRenderProcessTerminated(CefRefPtr<CefBrowser> browser, TerminationStatus status, int error_code, const CefString& error_string) override;
  // CefContextMenuHandler: OSR has no native menu; popups never had one.
  void OnBeforeContextMenu(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefContextMenuParams>, CefRefPtr<CefMenuModel> model) override {
    model->Clear();
  }

 protected:
  RootedOsrSurface(HWND parent, Options options);
  bool CreateWindowNow();
  // Owner hooks (UI thread).
  virtual void OnFrame() {}  // new view frame in frame()
  virtual void OnTick() {}   // vsync while ticking
  virtual void OnFocusChanged(bool) {}
  // 8.9.10.16: no view paint for many begin frames despite a request.
  virtual void OnStall(int level) { (void)level; }

 private:
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT Handle(UINT message, WPARAM wparam, LPARAM lparam);
  int Modifiers() const;
  bool InHit(int x, int y) const;
  bool FramesOn();
  void Mouse(UINT message, WPARAM wparam, LPARAM lparam);
  void Wheel(UINT message, WPARAM wparam, LPARAM lparam);
  void Key(UINT message, WPARAM wparam, LPARAM lparam);
  void UpdatePacer();
  void PacerLoop();
  void ExpectPaint(const char* why);
  void BeginFrameNow();
  void ReleaseBitmap();
  bool EnsureBitmap(int w, int h);

  HWND parent_ = nullptr, hwnd_ = nullptr, tip_ = nullptr;
  void HideTooltip();
  void DestroyTooltip();
  Options options_;
  CefRefPtr<CefBrowser> browser_;
  RECT output_{0, 0, 1, 1}, view_{0, 0, 1, 1}, hit_{0, 0, 0, 0};
  double scale_ = 1.0;
  bool input_ = true, window_shown_ = false, hidden_ = true, tracking_ = false;
  std::function<void()> backdrop_;
  HCURSOR cursor_ = nullptr;
  // click counting (double / triple click)
  int click_count_ = 0;
  cef_mouse_button_type_t last_button_ = MBT_LEFT;
  POINT last_click_{-10000, -10000};
  LONG last_click_time_ = 0;
  bool button_down_ = false;
  // 8.9.10.15: buttons Chromium saw pressed and not yet released (bit per
  // MBT_*). A card hidden on press never got the release, and the page stayed
  // in a drag: no hover, no clicks.
  int pressed_ = 0;
  POINT pressed_at_{-1, -1};
  std::string log_name_;
  int log_budget_ = 120;   // presses, shows, hides, stalls
  int paint_log_ = 0;      // paints still to log after a show (8.9.10.16)
  int paint_budget_ = 200; // all paint lines of this surface
  // 8.9.10.16: frame watchdog. Chromium shown (WasHidden(false) sent once),
  // counters, and the begin frame a requested paint is awaited since.
  bool cef_shown_ = false;
  uint64_t bf_sent_ = 0, paints_ = 0, bf_expect_ = 0;
  bool awaiting_paint_ = false;
  std::string expect_why_;
  // frames
  std::vector<uint32_t> frame_, view_frame_, popup_frame_;
  int frame_w_ = 0, frame_h_ = 0, popup_w_ = 0, popup_h_ = 0;
  bool popup_shown_ = false;
  CefRect popup_rect_;
  uint64_t frame_serial_ = 0;
  // output bitmap
  HDC memory_dc_ = nullptr;
  HBITMAP bitmap_ = nullptr, old_bitmap_ = nullptr;
  void* bits_ = nullptr;
  int bitmap_w_ = 0, bitmap_h_ = 0;
  // vsync pacer (DwmFlush on a worker thread, one posted begin frame per pass)
  std::mutex lock_;
  std::condition_variable wake_;
  bool cef_frames_ = false, ticking_ = false, quit_ = false;
  std::atomic<bool> queued_{false};
  std::thread pacer_;

  IMPLEMENT_REFCOUNTING(RootedOsrSurface);
  DISALLOW_COPY_AND_ASSIGN(RootedOsrSurface);
};
