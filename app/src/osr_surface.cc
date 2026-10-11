#include "osr_surface.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <condition_variable>
#include <thread>
#include <vector>

#pragma comment(lib, "comctl32.lib")

namespace {
constexpr wchar_t kClass[] = L"RootedOsrSurface";
constexpr UINT kBeginFrame = WM_APP + 0x53;
bool g_master = false, g_popups = false, g_omnibox = false, g_ai = false, g_close = false, g_session = false;
std::filesystem::path g_dir;
std::mutex g_log_lock;
int g_log_lines = 0;
bool Exists(const wchar_t* name) {
  std::error_code ec;
  return std::filesystem::exists(g_dir / name, ec);
}
}  // namespace

bool RootedOsrDecide(const std::wstring& data_dir) {
  g_dir = data_dir;
  g_master = !Exists(L"osr-off");
  g_popups = g_master && !Exists(L"osr-popups-off");
  g_omnibox = g_master && !Exists(L"osr-omnibox-off");
  g_ai = g_master && !Exists(L"osr-ai-off");
  g_close = g_master && !Exists(L"osr-close-off");
  g_session = g_master && !Exists(L"session-osr-off");  // 8.9.10.12 switch, same meaning
  RootedOsrLog(std::string("start popups=") + (g_popups ? "1" : "0") + " omnibox=" + (g_omnibox ? "1" : "0") + " ai=" +
               (g_ai ? "1" : "0") + " close=" + (g_close ? "1" : "0") + " session=" + (g_session ? "1" : "0"));
  return g_popups || g_omnibox || g_session;
}

bool RootedOsrFeature(const char* f) {
  if (!f) return false;
  const std::string k(f);
  if (k == "popups") return g_popups;
  if (k == "omnibox") return g_omnibox;
  if (k == "ai") return g_ai;
  if (k == "close") return g_close;
  if (k == "session") return g_session;
  return false;
}

// 8.9.10.17 (owner: «подсказка лаганная»): osr.log is written by a background
// thread. 8.9.10.16 logged every popup / omnibox transition and opened, wrote
// and closed the file on the UI thread for each line (antivirus scans every
// open) — visible stutter while typing. Now the UI thread only queues a line.
// The queue is leaked on purpose: the writer may still wait on it at exit.
namespace {
struct OsrLogQueue {
  std::mutex lock;
  std::condition_variable wake;
  std::vector<std::string> lines;
  std::filesystem::path path;
};
OsrLogQueue* LogQueue() {
  static OsrLogQueue* q = [] {
    auto* queue = new OsrLogQueue();
    std::thread([queue] {
      std::ofstream out;
      for (;;) {
        std::vector<std::string> batch;
        std::filesystem::path path;
        {
          std::unique_lock<std::mutex> l(queue->lock);
          queue->wake.wait(l, [queue] { return !queue->lines.empty(); });
          batch.swap(queue->lines);
          path = queue->path;
        }
        if (!out.is_open()) out.open(path.string(), std::ios::app);
        if (!out) { out.clear(); continue; }
        for (const auto& line : batch) out << line;
        out.flush();
      }
    }).detach();
    return queue;
  }();
  return q;
}
}  // namespace

void RootedOsrLog(const std::string& line) {
  if (g_dir.empty()) return;
  std::lock_guard<std::mutex> l(g_log_lock);
  if (++g_log_lines > 2500) return;  // never spam (8.9.10.16: frame diagnostics need more)
  const auto path = g_dir / L"osr.log";
  if (g_log_lines == 1) {
    std::error_code ec;
    if (std::filesystem::exists(path, ec) && std::filesystem::file_size(path, ec) > 1024 * 1024)
      std::filesystem::remove(path, ec);
  }
  SYSTEMTIME t;
  ::GetLocalTime(&t);
  char stamp[40];
  std::snprintf(stamp, sizeof(stamp), "%04u-%02u-%02u %02u:%02u:%02u.%03u ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
  auto* q = LogQueue();
  {
    std::lock_guard<std::mutex> ql(q->lock);
    q->path = path;
    q->lines.push_back(std::string(stamp) + line + "\n");
  }
  q->wake.notify_one();
}

RootedOsrSurface::RootedOsrSurface(HWND parent, Options options) : parent_(parent), options_(options) {}

bool RootedOsrSurface::CreateWindowNow() {
  static ATOM atom = 0;
  if (!atom) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = &RootedOsrSurface::WndProc;
    wc.hInstance = ::GetModuleHandleW(nullptr);
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    atom = ::RegisterClassExW(&wc);
    if (!atom) return false;
  }
  if (options_.top_level) {
    hwnd_ = ::CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClass, L"", WS_POPUP, 0, 0, 1, 1, parent_, nullptr,
                              ::GetModuleHandleW(nullptr), nullptr);
    if (hwnd_) {
      BOOL off = TRUE;  // no DWM show/hide fade (8.9.10.11)
      ::DwmSetWindowAttribute(hwnd_, 3 /*DWMWA_TRANSITIONS_FORCEDISABLED*/, &off, sizeof(off));
    }
  } else {
    hwnd_ = ::CreateWindowExW(WS_EX_LAYERED | WS_EX_NOPARENTNOTIFY | (options_.click_through ? WS_EX_TRANSPARENT : 0), kClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 1, 1, parent_, nullptr,
                              ::GetModuleHandleW(nullptr), nullptr);
  }
  if (!hwnd_) {
    RootedOsrLog("surface: CreateWindowEx failed " + std::to_string(::GetLastError()));
    return false;
  }
  ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  try {
    pacer_ = std::thread([this] { PacerLoop(); });
  } catch (...) {
    ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    ::DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    return false;
  }
  scale_ = Scale();
  return true;
}

