#include "osr_popup.h"

#include <algorithm>
#include <cmath>
#include <utility>

using rooted::osr::Effect;
using rooted::osr::Image;
using rooted::osr::Rect;

namespace {
constexpr double kScrim = .38;  // demo #scrim rgba(0,0,0,.38)
const char* KindName(RootedOsrPopup::Kind k) {
  switch (k) {
    case RootedOsrPopup::Kind::kMenu: return "menu";
    case RootedOsrPopup::Kind::kDownloads: return "downloads";
    case RootedOsrPopup::Kind::kShields: return "shields";
    case RootedOsrPopup::Kind::kConfirm: return "confirm";
  }
  return "popup";
}
Rect ToRect(const RECT& r) { return Rect{static_cast<double>(r.left), static_cast<double>(r.top), static_cast<double>(r.right - r.left), static_cast<double>(r.bottom - r.top)}; }
}  // namespace

CefRefPtr<RootedOsrPopup> RootedOsrPopup::Create(HWND main, Kind kind) {
  if (!RootedOsrFeature("popups") || !main) return nullptr;
  CefRefPtr<RootedOsrPopup> p = new RootedOsrPopup(main, kind);
  if (!p->CreateWindowNow()) {
    RootedOsrLog(std::string("popup ") + KindName(kind) + ": window failed, windowed fallback");
    return nullptr;
  }
  p->SetLogName(std::string("popup ") + KindName(kind));
  if (kind == Kind::kConfirm) {
    // Clicking the scrim = «Отмена» (demo: pointerdown outside the card).
    p->SetBackdropClick(nullptr);
  }
  return p;
}

RootedOsrPopup::RootedOsrPopup(HWND main, Kind kind) : RootedOsrSurface(main, Options{false, true}), kind_(kind) {}

void RootedOsrPopup::Place(const RECT& card, const RECT& anchor) {
  if (!hwnd()) return;
  card_ = card;
  anchor_ = anchor;
  scale_ = Scale();
  pad_ = static_cast<int>(std::lround(28 * scale_));
  // 8.9.10.15 (owner: углы меню всё ещё пиксельные): the menu card is
  // rounded 16 px in CSS (workspace.css body.menu .popup-body); a 12 px mask
  // left the square page background between the two arcs as a dark wedge.
  radius_ = static_cast<int>(std::lround((kind_ == Kind::kMenu ? 16 : 12) * scale_));
  RECT client{};
  ::GetClientRect(parent(), &client);
  RECT out = client;
  if (kind_ != Kind::kConfirm) {
    // card + pad, the anchor + pad, and the fold's path (cx from the anchor,
    // half the card width either side).
    RECT c{card.left - pad_, card.top - pad_, card.right + pad_, card.bottom + pad_};
    RECT a{anchor.left - pad_, anchor.top - pad_, anchor.right + pad_, anchor.bottom + pad_};
    const LONG acx = (anchor.left + anchor.right) / 2, half = (card.right - card.left) / 2 + pad_;
    RECT f{acx - half, c.top, acx + half, c.bottom};
    RECT u1{}, u2{};
    ::UnionRect(&u1, &c, &a);
    ::UnionRect(&u2, &u1, &f);
    if (effect_ == Effect::kCustom && timing_.custom) {
      // panelMotion "custom": everywhere the keyframes take the card.
      const Rect cr{static_cast<double>(c.left), static_cast<double>(c.top), static_cast<double>(c.right - c.left), static_cast<double>(c.bottom - c.top)};
      const Rect e = rooted::osr::CustomExtent(*timing_.custom, cr, ToRect(card), scale_);
      RECT x{static_cast<LONG>(std::floor(e.x)) - 2, static_cast<LONG>(std::floor(e.y)) - 2, static_cast<LONG>(std::ceil(e.right())) + 2,
             static_cast<LONG>(std::ceil(e.bottom())) + 2};
      RECT u3{};
      ::UnionRect(&u3, &u2, &x);
      u2 = u3;
    }
    if (!::IntersectRect(&out, &u2, &client)) out = c;
  }
  RECT view{card.left - out.left, card.top - out.top, card.right - out.left, card.bottom - out.top};
  SetOutput(out, view);
  SetHitRect(view);
  if (!moving_ && !pending_ && u_ >= 1) PresentRest();
}

void RootedOsrPopup::ComposeCardNow() {
  if (frame().empty() || frame_w() <= 0 || frame_h() <= 0) return;
  rooted::osr::ComposeCard(frame().data(), frame_w(), frame_h(), frame_w(), scale_, radius_, pad_, card_image_);
  card_serial_ = frame_serial();
}

rooted::osr::Scene RootedOsrPopup::SceneNow() const {
  const RECT o = output();
  rooted::osr::Scene s;
  s.scale = scale_;
  s.inner = Rect{static_cast<double>(card_.left - o.left), static_cast<double>(card_.top - o.top), static_cast<double>(frame_w()),
                 static_cast<double>(frame_h())};
  s.R = Rect{s.inner.x - pad_, s.inner.y - pad_, static_cast<double>(snap_.image().w), static_cast<double>(snap_.image().h)};
  Rect a = ToRect(anchor_);
  a.x -= o.left;
  a.y -= o.top;
  s.A = a;
  s.dir = rooted::osr::DirectionFor(s.inner, s.A);
  s.accent = accent_;
  s.stage_w = o.right - o.left;
  s.stage_h = o.bottom - o.top;
  s.origin_x = o.left;
  s.origin_y = o.top;
  s.scrim = kind_ == Kind::kConfirm ? kScrim : 0.0;
  s.custom = timing_.custom.get();
  return s;
}

