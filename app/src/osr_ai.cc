#include "osr_ai.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002
#endif

bool RootedOsrCapture(HWND hwnd, bool client_only, rooted::osr::Image* out) {
  if (!hwnd || !::IsWindow(hwnd) || !out) return false;
  RECT rc{};
  if (client_only) ::GetClientRect(hwnd, &rc);
  else {
    ::GetWindowRect(hwnd, &rc);
    ::OffsetRect(&rc, -rc.left, -rc.top);
  }
  const int w = rc.right - rc.left, h = rc.bottom - rc.top;
  if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return false;
  HDC screen = ::GetDC(nullptr);
  HDC dc = ::CreateCompatibleDC(screen);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP bmp = ::CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  bool ok = false;
  if (dc && bmp && bits) {
    HGDIOBJ old = ::SelectObject(dc, bmp);
    ok = ::PrintWindow(hwnd, dc, (client_only ? PW_CLIENTONLY : 0) | PW_RENDERFULLCONTENT) != FALSE;
    ::GdiFlush();
    if (ok) {
      out->Resize(w, h);
      const uint32_t* src = static_cast<const uint32_t*>(bits);
      for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i) out->px[i] = src[i] | 0xFF000000u;  // GDI leaves alpha undefined
    }
    ::SelectObject(dc, old);
  }
  if (bmp) ::DeleteObject(bmp);
  if (dc) ::DeleteDC(dc);
  ::ReleaseDC(nullptr, screen);
  if (ok && rooted::osr::LooksBlank(*out)) {
    RootedOsrLog("capture: blank PrintWindow, no snapshot motion");
    ok = false;
  }
  return ok;
}

CefRefPtr<RootedAiStage> RootedAiStage::Create(HWND main) {
  if (!RootedOsrFeature("ai") || !main) return nullptr;
  CefRefPtr<RootedAiStage> s = new RootedAiStage(main);
  if (!s->CreateWindowNow()) {
    RootedOsrLog("ai: stage window failed, native motion");
    return nullptr;
  }
  s->SetHitRect(RECT{0, 0, 0, 0});  // never takes input
  s->SetInputEnabled(false);
  return s;
}

RootedAiStage::RootedAiStage(HWND main) : RootedOsrSurface(main, Options{false, false}) {}

void RootedAiStage::Play(rooted::osr::Effect effect, const rooted::osr::Image& snapshot, const RECT& card, const RECT& anchor,
                         bool ai_right, uint32_t accent, bool show, int ms, std::function<void()> on_done) {
  if (!hwnd() || snapshot.Empty()) return;
  RECT client{};
  ::GetClientRect(parent(), &client);
  SetOutput(client, client);
  snap_.Set(snapshot);
  using rooted::osr::Rect;
  scene_ = rooted::osr::Scene{};
  scene_.inner = Rect{static_cast<double>(card.left), static_cast<double>(card.top), static_cast<double>(snapshot.w), static_cast<double>(snapshot.h)};
  scene_.R = scene_.inner;
  scene_.A = Rect{static_cast<double>(anchor.left), static_cast<double>(anchor.top), static_cast<double>(anchor.right - anchor.left),
                  static_cast<double>(anchor.bottom - anchor.top)};
  scene_.dir = rooted::osr::DirectionFor(scene_.inner, scene_.A);
  scene_.scale = Scale();
  scene_.accent = accent;
  scene_.stage_w = client.right;
  scene_.stage_h = client.bottom;
  scene_.ai_right = ai_right;
  effect_ = effect;
  show_ = show;
  hold_ = 0;
  u_ = show ? 0.0 : 1.0;
  duration_ = (std::max)(1, ms);
  on_done_ = std::move(on_done);
  started_ = std::chrono::steady_clock::now();
  playing_ = true;
  Draw();
  Raise();
  ShowWindowNow(true);
  SetTicking(true);
}

void RootedAiStage::Stop() {
  playing_ = false;
  hold_ = 0;
  on_done_ = nullptr;
  SetTicking(false);
  ShowWindowNow(false);
}

void RootedAiStage::Draw() {
  const RECT o = output();
  const int w = o.right - o.left, h = o.bottom - o.top;
  if (w <= 0 || h <= 0) return;
  if (out_.w != w || out_.h != h) out_.Resize(w, h);
  rooted::osr::Render(effect_, true, snap_, scene_, u_, out_);
  Present(out_);
}

void RootedAiStage::OnTick() {
  if (hold_ > 0) {
    if (--hold_ == 0) {
      SetTicking(false);
      ShowWindowNow(false);
    }
    return;
  }
  if (!playing_) {
    SetTicking(false);
    return;
  }
  const double k = rooted::osr::Clamp01(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started_).count() / duration_);
  u_ = show_ ? k : 1.0 - k;
  Draw();
  if (k < 1) return;
  playing_ = false;
  auto done = std::move(on_done_);
  on_done_ = nullptr;
  if (show_) hold_ = 2;  // live window under the last frame for two vsyncs
  else {
    SetTicking(false);
    ShowWindowNow(false);
  }
  if (done) done();
}