RootedOsrSurface::~RootedOsrSurface() {
  {
    std::lock_guard<std::mutex> l(lock_);
    quit_ = true;
  }
  wake_.notify_one();
  if (pacer_.joinable()) pacer_.join();
  ReleaseBitmap();
  DestroyTooltip();
  if (hwnd_ && ::IsWindow(hwnd_)) {
    ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    ::DestroyWindow(hwnd_);
  }
}

int RootedOsrSurface::FrameRate() const {
  HDC dc = ::GetDC(parent_);
  int hz = dc ? ::GetDeviceCaps(dc, VREFRESH) : 60;
  if (dc) ::ReleaseDC(parent_, dc);
  if (hz <= 1) hz = 60;
  return (std::clamp)(hz, 30, 240);
}

double RootedOsrSurface::Scale() const {
  const UINT dpi = parent_ ? ::GetDpiForWindow(parent_) : 96;
  return (dpi ? dpi : 96) / 96.0;
}

void RootedOsrSurface::Attach(CefRefPtr<CefBrowser> browser) {
  browser_ = browser;
  hidden_ = true;
  cef_shown_ = false;
  // Hidden until the first show; no begin frame has been sent yet, so this is
  // the one WasHidden(true) that is safe (see SetHidden).
  browser_->GetHost()->WasHidden(true);
  // 8.9.10.16 (OWNER-REQUESTS 0а): the view may have been sized while the
  // browser was being created (SetOutput before OnAfterCreated sent no
  // WasResized), and Chromium kept the 1x1 size of CreateBrowser: one 1x1
  // frame, then nothing. Always resynchronize the size on attach.
  browser_->GetHost()->NotifyScreenInfoChanged();
  browser_->GetHost()->WasResized();
  Log("attach view " + std::to_string(view_.right - view_.left) + "x" + std::to_string(view_.bottom - view_.top));
}

std::string RootedOsrSurface::Counters() const {
  return "paints=" + std::to_string(paints_) + " bf=" + std::to_string(bf_sent_) + " frame=" + std::to_string(frame_w_) + "x" +
         std::to_string(frame_h_) + " view=" + std::to_string(view_.right - view_.left) + "x" + std::to_string(view_.bottom - view_.top) +
         " hidden=" + std::to_string(hidden_ ? 1 : 0) + " shown=" + std::to_string(window_shown_ ? 1 : 0);
}

void RootedOsrSurface::Log(const std::string& line) {
  if (log_name_.empty() || log_budget_ <= 0) return;
  --log_budget_;
  RootedOsrLog(log_name_ + ": " + line);
}

void RootedOsrSurface::ExpectPaint(const char* why) {
  awaiting_paint_ = true;
  bf_expect_ = bf_sent_;
  expect_why_ = why ? why : "";
}

bool RootedOsrSurface::OnRenderProcessUnresponsive(CefRefPtr<CefBrowser>, CefRefPtr<CefUnresponsiveProcessCallback>) {
  RootedOsrLog((log_name_.empty() ? std::string("osr") : log_name_) + ": renderer UNRESPONSIVE " + Counters());
  return false;  // default: keep waiting
}
void RootedOsrSurface::OnRenderProcessResponsive(CefRefPtr<CefBrowser>) {
  RootedOsrLog((log_name_.empty() ? std::string("osr") : log_name_) + ": renderer responsive again");
}
void RootedOsrSurface::OnRenderProcessTerminated(CefRefPtr<CefBrowser>, TerminationStatus status, int error_code, const CefString& error_string) {
  RootedOsrLog((log_name_.empty() ? std::string("osr") : log_name_) + ": renderer TERMINATED status=" + std::to_string(static_cast<int>(status)) +
               " code=" + std::to_string(error_code) + " " + error_string.ToString());
}

void RootedOsrSurface::Detach() {
  {
    std::lock_guard<std::mutex> l(lock_);
    quit_ = true;
    cef_frames_ = ticking_ = false;
  }
  wake_.notify_one();
  if (pacer_.joinable()) pacer_.join();
  browser_ = nullptr;
  DestroyTooltip();
  if (hwnd_ && ::IsWindow(hwnd_)) {
    ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    ::DestroyWindow(hwnd_);
  }
  hwnd_ = nullptr;
  window_shown_ = false;
  ReleaseBitmap();
}

