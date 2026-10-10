#include "session_osr.h"

#include <dwmapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>

namespace {
constexpr wchar_t kClass[] = L"RootedSessionOsr";
constexpr UINT kBeginFrame = WM_APP + 0x51;
bool g_osr_enabled = false;
}  // namespace

bool RootedSessionOsrDecide(const std::wstring& data_dir) {
  std::error_code ec;
  // 8.9.10.13: the common kill switch osr-off also turns the strip windowed.
  g_osr_enabled = !std::filesystem::exists(std::filesystem::path(data_dir) / L"session-osr-off", ec) &&
                  !std::filesystem::exists(std::filesystem::path(data_dir) / L"osr-off", ec);
  return g_osr_enabled;
}
bool RootedSessionOsrEnabled() { return g_osr_enabled; }

CefRefPtr<RootedSessionOsr> RootedSessionOsr::Create(HWND parent) {
  if (!g_osr_enabled || !parent) return nullptr;
  static ATOM atom = 0;
  if (!atom) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &RootedSessionOsr::WndProc;
    wc.hInstance = ::GetModuleHandleW(nullptr);
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    atom = ::RegisterClassExW(&wc);
    if (!atom) return nullptr;
  }
  CefRefPtr<RootedSessionOsr> osr = new RootedSessionOsr(parent);
  // Layered CHILD window (Windows 8+, rooted.manifest declares Windows 10):
  // it moves, minimizes and stacks with the browser window like the old
  // strip, and DWM blends its per-pixel alpha over the page below.
  osr->hwnd_ = ::CreateWindowExW(WS_EX_LAYERED | WS_EX_NOPARENTNOTIFY, kClass, L"", WS_CHILD | WS_CLIPSIBLINGS,
                                 0, 0, 1, 1, parent, nullptr, ::GetModuleHandleW(nullptr), nullptr);
  if (!osr->hwnd_) return nullptr;
  ::SetWindowLongPtrW(osr->hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(osr.get()));
  try {
    osr->pacer_ = std::thread([raw = osr.get()] { raw->PacerLoop(); });
  } catch (...) {
    ::DestroyWindow(osr->hwnd_);
    osr->hwnd_ = nullptr;
    return nullptr;
  }
  return osr;
}

RootedSessionOsr::RootedSessionOsr(HWND parent) : parent_(parent) {}

RootedSessionOsr::~RootedSessionOsr() {
  {
    std::lock_guard<std::mutex> l(lock_);
    quit_ = true;
    frames_ = false;
  }
  wake_.notify_one();
  if (pacer_.joinable()) pacer_.join();
  ReleaseBitmap();
  if (hwnd_ && ::IsWindow(hwnd_)) {
    ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    ::DestroyWindow(hwnd_);
  }
}

int RootedSessionOsr::FrameRate() const {
  HDC dc = ::GetDC(parent_);
  int hz = dc ? ::GetDeviceCaps(dc, VREFRESH) : 60;
  if (dc) ::ReleaseDC(parent_, dc);
  if (hz <= 1) hz = 60;  // 0/1 = "hardware default"
  return (std::clamp)(hz, 30, 240);
}

void RootedSessionOsr::Attach(CefRefPtr<CefBrowser> browser) {
  browser_ = browser;
  StartFrames();
}

void RootedSessionOsr::Detach() {
  StopFrames();
  {
    std::lock_guard<std::mutex> l(lock_);
    quit_ = true;
  }
  wake_.notify_one();
  if (pacer_.joinable()) pacer_.join();
  browser_ = nullptr;
  if (hwnd_ && ::IsWindow(hwnd_)) {
    ::SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    ::DestroyWindow(hwnd_);
  }
  hwnd_ = nullptr;
  ReleaseBitmap();
}

double RootedSessionOsr::Scale() const {
  const UINT dpi = parent_ ? ::GetDpiForWindow(parent_) : 96;
  return (dpi ? dpi : 96) / 96.0;
}