void RootedOsrPopup::PresentRest() {
  const RECT o = output();
  const int w = o.right - o.left, h = o.bottom - o.top;
  if (w <= 0 || h <= 0) return;
  if (card_serial_ != frame_serial()) ComposeCardNow();
  if (card_image_.Empty()) return;
  if (out_.w != w || out_.h != h) out_.Resize(w, h);
  else out_.Clear();
  if (kind_ == Kind::kConfirm) rooted::osr::FillScrim(out_, kScrim);
  rooted::osr::BlendOver(card_image_, card_.left - o.left - pad_, card_.top - o.top - pad_, out_);
  Present(out_);
}

void RootedOsrPopup::PresentMotion() {
  const RECT o = output();
  const int w = o.right - o.left, h = o.bottom - o.top;
  if (w <= 0 || h <= 0) return;
  if (out_.w != w || out_.h != h) out_.Resize(w, h);
  rooted::osr::Render(effect_, false, snap_, SceneNow(), u_, out_);
  Present(out_);
}

void RootedOsrPopup::StartMotion() {
  pending_ = false;
  if (card_serial_ != frame_serial()) ComposeCardNow();
  const double ms = target_ > 0 ? timing_.open_ms : timing_.close_ms;
  if (card_image_.Empty() || effect_ == Effect::kNone || ms <= 0) {
    u_ = target_;
    Finish();
    return;
  }
  snap_.Set(card_image_);
  from_ = u_;
  duration_ = (std::max)(1.0, ms * std::fabs(target_ - u_));
  started_ = std::chrono::steady_clock::now();
  moving_ = true;
  SetInputEnabled(false);
  SetTicking(true);
  PresentMotion();
  ShowWindowNow(true, target_ > 0 ? "open motion" : "close motion");
}

void RootedOsrPopup::Animate(bool show, Effect effect, rooted::osr::Timing timing, std::function<void()> on_hidden) {
  if (!hwnd()) return;
  const bool replace = effect == Effect::kCustom || effect_ == Effect::kCustom;
  effect_ = effect;
  timing_ = std::move(timing);
  if (replace && kind_ != Kind::kConfirm) Place(card_, anchor_);  // output covers the custom path
  if (!show) on_hidden_ = std::move(on_hidden);
  const double target = show ? 1.0 : 0.0;
  if (target == target_ && (moving_ || pending_ || u_ == target)) {
    if (!show && u_ <= 0 && !moving_ && !pending_) Finish();
    return;
  }
  target_ = target;
  if (show) {
    // 8.9.10.15: a hide that is turned around must not run its callback later.
    on_hidden_ = nullptr;
    Log(std::string("open requested u=") + std::to_string(u_).substr(0, 4) + (moving_ ? " (reversing)" : ""));
    SetHidden(false);  // begin frames on + Invalidate (watched, osr_surface.cc)
    if (!moving_ && u_ <= 0) {
      // Wait for a fresh frame of the page (≤ 1 frame; safety in OnTick).
      pending_ = true;
      open_serial_ = frame_serial();
      pending_since_ = std::chrono::steady_clock::now();
      SetTicking(true);
      return;
    }
    StartMotion();
    if (kind_ == Kind::kMenu || kind_ == Kind::kConfirm) ::SetFocus(hwnd());
    return;
  }
  if (pending_) {  // closed before it ever appeared
    pending_ = false;
    u_ = 0;
    Finish();
    return;
  }
  // Closing from rest: freeze the current frame.
  if (!moving_) ComposeCardNow();
  StartMotion();
}

void RootedOsrPopup::HideNow() {
  pending_ = false;
  moving_ = false;
  target_ = 0;
  u_ = 0;
  Finish();
}

void RootedOsrPopup::Finish() {
  moving_ = false;
  SetTicking(false);
  if (u_ >= 1) {
    // 8.9.10.15 (owner: после анимаций попапы не реагируют ни на что): the
    // card at rest always has live frames and input, whatever path led here.
    SetHidden(false);
    SetInputEnabled(true);
    PresentRest();
    ShowWindowNow(true, "at rest");
    if (kind_ == Kind::kMenu || kind_ == Kind::kConfirm) ::SetFocus(hwnd());
    Log("at rest " + Counters());
    return;
  }
  SetInputEnabled(false);
  ShowWindowNow(false, "closed");
  SetHidden(true);
  auto done = std::move(on_hidden_);
  on_hidden_ = nullptr;
  if (done) done();
}

void RootedOsrPopup::OnFrame() {
  if (pending_ && frame_serial() > open_serial_) {
    StartMotion();
    if (kind_ == Kind::kMenu || kind_ == Kind::kConfirm) ::SetFocus(hwnd());
    return;
  }
  if (!moving_ && u_ >= 1) PresentRest();  // live card at rest
}

void RootedOsrPopup::OnTick() {
  const auto now = std::chrono::steady_clock::now();
  if (pending_) {
    // The page never repainted (nothing changed): open from the last frame.
    if (std::chrono::duration<double, std::milli>(now - pending_since_).count() > 150 && !frame().empty()) {
      // 8.9.10.16: this is the «frozen frame» path of OWNER-REQUESTS 0б — log it.
      Log("no fresh paint in 150 ms, opening from the last frame " + Counters());
      StartMotion();
    }
    else if (std::chrono::duration<double, std::milli>(now - pending_since_).count() > 1000) {
      RootedOsrLog(std::string("popup ") + KindName(kind_) + ": no frame in 1 s");
      pending_ = false;
      u_ = target_ = 0;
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