void RootedOsrSurface::SetOutput(const RECT& output, const RECT& view) {
  if (!hwnd_) return;
  const double scale = Scale();
  const bool resized = (view.right - view.left) != (view_.right - view_.left) || (view.bottom - view.top) != (view_.bottom - view_.top);
  const bool rescaled = std::abs(scale - scale_) > 1e-6;
  const bool moved = !::EqualRect(&output, &output_);
  output_ = output;
  view_ = view;
  scale_ = scale;
  if (moved)
    ::SetWindowPos(hwnd_, nullptr, output.left, output.top, (std::max)(1L, output.right - output.left), (std::max)(1L, output.bottom - output.top),
                   SWP_NOZORDER | SWP_NOACTIVATE | (options_.top_level ? SWP_NOOWNERZORDER : 0));
  if (browser_) {
    if (rescaled) browser_->GetHost()->NotifyScreenInfoChanged();
    if (resized || rescaled) {
      browser_->GetHost()->WasResized();
      // 8.9.10.16: a resized view must deliver a frame of the new size; the
      // watchdog re-asks if it does not (frames run only while not hidden).
      if (!hidden_) {
        browser_->GetHost()->Invalidate(PET_VIEW);
        ExpectPaint("resize");
      }
      Log("resize view " + std::to_string(view.right - view.left) + "x" + std::to_string(view.bottom - view.top) + (hidden_ ? " (hidden)" : ""));
    }
  }
}

void RootedOsrSurface::ShowWindowNow(bool show, const char* why) {
  if (!hwnd_ || show == window_shown_) return;
  window_shown_ = show;
  Log(std::string(show ? "window show" : "window hide") + (why ? std::string(" (") + why + ")" : std::string()) + " " + Counters());
  if (show) {
    if (options_.top_level)
      ::SetWindowPos(hwnd_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    else
      ::ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
  } else {
    if (::GetFocus() == hwnd_ && parent_) ::SetFocus(parent_);
    // 8.9.10.14 (owner: в меню подсвечены сразу «Дизайн» и «Настройки»):
    // a window hidden under the cursor never receives WM_MOUSELEAVE, so
    // Chromium kept :hover on the clicked row until the next show. Tell the
    // view explicitly that the mouse has left.
    if (tracking_) {
      TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE | TME_CANCEL, hwnd_, 0};
      ::TrackMouseEvent(&t);
      tracking_ = false;
    }
    // 8.9.10.15 (owner: после анимаций все попапы перестают реагировать): a
    // card hidden while a button was down kept the mouse capture on a hidden
    // window and Chromium never saw the release — the page stayed in a drag
    // (no :hover, no click). Release both before the window goes.
    if (::GetCapture() == hwnd_) ::ReleaseCapture();
    button_down_ = false;
    if (browser_) {
      CefMouseEvent e;
      e.x = pressed_at_.x;
      e.y = pressed_at_.y;
      e.modifiers = 0;
      for (const auto b : {MBT_LEFT, MBT_MIDDLE, MBT_RIGHT})
        if (pressed_ & (1 << b)) browser_->GetHost()->SendMouseClickEvent(e, b, true, 1);
      e.x = e.y = -1;
      browser_->GetHost()->SendMouseMoveEvent(e, true);
    }
    pressed_ = 0;
    ::ShowWindow(hwnd_, SW_HIDE);
  }
}

