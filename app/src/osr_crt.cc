#include "osr_crt.h"

#include <dwmapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "osr_ai.h"  // RootedOsrCapture
#include "osr_surface.h"

namespace {
std::mutex g_lock;
std::condition_variable g_done;
int g_running = 0;
std::atomic<bool> g_abort{false};
std::vector<std::thread> g_threads;

struct Start {
  std::mutex lock;
  std::condition_variable cv;
  bool shown = false;
};

void RunCrt(rooted::osr::Image src, RECT screen, std::shared_ptr<Start> start) {
  const int w = src.w, h = src.h;
  static const wchar_t kClass[] = L"RootedCrt";
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = ::GetModuleHandleW(nullptr);
  wc.lpszClassName = kClass;
  ::RegisterClassExW(&wc);  // fails harmlessly when already registered
  HWND hwnd = ::CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, kClass, L"", WS_POPUP,
                                screen.left, screen.top, w, h, nullptr, nullptr, wc.hInstance, nullptr);
  HDC screen_dc = ::GetDC(nullptr);
  HDC dc = ::CreateCompatibleDC(screen_dc);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP bmp = ::CreateDIBSection(screen_dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = (dc && bmp) ? ::SelectObject(dc, bmp) : nullptr;
  auto signal = [&start]() {
    std::lock_guard<std::mutex> l(start->lock);
    start->shown = true;
    start->cv.notify_all();
  };
  if (hwnd && bits) {
    BOOL off = TRUE;
    ::DwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off));
    rooted::osr::Image out;
    out.Resize(w, h);
    const auto t0 = std::chrono::steady_clock::now();
    bool first = true;
    for (;;) {
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      const double t = (std::min)(1.0, ms / rooted::osr::kCrtMs);
      rooted::osr::RenderCrt(src, first ? 0.0 : t, out);
      std::memcpy(bits, out.px.data(), static_cast<size_t>(w) * h * 4);
      POINT dst{screen.left, screen.top}, zero{0, 0};
      SIZE size{w, h};
      BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
      ::UpdateLayeredWindow(hwnd, screen_dc, &dst, &size, dc, &zero, 0, &blend, ULW_ALPHA);
      if (first) {
        ::SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        ::DwmFlush();
        signal();
        first = false;
      }
      MSG msg;
      while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) ::DispatchMessageW(&msg);
      if (t >= 1.0 || g_abort) break;
      const auto before = std::chrono::steady_clock::now();
      if (FAILED(::DwmFlush())) ::Sleep(15);
      if (std::chrono::steady_clock::now() - before < std::chrono::milliseconds(3)) ::Sleep(4);
    }
  }
  signal();  // never leave the caller waiting
  if (old) ::SelectObject(dc, old);
  if (bmp) ::DeleteObject(bmp);
  if (dc) ::DeleteDC(dc);
  ::ReleaseDC(nullptr, screen_dc);
  if (hwnd) ::DestroyWindow(hwnd);
  std::lock_guard<std::mutex> l(g_lock);
  --g_running;
  g_done.notify_all();
}
}  // namespace

bool RootedCrtStart(HWND main) {
  if (!main || !::IsWindow(main) || !::IsWindowVisible(main) || ::IsIconic(main) || !RootedOsrFeature("close")) return false;
  BOOL motion = TRUE;
  ::SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &motion, 0);
  if (!motion) return false;
  rooted::osr::Image shot;
  if (!RootedOsrCapture(main, true, &shot)) return false;
  RECT client{};
  ::GetClientRect(main, &client);
  POINT origin{0, 0};
  ::ClientToScreen(main, &origin);
  const RECT screen{origin.x, origin.y, origin.x + shot.w, origin.y + shot.h};
  auto start = std::make_shared<Start>();
  {
    std::lock_guard<std::mutex> l(g_lock);
    ++g_running;
    try {
      g_threads.emplace_back(RunCrt, std::move(shot), screen, start);
    } catch (...) {
      --g_running;
      return false;
    }
  }
  std::unique_lock<std::mutex> l(start->lock);
  start->cv.wait_for(l, std::chrono::milliseconds(120), [&] { return start->shown; });
  RootedOsrLog("crt: started");
  return true;
}

void RootedCrtWait() {
  {
    std::unique_lock<std::mutex> l(g_lock);
    g_done.wait_for(l, std::chrono::milliseconds(1000), [] { return g_running == 0; });
  }
  g_abort = true;
  std::vector<std::thread> threads;
  {
    std::lock_guard<std::mutex> l(g_lock);
    threads.swap(g_threads);
  }
  for (auto& t : threads)
    if (t.joinable()) t.join();
}
