#include "session_osr.h"

#include <algorithm>
#include <cmath>
#include <utility>

using rooted::osr::Effect;
using rooted::osr::Rect;

CefRefPtr<RootedSessionOsr> RootedSessionOsr::Create(HWND parent) {
  if (!RootedOsrFeature("session") || !parent) return nullptr;
  CefRefPtr<RootedSessionOsr> osr = new RootedSessionOsr(parent);
  if (!osr->CreateWindowNow()) {
    RootedOsrLog("session: window failed, windowed strip");
    return nullptr;
  }
  osr->SetLogName("session");  // 8.9.10.16: frame / input diagnostics in osr.log
  return osr;
}

RootedSessionOsr::RootedSessionOsr(HWND parent) : RootedOsrSurface(parent, Options{false, true}) {}

void RootedSessionOsr::SetBounds(const CefRect& output, const CefRect& bar, bool up) {
  if (!hwnd()) return;
  const int w = (std::max)(1, output.width), h = (std::max)(1, output.height);
  SetOutput(RECT{output.x, output.y, output.x + w, output.y + h}, RECT{0, 0, w, h});
  // The bar takes input; the glow / seam margins around it pass clicks to the page.
  RECT hit{bar.x - output.x, bar.y - output.y, bar.x - output.x + bar.width, bar.y - output.y + bar.height};
  RECT all{0, 0, w, h};
  if (!::IntersectRect(&hit, &hit, &all)) hit = all;
  bar_ = hit;
  up_ = up;
  SetHitRect(hit);
}

void RootedSessionOsr::Show(bool show) {
  if (!hwnd()) return;
  if (show) {
    SetHidden(false);  // begin frames + WasHidden(false) + Invalidate
    ShowWindowNow(true);
    return;
  }
  moving_ = pending_ = false;
  on_hidden_ = nullptr;
  u_ = from_ = target_ = 1;
  fresh_ = true;  // the next Animate(show) opens from 0
  SetTicking(false);
  SetInputEnabled(true);
  ShowWindowNow(false);
  // Idle while hidden: no begin frames (8.9.10.16: Chromium is not told
  // WasHidden, see osr_surface.h SetHidden). The last frame is
  // the fully transparent end of the hide motion, so the next show never
  // flashes the old strip.
  SetHidden(true);
}

void RootedSessionOsr::PresentLive() {
  // The page draws everything at rest (shape, glow, its own motion).
  if (frame().empty() || frame_w() <= 0 || frame_h() <= 0) return;
  live_.w = frame_w();
  live_.h = frame_h();
  live_.px = frame();
  Present(live_);
}

void RootedSessionOsr::PresentMotion() {
  const Rect full{0, 0, static_cast<double>(snap_.image().w), static_cast<double>(snap_.image().h)};
  if (out_.w != snap_.image().w || out_.h != snap_.image().h) out_.Resize(snap_.image().w, snap_.image().h);
  rooted::osr::Scene s;
  s.scale = Scale();
  s.R = full;
  s.inner = Rect{static_cast<double>(bar_.left), static_cast<double>(bar_.top), static_cast<double>(bar_.right - bar_.left),
                 static_cast<double>(bar_.bottom - bar_.top)};
  // Anchor: the toolbar edge the strip hangs from (above it, or below with dir=up).
  s.A = up_ ? Rect{s.inner.x, s.inner.bottom() + 1, s.inner.w, 1} : Rect{s.inner.x, s.inner.y - 2, s.inner.w, 1};
  s.dir = up_ ? rooted::osr::Dir::kUp : rooted::osr::Dir::kDown;
  s.stage_w = full.w;
  s.stage_h = full.h;
  s.scrim = 0;
  s.custom = timing_.custom.get();
  rooted::osr::Render(effect_, false, snap_, s, u_, out_);
  Present(out_);
}

void RootedSessionOsr::StartMotion() {
  pending_ = false;
  const double ms = target_ > 0 ? timing_.open_ms : timing_.close_ms;
  if (frame().empty() || effect_ == Effect::kNone || ms <= 0) {
    u_ = target_;
    Finish();
    return;
  }
  rooted::osr::Image shot;
  shot.w = frame_w();
  shot.h = frame_h();
  shot.px = frame();
  snap_.Set(std::move(shot));
  from_ = u_;
  duration_ = (std::max)(1.0, ms * std::fabs(target_ - u_));
  started_ = std::chrono::steady_clock::now();
  moving_ = true;
  SetInputEnabled(false);
  SetTicking(true);
  PresentMotion();
  ShowWindowNow(true);
}

void RootedSessionOsr::Animate(bool show, Effect effect, rooted::osr::Timing timing, std::function<void()> on_hidden) {
  if (!hwnd()) return;
  effect_ = effect;
  timing_ = std::move(timing);
  if (!show) on_hidden_ = std::move(on_hidden);
  const double target = show ? 1.0 : 0.0;
  if (show) {
    SetHidden(false);
    if (fresh_ && !moving_ && !pending_) u_ = 0;  // a fresh open (after Show(false))
    fresh_ = false;
    target_ = 1;
    if (!moving_) {
      // The page was told to jump to rest; wait for that frame (≤ 1 frame, safety in OnTick).
      pending_ = true;
      open_serial_ = frame_serial();
      pending_since_ = std::chrono::steady_clock::now();
      SetTicking(true);
      return;
    }
    StartMotion();
    return;
  }
  target_ = target;
  if (pending_) {  // hidden before it ever appeared
    pending_ = false;
    u_ = 0;
    Finish();
    return;
  }
  StartMotion();  // from rest: the current frame is frozen
}

void RootedSessionOsr::Finish() {
  moving_ = false;
  SetTicking(false);
  if (u_ >= 1) {
    SetInputEnabled(true);
    PresentLive();
    ShowWindowNow(true);
    return;
  }
  // Leave a transparent last frame for the next ShowWindow.
  if (!snap_.Empty()) {
    out_.Resize(snap_.image().w, snap_.image().h);
    Present(out_);
  }
  auto done = std::move(on_hidden_);
  on_hidden_ = nullptr;
  if (done) done();
}

void RootedSessionOsr::OnFrame() {
  if (pending_) {
    if (frame_serial() > open_serial_) StartMotion();
    return;
  }
  if (!moving_ && u_ >= 1) PresentLive();  // live page (its own orb motion, or at rest)
}

void RootedSessionOsr::OnTick() {
  const auto now = std::chrono::steady_clock::now();
  if (pending_) {
    const double waited = std::chrono::duration<double, std::milli>(now - pending_since_).count();
    if (waited > 150 && !frame().empty()) StartMotion();  // nothing repainted: the last frame is current
    else if (waited > 1000) {
      RootedOsrLog("session: no frame in 1 s");
      pending_ = false;
      u_ = target_;
      Finish();
    }
    return;
  }
  if (!moving_) {
    SetTicking(false);
    return;
  }
  const double k = rooted::osr::Clamp01(std::chrono::duration<double, std::milli>(now - started_).count() / duration_);
  u_ = from_ + (target_ - from_) * k;
  if (k >= 1) {
    u_ = target_;
    Finish();
    return;
  }
  PresentMotion();
}