void RootedOsrSurface::Raise() {
  if (hwnd_) ::SetWindowPos(hwnd_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void RootedOsrSurface::SetCefFrames(bool on) {
  {
    std::lock_guard<std::mutex> l(lock_);
    cef_frames_ = on;
  }
  wake_.notify_one();
}
void RootedOsrSurface::SetTicking(bool on) {
  {
    std::lock_guard<std::mutex> l(lock_);
    ticking_ = on;
  }
  wake_.notify_one();
}
void RootedOsrSurface::SetHidden(bool hidden) {
  if (hidden == hidden_) return;
  hidden_ = hidden;
  SetCefFrames(!hidden);
  if (hidden) HideTooltip();
  if (!browser_) return;
  auto host = browser_->GetHost();
  if (hidden) {
    // 8.9.10.16 (OWNER-REQUESTS 0а/0б): no WasHidden(true) here. CEF issues an
    // external begin frame and waits for its completion before it accepts the
    // next one; a view hidden while that frame was in flight never completed
    // it, so every later SendExternalBeginFrame was dropped and the page never
    // painted again (rAF stopped too: the omnibox page never measured, popup
    // pages showed a frozen frame and ignored hover). Without begin frames
    // Chromium draws nothing anyway, so "hidden" is just: frames off.
    Log("frames off " + Counters());
    return;
  }
  if (!cef_shown_) {
    cef_shown_ = true;
    host->WasHidden(false);
  }
  host->WasResized();
  host->Invalidate(PET_VIEW);
  ExpectPaint("show");
  // 8.9.10.16: the page stays "visible" for Chromium between shows; tell it
  // about each show (design-api.js reloads the theme, confirm unlocks).
  if (auto frame = browser_->GetMainFrame()) frame->ExecuteJavaScript("dispatchEvent(new Event('rooted-osr-shown'))", "rooted://app/internal", 0);
  paint_log_ = 6;
  Log("frames on " + Counters());
}

bool RootedOsrSurface::FramesOn() {
  std::lock_guard<std::mutex> l(lock_);
  return cef_frames_;
}

void RootedOsrSurface::Repaint(const char* why) {
  if (!browser_) return;
  browser_->GetHost()->Invalidate(PET_VIEW);
  if (!hidden_) ExpectPaint(why ? why : "repaint");
}

void RootedOsrSurface::BeginFrameNow() {
  if (!browser_) return;
  auto host = browser_->GetHost();
  host->SendExternalBeginFrame();
  ++bf_sent_;
  if (!awaiting_paint_) return;
  // 8.9.10.16 watchdog: a requested paint (show, resize, repaint) that does
  // not come. ~8 begin frames = ~130 ms at 60 Hz.
  const uint64_t waited = bf_sent_ - bf_expect_;
  if (waited == 8) {
    Log("no paint after 8 begin frames (" + expect_why_ + "), WasResized+Invalidate " + Counters());
    host->WasResized();
    host->Invalidate(PET_VIEW);
  } else if (waited == 45) {
    Log("STALL: no paint after 45 begin frames (" + expect_why_ + "), hide/show kick " + Counters());
    host->WasHidden(true);
    host->WasHidden(false);
    host->NotifyScreenInfoChanged();
    host->WasResized();
    host->Invalidate(PET_VIEW);
    OnStall(1);
  } else if (waited == 240) {
    Log("STALL persists after 240 begin frames (" + expect_why_ + ") " + Counters());
    awaiting_paint_ = false;
    OnStall(2);
  }
}

void RootedOsrSurface::PacerLoop() {
  using Clock = std::chrono::steady_clock;
  for (;;) {
    {
      std::unique_lock<std::mutex> l(lock_);
      wake_.wait(l, [this] { return cef_frames_ || ticking_ || quit_; });
      if (quit_) return;
    }
    const auto before = Clock::now();
    if (FAILED(::DwmFlush())) ::Sleep(15);  // composition off / minimized: ~60 Hz fallback
    if (Clock::now() - before < std::chrono::milliseconds(3)) ::Sleep(4);  // never spin
    bool post = false;
    HWND target = nullptr;
    {
      std::lock_guard<std::mutex> l(lock_);
      post = (cef_frames_ || ticking_) && !quit_;
      target = hwnd_;
    }
    if (post && target && !queued_.exchange(true) && !::PostMessageW(target, kBeginFrame, 0, 0)) queued_ = false;
  }
}

void RootedOsrSurface::GetViewRect(CefRefPtr<CefBrowser>, CefRect& rect) {
  const double scale = scale_ > 0 ? scale_ : 1.0;
  rect = CefRect(0, 0, (std::max)(1, static_cast<int>(std::ceil((view_.right - view_.left) / scale))),
                 (std::max)(1, static_cast<int>(std::ceil((view_.bottom - view_.top) / scale))));
}

bool RootedOsrSurface::GetScreenInfo(CefRefPtr<CefBrowser> browser, CefScreenInfo& info) {
  CefRect view;
  GetViewRect(browser, view);
  info.device_scale_factor = static_cast<float>(scale_ > 0 ? scale_ : 1.0);
  info.depth = 24;
  info.depth_per_component = 8;
  info.is_monochrome = false;
  // <select> popups are placed inside the screen rect: give the monitor.
  HMONITOR mon = ::MonitorFromWindow(parent_ ? parent_ : hwnd_, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof(mi)};
  if (mon && ::GetMonitorInfoW(mon, &mi)) {
    const double s = scale_ > 0 ? scale_ : 1.0;
    info.rect = CefRect(static_cast<int>(mi.rcMonitor.left / s), static_cast<int>(mi.rcMonitor.top / s),
                        static_cast<int>((mi.rcMonitor.right - mi.rcMonitor.left) / s), static_cast<int>((mi.rcMonitor.bottom - mi.rcMonitor.top) / s));
    info.available_rect = CefRect(static_cast<int>(mi.rcWork.left / s), static_cast<int>(mi.rcWork.top / s),
                                  static_cast<int>((mi.rcWork.right - mi.rcWork.left) / s), static_cast<int>((mi.rcWork.bottom - mi.rcWork.top) / s));
  } else {
    info.rect = view;
    info.available_rect = view;
  }
  return true;
}

bool RootedOsrSurface::GetScreenPoint(CefRefPtr<CefBrowser>, int view_x, int view_y, int& screen_x, int& screen_y) {
  if (!hwnd_) return false;
  POINT p{static_cast<LONG>(std::lround(view_x * scale_)) + view_.left, static_cast<LONG>(std::lround(view_y * scale_)) + view_.top};
  ::ClientToScreen(hwnd_, &p);
  screen_x = p.x;
  screen_y = p.y;
  return true;
}

void RootedOsrSurface::OnPopupShow(CefRefPtr<CefBrowser>, bool show) {
  popup_shown_ = show;
  if (!show) {
    popup_frame_.clear();
    popup_w_ = popup_h_ = 0;
    if (browser_) browser_->GetHost()->Invalidate(PET_VIEW);
  }
}
void RootedOsrSurface::OnPopupSize(CefRefPtr<CefBrowser>, const CefRect& rect) {
  const double s = scale_ > 0 ? scale_ : 1.0;
  popup_rect_ = CefRect(static_cast<int>(rect.x * s), static_cast<int>(rect.y * s), static_cast<int>(rect.width * s),
                        static_cast<int>(rect.height * s));
}

void RootedOsrSurface::OnPaint(CefRefPtr<CefBrowser>, PaintElementType type, const RectList&, const void* buffer, int width, int height) {
  if (!hwnd_ || !buffer || width <= 0 || height <= 0) return;
  if (type == PET_VIEW) {
    ++paints_;
    if (awaiting_paint_ && paint_log_ <= 0 && bf_sent_ - bf_expect_ >= 8)
      Log("paint came after " + std::to_string(bf_sent_ - bf_expect_) + " begin frames (" + expect_why_ + ")");
    awaiting_paint_ = false;
    if (paint_log_ > 0 && paint_budget_ > 0) {
      --paint_log_;
      --paint_budget_;
      Log("paint " + std::to_string(width) + "x" + std::to_string(height) + " #" + std::to_string(paints_) + " bf=" + std::to_string(bf_sent_));
    }
  }
  const size_t n = static_cast<size_t>(width) * height;
  if (type == PET_POPUP) {
    popup_frame_.assign(static_cast<const uint32_t*>(buffer), static_cast<const uint32_t*>(buffer) + n);
    popup_w_ = width;
    popup_h_ = height;
  } else {
    view_frame_.assign(static_cast<const uint32_t*>(buffer), static_cast<const uint32_t*>(buffer) + n);
    frame_w_ = width;
    frame_h_ = height;
  }
  if (view_frame_.empty()) return;
  frame_ = view_frame_;
  if (popup_shown_ && !popup_frame_.empty()) {
    // <select> dropdown: blend over the view frame where Chromium put it.
    for (int y = 0; y < popup_h_; ++y) {
      const int ty = popup_rect_.y + y;
      if (ty < 0 || ty >= frame_h_) continue;
      for (int x = 0; x < popup_w_; ++x) {
        const int tx = popup_rect_.x + x;
        if (tx < 0 || tx >= frame_w_) continue;
        const uint32_t s = popup_frame_[static_cast<size_t>(y) * popup_w_ + x];
        const uint32_t a = s >> 24;
        uint32_t& d = frame_[static_cast<size_t>(ty) * frame_w_ + tx];
        if (a == 255) d = s;
        else if (a) {
          const auto ch = [&](int sh) {
            return ((s >> sh) & 255) + (((d >> sh) & 255) * (255 - a) + 127) / 255;
          };
          d = (std::min<uint32_t>(255, ch(24)) << 24) | (std::min<uint32_t>(255, ch(16)) << 16) | (std::min<uint32_t>(255, ch(8)) << 8) |
              std::min<uint32_t>(255, ch(0));
        }
      }
    }
  }
  ++frame_serial_;
  OnFrame();
}

void RootedOsrSurface::ReleaseBitmap() {
  if (memory_dc_) {
    if (old_bitmap_) ::SelectObject(memory_dc_, old_bitmap_);
    ::DeleteDC(memory_dc_);
  }
  if (bitmap_) ::DeleteObject(bitmap_);
  memory_dc_ = nullptr;
  bitmap_ = old_bitmap_ = nullptr;
  bits_ = nullptr;
  bitmap_w_ = bitmap_h_ = 0;
}

bool RootedOsrSurface::EnsureBitmap(int w, int h) {
  if (w == bitmap_w_ && h == bitmap_h_ && bits_) return true;
  ReleaseBitmap();
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  HDC screen = ::GetDC(nullptr);
  memory_dc_ = ::CreateCompatibleDC(screen);
  bitmap_ = ::CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits_, nullptr, 0);
  ::ReleaseDC(nullptr, screen);
  if (!memory_dc_ || !bitmap_ || !bits_) {
    ReleaseBitmap();
    return false;
  }
  old_bitmap_ = static_cast<HBITMAP>(::SelectObject(memory_dc_, bitmap_));
  bitmap_w_ = w;
  bitmap_h_ = h;
  return true;
}

void RootedOsrSurface::Present(const rooted::osr::Image& image) {
  if (!hwnd_ || image.Empty() || !EnsureBitmap(image.w, image.h)) return;
  std::memcpy(bits_, image.px.data(), image.px.size() * 4);
  SIZE size{image.w, image.h};
  POINT source{0, 0};
  BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
  ::UpdateLayeredWindow(hwnd_, nullptr, nullptr, &size, memory_dc_, &source, 0, &blend, ULW_ALPHA);
}

bool RootedOsrSurface::OnTooltip(CefRefPtr<CefBrowser>, CefString& text) {
  const std::wstring tip = text.ToWString();
  if (tip.empty() || !hwnd_ || hidden_) {
    HideTooltip();
    return true;
  }
  if (!tip_) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES};
    ::InitCommonControlsEx(&icc);
    tip_ = ::CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, TOOLTIPS_CLASSW, nullptr,
                             WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
                             CW_USEDEFAULT, CW_USEDEFAULT, hwnd_, nullptr, ::GetModuleHandleW(nullptr), nullptr);
    if (!tip_) return false;
    TOOLINFOW ti{};
    ti.cbSize = sizeof(ti);
    ti.uFlags = TTF_TRACK | TTF_ABSOLUTE;
    ti.hwnd = hwnd_;
    ti.uId = 1;
    ti.lpszText = const_cast<LPWSTR>(L"");
    ::SendMessageW(tip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
    ::SendMessageW(tip_, TTM_SETMAXTIPWIDTH, 0, 420);
  }
  TOOLINFOW ti{};
  ti.cbSize = sizeof(ti);
  ti.hwnd = hwnd_;
  ti.uId = 1;
  ti.lpszText = const_cast<LPWSTR>(tip.c_str());
  ::SendMessageW(tip_, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&ti));
  POINT p{};
  ::GetCursorPos(&p);
  ::SendMessageW(tip_, TTM_TRACKPOSITION, 0, MAKELPARAM(p.x + 12, p.y + 20));
  ::SendMessageW(tip_, TTM_TRACKACTIVATE, TRUE, reinterpret_cast<LPARAM>(&ti));
  return true;
}