void RootedSessionOsr::SetBounds(int x, int y, int width, int height) {
  if (!hwnd_) return;
  width = (std::max)(1, width);
  height = (std::max)(1, height);
  const double scale = Scale();
  const bool resized = width != width_ || height != height_;
  const bool rescaled = std::abs(scale - scale_) > 1e-6;
  width_ = width;
  height_ = height;
  scale_ = scale;
  ::SetWindowPos(hwnd_, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
  if (browser_) {
    if (rescaled) browser_->GetHost()->NotifyScreenInfoChanged();
    if (resized || rescaled) browser_->GetHost()->WasResized();
  }
}

void RootedSessionOsr::Show(bool show) {
  if (!hwnd_) return;
  if (show) {
    StartFrames();
    if (!shown_) {
      shown_ = true;
      if (browser_) {
        browser_->GetHost()->WasHidden(false);
        browser_->GetHost()->Invalidate(PET_VIEW);
      }
    }
    ::ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
  } else {
    ::ShowWindow(hwnd_, SW_HIDE);
    if (shown_) {
      shown_ = false;
      StopFrames();
      // Idle while hidden: no begin frames, no renderer work. The last
      // bitmap is the fully transparent end of the hide motion, so the next
      // ShowWindow never flashes the old strip.
      if (browser_) browser_->GetHost()->WasHidden(true);
    }
  }
}

void RootedSessionOsr::Raise() {
  if (hwnd_) ::SetWindowPos(hwnd_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void RootedSessionOsr::StartFrames() {
  {
    std::lock_guard<std::mutex> l(lock_);
    if (quit_) return;
    frames_ = true;
  }
  wake_.notify_one();
}

void RootedSessionOsr::StopFrames() {
  std::lock_guard<std::mutex> l(lock_);
  frames_ = false;
}

void RootedSessionOsr::PacerLoop() {
  using Clock = std::chrono::steady_clock;
  for (;;) {
    {
      std::unique_lock<std::mutex> l(lock_);
      wake_.wait(l, [this] { return frames_ || quit_; });
      if (quit_) return;
    }
    const auto before = Clock::now();
    if (FAILED(::DwmFlush())) ::Sleep(15);
    if (Clock::now() - before < std::chrono::milliseconds(3)) ::Sleep(4);  // never spin
    bool post = false;
    HWND target = nullptr;
    {
      std::lock_guard<std::mutex> l(lock_);
      post = frames_ && !quit_;
      target = hwnd_;
    }
    if (post && target && !queued_.exchange(true) && !::PostMessageW(target, kBeginFrame, 0, 0)) queued_ = false;
  }
}

void RootedSessionOsr::GetViewRect(CefRefPtr<CefBrowser>, CefRect& rect) {
  const double scale = scale_ > 0 ? scale_ : 1.0;
  rect = CefRect(0, 0, (std::max)(1, static_cast<int>(std::ceil(width_ / scale))),
                 (std::max)(1, static_cast<int>(std::ceil(height_ / scale))));
}

bool RootedSessionOsr::GetScreenInfo(CefRefPtr<CefBrowser> browser, CefScreenInfo& info) {
  CefRect view;
  GetViewRect(browser, view);
  info.device_scale_factor = static_cast<float>(scale_ > 0 ? scale_ : 1.0);
  info.depth = 24;
  info.depth_per_component = 8;
  info.is_monochrome = false;
  info.rect = view;
  info.available_rect = view;
  return true;
}

bool RootedSessionOsr::GetScreenPoint(CefRefPtr<CefBrowser>, int view_x, int view_y, int& screen_x, int& screen_y) {
  if (!hwnd_) return false;
  POINT p{static_cast<LONG>(std::lround(view_x * scale_)), static_cast<LONG>(std::lround(view_y * scale_))};
  ::ClientToScreen(hwnd_, &p);
  screen_x = p.x;
  screen_y = p.y;
  return true;
}

void RootedSessionOsr::ReleaseBitmap() {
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

void RootedSessionOsr::OnPaint(CefRefPtr<CefBrowser>, PaintElementType type, const RectList&, const void* buffer, int width, int height) {
  if (type != PET_VIEW || !hwnd_ || !buffer || width <= 0 || height <= 0) return;
  if (width != bitmap_w_ || height != bitmap_h_ || !bits_) {
    ReleaseBitmap();
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = width;
    bi.bmiHeader.biHeight = -height;  // top-down, same row order as CEF
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC screen = ::GetDC(nullptr);
    memory_dc_ = ::CreateCompatibleDC(screen);
    bitmap_ = ::CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits_, nullptr, 0);
    ::ReleaseDC(nullptr, screen);
    if (!memory_dc_ || !bitmap_ || !bits_) {
      ReleaseBitmap();
      return;
    }
    old_bitmap_ = static_cast<HBITMAP>(::SelectObject(memory_dc_, bitmap_));
    bitmap_w_ = width;
    bitmap_h_ = height;
  }
  // CEF hands out premultiplied BGRA, which is exactly what ULW_ALPHA wants.
  std::memcpy(bits_, buffer, static_cast<size_t>(width) * height * 4);
  SIZE size{width, height};
  POINT source{0, 0};
  BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
  ::UpdateLayeredWindow(hwnd_, nullptr, nullptr, &size, memory_dc_, &source, 0, &blend, ULW_ALPHA);
}

bool RootedSessionOsr::OnCursorChange(CefRefPtr<CefBrowser>, CefCursorHandle cursor, cef_cursor_type_t, const CefCursorInfo&) {
  cursor_ = cursor;
  if (hwnd_) {
    POINT p{};
    ::GetCursorPos(&p);
    if (::WindowFromPoint(p) == hwnd_) ::SetCursor(cursor_);
  }
  return true;
}

int RootedSessionOsr::Modifiers() const {
  int m = 0;
  if (::GetKeyState(VK_SHIFT) & 0x8000) m |= EVENTFLAG_SHIFT_DOWN;
  if (::GetKeyState(VK_CONTROL) & 0x8000) m |= EVENTFLAG_CONTROL_DOWN;
  if (::GetKeyState(VK_MENU) & 0x8000) m |= EVENTFLAG_ALT_DOWN;
  if (::GetKeyState(VK_LBUTTON) & 0x8000) m |= EVENTFLAG_LEFT_MOUSE_BUTTON;
  if (::GetKeyState(VK_RBUTTON) & 0x8000) m |= EVENTFLAG_RIGHT_MOUSE_BUTTON;
  return m;
}

void RootedSessionOsr::Mouse(UINT message, LPARAM lparam) {
  if (!browser_) return;
  auto host = browser_->GetHost();
  CefMouseEvent e;
  const double scale = scale_ > 0 ? scale_ : 1.0;
  e.x = static_cast<int>(std::floor(static_cast<short>(LOWORD(lparam)) / scale));
  e.y = static_cast<int>(std::floor(static_cast<short>(HIWORD(lparam)) / scale));
  e.modifiers = Modifiers();
  switch (message) {
    case WM_MOUSEMOVE:
      if (!tracking_) {
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, hwnd_, 0};
        tracking_ = ::TrackMouseEvent(&t) != FALSE;
      }
      host->SendMouseMoveEvent(e, false);
      break;
    case WM_MOUSELEAVE:
      tracking_ = false;
      host->SendMouseMoveEvent(e, true);
      break;
    case WM_LBUTTONDOWN:
      ::SetCapture(hwnd_);
      mouse_down_ = true;
      if (::GetFocus() != hwnd_) ::SetFocus(hwnd_);
      host->SendMouseClickEvent(e, MBT_LEFT, false, 1);
      break;
    case WM_LBUTTONUP:
      if (mouse_down_) ::ReleaseCapture();
      mouse_down_ = false;
      host->SendMouseClickEvent(e, MBT_LEFT, true, 1);
      break;
    default:
      break;
  }
}

LRESULT CALLBACK RootedSessionOsr::WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  auto* self = reinterpret_cast<RootedSessionOsr*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (self && self->hwnd_ == hwnd) return self->Handle(message, wparam, lparam);
  return ::DefWindowProcW(hwnd, message, wparam, lparam);
}

LRESULT RootedSessionOsr::Handle(UINT message, WPARAM wparam, LPARAM lparam) {
  switch (message) {
    case kBeginFrame:
      queued_ = false;
      if (browser_) browser_->GetHost()->SendExternalBeginFrame();
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      ::BeginPaint(hwnd_, &ps);
      ::EndPaint(hwnd_, &ps);
      return 0;
    }
    case WM_SETCURSOR:
      if (LOWORD(lparam) == HTCLIENT && cursor_) {
        ::SetCursor(cursor_);
        return TRUE;
      }
      break;
    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
      Mouse(message, lparam);
      return 0;
    case WM_CAPTURECHANGED:
      mouse_down_ = false;
      break;
    case WM_SETFOCUS:
      if (browser_) browser_->GetHost()->SetFocus(true);
      return 0;
    case WM_KILLFOCUS:
      if (browser_) browser_->GetHost()->SetFocus(false);
      return 0;
    case WM_GETDLGCODE:
      return DLGC_WANTALLKEYS | DLGC_WANTCHARS;
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYDOWN:
    case WM_SYSKEYUP:
    case WM_CHAR:
    case WM_SYSCHAR: {
      if (!browser_) break;
      CefKeyEvent e;
      e.windows_key_code = static_cast<int>(wparam);
      e.native_key_code = static_cast<int>(lparam);
      e.is_system_key = message == WM_SYSCHAR || message == WM_SYSKEYDOWN || message == WM_SYSKEYUP;
      e.type = (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) ? KEYEVENT_RAWKEYDOWN
               : (message == WM_KEYUP || message == WM_SYSKEYUP)   ? KEYEVENT_KEYUP
                                                                   : KEYEVENT_CHAR;
      e.modifiers = Modifiers();
      if (lparam & (1 << 24)) e.modifiers |= EVENTFLAG_IS_KEY_PAD;
      browser_->GetHost()->SendKeyEvent(e);
      // Alt+F4 and friends must still reach the browser window.
      if (e.is_system_key) break;
      return 0;
    }
    default:
      break;
  }
  return ::DefWindowProcW(hwnd_, message, wparam, lparam);
}