void RootedOsrSurface::HideTooltip() {
  if (!tip_ || !::IsWindow(tip_)) return;
  TOOLINFOW ti{};
  ti.cbSize = sizeof(ti);
  ti.hwnd = hwnd_;
  ti.uId = 1;
  ::SendMessageW(tip_, TTM_TRACKACTIVATE, FALSE, reinterpret_cast<LPARAM>(&ti));
}

void RootedOsrSurface::DestroyTooltip() {
  if (tip_ && ::IsWindow(tip_)) ::DestroyWindow(tip_);
  tip_ = nullptr;
}

bool RootedOsrSurface::OnCursorChange(CefRefPtr<CefBrowser>, CefCursorHandle cursor, cef_cursor_type_t, const CefCursorInfo&) {
  cursor_ = cursor;
  if (hwnd_) {
    POINT p{};
    ::GetCursorPos(&p);
    if (::WindowFromPoint(p) == hwnd_) ::SetCursor(cursor_);
  }
  return true;
}

int RootedOsrSurface::Modifiers() const {
  int m = 0;
  if (::GetKeyState(VK_SHIFT) & 0x8000) m |= EVENTFLAG_SHIFT_DOWN;
  if (::GetKeyState(VK_CONTROL) & 0x8000) m |= EVENTFLAG_CONTROL_DOWN;
  if (::GetKeyState(VK_MENU) & 0x8000) m |= EVENTFLAG_ALT_DOWN;
  if (::GetKeyState(VK_LBUTTON) & 0x8000) m |= EVENTFLAG_LEFT_MOUSE_BUTTON;
  if (::GetKeyState(VK_RBUTTON) & 0x8000) m |= EVENTFLAG_RIGHT_MOUSE_BUTTON;
  if (::GetKeyState(VK_MBUTTON) & 0x8000) m |= EVENTFLAG_MIDDLE_MOUSE_BUTTON;
  if (::GetKeyState(VK_NUMLOCK) & 1) m |= EVENTFLAG_NUM_LOCK_ON;
  if (::GetKeyState(VK_CAPITAL) & 1) m |= EVENTFLAG_CAPS_LOCK_ON;
  return m;
}

bool RootedOsrSurface::InHit(int x, int y) const {
  if (!input_ || hit_.right <= hit_.left || hit_.bottom <= hit_.top) return false;
  POINT p{x, y};
  return ::PtInRect(&hit_, p) != FALSE;
}

void RootedOsrSurface::Mouse(UINT message, WPARAM, LPARAM lparam) {
  if (!browser_) return;
  auto host = browser_->GetHost();
  const int px = GET_X_LPARAM(lparam), py = GET_Y_LPARAM(lparam);
  const double scale = scale_ > 0 ? scale_ : 1.0;
  CefMouseEvent e;
  e.x = static_cast<int>(std::floor((px - view_.left) / scale));
  e.y = static_cast<int>(std::floor((py - view_.top) / scale));
  e.modifiers = Modifiers();
  cef_mouse_button_type_t button = MBT_LEFT;
  bool down = false, up = false;
  switch (message) {
    case WM_MOUSEMOVE:
      if (!tracking_) {
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, hwnd_, 0};
        tracking_ = ::TrackMouseEvent(&t) != FALSE;
      }
      // A move far from the last click resets the click counter.
      if (click_count_ && (std::abs(px - last_click_.x) > ::GetSystemMetrics(SM_CXDOUBLECLK) / 2 ||
                           std::abs(py - last_click_.y) > ::GetSystemMetrics(SM_CYDOUBLECLK) / 2))
        click_count_ = 0;
      host->SendMouseMoveEvent(e, false);
      return;
    case WM_MOUSELEAVE:
      tracking_ = false;
      HideTooltip();
      host->SendMouseMoveEvent(e, true);
      return;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: button = MBT_LEFT; down = true; break;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: button = MBT_RIGHT; down = true; break;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: button = MBT_MIDDLE; down = true; break;
    case WM_LBUTTONUP: button = MBT_LEFT; up = true; break;
    case WM_RBUTTONUP: button = MBT_RIGHT; up = true; break;
    case WM_MBUTTONUP: button = MBT_MIDDLE; up = true; break;
    default: return;
  }
  if (down) {
    const LONG now = ::GetMessageTime();
    const bool same = button == last_button_ && static_cast<UINT>(now - last_click_time_) <= ::GetDoubleClickTime() &&
                      std::abs(px - last_click_.x) <= ::GetSystemMetrics(SM_CXDOUBLECLK) / 2 &&
                      std::abs(py - last_click_.y) <= ::GetSystemMetrics(SM_CYDOUBLECLK) / 2;
    click_count_ = same ? (std::min)(3, click_count_ + 1) : 1;
    last_button_ = button;
    last_click_ = POINT{px, py};
    last_click_time_ = now;
    ::SetCapture(hwnd_);
    button_down_ = true;
    if (options_.activate && ::GetFocus() != hwnd_) ::SetFocus(hwnd_);
    pressed_ |= 1 << button;
    pressed_at_ = POINT{e.x, e.y};
    host->SendMouseClickEvent(e, button, false, click_count_);
  } else if (up) {
    if (button_down_ && ::GetCapture() == hwnd_) ::ReleaseCapture();
    button_down_ = false;
    pressed_ &= ~(1 << button);
    host->SendMouseClickEvent(e, button, true, (std::max)(1, click_count_));
  }
}

void RootedOsrSurface::Wheel(UINT message, WPARAM wparam, LPARAM lparam) {
  if (!browser_) return;
  POINT p{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};  // screen coordinates
  ::ScreenToClient(hwnd_, &p);
  if (!InHit(p.x, p.y)) return;
  const double scale = scale_ > 0 ? scale_ : 1.0;
  CefMouseEvent e;
  e.x = static_cast<int>(std::floor((p.x - view_.left) / scale));
  e.y = static_cast<int>(std::floor((p.y - view_.top) / scale));
  e.modifiers = Modifiers();
  const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
  // Shift+wheel scrolls horizontally, like a windowed browser.
  if (message == WM_MOUSEHWHEEL) browser_->GetHost()->SendMouseWheelEvent(e, delta, 0);
  else if (e.modifiers & EVENTFLAG_SHIFT_DOWN) browser_->GetHost()->SendMouseWheelEvent(e, delta, 0);
  else browser_->GetHost()->SendMouseWheelEvent(e, 0, delta);
}

void RootedOsrSurface::Key(UINT message, WPARAM wparam, LPARAM lparam) {
  if (!browser_) return;
  CefKeyEvent e;
  e.windows_key_code = static_cast<int>(wparam);
  e.native_key_code = static_cast<int>(lparam);
  e.is_system_key = message == WM_SYSCHAR || message == WM_SYSKEYDOWN || message == WM_SYSKEYUP;
  e.type = (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) ? KEYEVENT_RAWKEYDOWN
           : (message == WM_KEYUP || message == WM_SYSKEYUP)   ? KEYEVENT_KEYUP
                                                               : KEYEVENT_CHAR;
  e.modifiers = Modifiers();
  if (lparam & (1 << 24)) e.modifiers |= EVENTFLAG_IS_KEY_PAD;
  if (message == WM_KEYDOWN || message == WM_KEYUP || message == WM_SYSKEYDOWN || message == WM_SYSKEYUP) {
    // cefclient GetCefKeyboardModifiers: left/right variants
    switch (wparam) {
      case VK_RETURN: if ((lparam >> 16) & KF_EXTENDED) e.modifiers |= EVENTFLAG_IS_KEY_PAD; break;
      case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
      case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
        if (!((lparam >> 16) & KF_EXTENDED)) e.modifiers |= EVENTFLAG_IS_KEY_PAD;
        break;
      case VK_SHIFT: e.modifiers |= (::GetKeyState(VK_LSHIFT) & 0x8000) ? EVENTFLAG_IS_LEFT : EVENTFLAG_IS_RIGHT; break;
      case VK_CONTROL: e.modifiers |= (::GetKeyState(VK_LCONTROL) & 0x8000) ? EVENTFLAG_IS_LEFT : EVENTFLAG_IS_RIGHT; break;
      case VK_MENU: e.modifiers |= (::GetKeyState(VK_LMENU) & 0x8000) ? EVENTFLAG_IS_LEFT : EVENTFLAG_IS_RIGHT; break;
      case VK_LWIN: e.modifiers |= EVENTFLAG_IS_LEFT; break;
      case VK_RWIN: e.modifiers |= EVENTFLAG_IS_RIGHT; break;
      default: break;
    }
  }
  browser_->GetHost()->SendKeyEvent(e);
}

LRESULT CALLBACK RootedOsrSurface::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  auto* self = reinterpret_cast<RootedOsrSurface*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self && self->hwnd_ == hwnd) return self->Handle(message, wparam, lparam);
  return ::DefWindowProcW(hwnd, message, wparam, lparam);
}

LRESULT RootedOsrSurface::Handle(UINT message, WPARAM wparam, LPARAM lparam) {
  switch (message) {
    case kBeginFrame: {
      queued_ = false;
      bool frames = false, tick = false;
      {
        std::lock_guard<std::mutex> l(lock_);
        frames = cef_frames_;
        tick = ticking_;
      }
      if (frames && browser_) BeginFrameNow();
      if (tick) OnTick();
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      ::BeginPaint(hwnd_, &ps);
      ::EndPaint(hwnd_, &ps);
      return 0;
    }
    case WM_NCHITTEST: {
      POINT p{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
      ::ScreenToClient(hwnd_, &p);
      if (InHit(p.x, p.y)) return HTCLIENT;
      // Outside the card: modal backdrop (confirm scrim) or click-through.
      if (backdrop_ && input_) return HTCLIENT;
      return HTTRANSPARENT;
    }
    case WM_MOUSEACTIVATE:
      return options_.activate ? MA_ACTIVATE : MA_NOACTIVATE;
    case WM_SETCURSOR:
      if (LOWORD(lparam) == HTCLIENT && cursor_) {
        POINT p{};
        ::GetCursorPos(&p);
        ::ScreenToClient(hwnd_, &p);
        if (InHit(p.x, p.y)) {
          ::SetCursor(cursor_);
          return TRUE;
        }
      }
      break;
    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE:
      Mouse(message, wparam, lparam);
      return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: {
      const int x = GET_X_LPARAM(lparam), y = GET_Y_LPARAM(lparam);
      Log("press hit=" + std::to_string(InHit(x, y) ? 1 : 0) + " input=" + std::to_string(input_ ? 1 : 0) + " frames=" +
          std::to_string(FramesOn() ? 1 : 0) + " pressed=" + std::to_string(pressed_) + " " + Counters());
      // 8.9.10.16: does the page repaint after the press (hover/active state)?
      if (InHit(x, y)) paint_log_ = (std::max)(paint_log_, 2);
      if (!InHit(x, y)) {
        if (backdrop_ && input_ && (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK)) {
          auto f = backdrop_;
          f();
        }
        return 0;
      }
      Mouse(message, wparam, lparam);
      return 0;
    }
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP:
      Mouse(message, wparam, lparam);
      return 0;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
      Wheel(message, wparam, lparam);
      return 0;
    case WM_CAPTURECHANGED:
      button_down_ = false;
      // 8.9.10.15: capture taken away mid-press: Chromium still needs the release.
      if (pressed_ && browser_ && reinterpret_cast<HWND>(lparam) != hwnd_) {
        CefMouseEvent e;
        e.x = pressed_at_.x;
        e.y = pressed_at_.y;
        e.modifiers = 0;
        for (const auto b : {MBT_LEFT, MBT_MIDDLE, MBT_RIGHT})
          if (pressed_ & (1 << b)) browser_->GetHost()->SendMouseClickEvent(e, b, true, 1);
        pressed_ = 0;
      }
      break;
    case WM_SETFOCUS:
      if (browser_) browser_->GetHost()->SetFocus(true);
      OnFocusChanged(true);
      return 0;
    case WM_KILLFOCUS:
      if (browser_) browser_->GetHost()->SetFocus(false);
      OnFocusChanged(false);
      return 0;
    case WM_GETDLGCODE:
      return DLGC_WANTALLKEYS | DLGC_WANTCHARS;
    case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP: case WM_CHAR: case WM_SYSCHAR:
      Key(message, wparam, lparam);
      // Alt+F4 and friends still reach the browser window.
      if (message == WM_SYSKEYDOWN || message == WM_SYSKEYUP || message == WM_SYSCHAR) break;
      return 0;
    default:
      break;
  }
  return ::DefWindowProcW(hwnd_, message, wparam, lparam);
}
