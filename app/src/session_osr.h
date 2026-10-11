#pragma once
// 8.9.10.12: the session-restore strip rendered off-screen (CEF OSR) into a
// per-pixel-alpha layered child window. Its own motion (orb -> strip ->
// content, and back; docs/osr-demos session demo) is drawn by the page
// (session-osr.js), composited by Chromium and presented on vsync.
// 8.9.10.13 (OSR-PLAN §3 stage 0): a thin RootedOsrSurface like every other
// off-screen surface — one layered window / DIB / vsync pacer / input / DPI
// implementation, one log (osr.log), one switch set (RootedOsrFeature
// "session": off with osr-off or session-osr-off) — and the same motion API
// as the popups: «Анимация панелей и меню» and Design API
// scopes.session.panelMotion pick the effect. genie (default) = the page's
// orb motion; fade / slide / custom keyframes = the native engine on a frozen
// frame (Animate), exactly like menu / downloads / shields; none = instant.
// Input goes to the bar only; the transparent glow margins are
// click-through. Windowed rendering stays as the fallback.
#include <chrono>
#include <functional>

#include "osr_surface.h"

class RootedSessionOsr : public RootedOsrSurface {
 public:
  // Null when OSR is off for the strip or the window cannot be created
  // (caller falls back to the windowed strip).
  static CefRefPtr<RootedSessionOsr> Create(HWND parent);

  // Parent client px: the output (bar + transparent margins) and the bar.
  // up: the toolbar is below the strip (tabs at the bottom).
  void SetBounds(const CefRect& output, const CefRect& bar, bool up);
  // Live page frames on / off (the page's own motion, or at rest).
  void Show(bool show);
  // kNone = the page's own motion (live frames once the page has a frame).
  // Native effect (fade / slide / custom): show waits for a fresh frame of the
  // page at rest, then plays u 0 -> 1 on it; hide freezes the current frame
  // and plays 1 -> 0, then on_hidden (the caller hides the strip). Reversible
  // from the current progress.
  void Animate(bool show, rooted::osr::Effect effect, rooted::osr::Timing timing, std::function<void()> on_hidden = nullptr);
  bool Moving() const { return moving_ || pending_; }

 protected:
  void OnFrame() override;
  void OnTick() override;

 private:
  explicit RootedSessionOsr(HWND parent);
  void PresentLive();
  void PresentMotion();
  void StartMotion();
  void Finish();

  rooted::osr::Image out_, live_;
  rooted::osr::Source snap_;
  RECT bar_{0, 0, 1, 1};
  bool up_ = false;
  rooted::osr::Effect effect_ = rooted::osr::Effect::kNone;
  rooted::osr::Timing timing_;
  double u_ = 1, from_ = 1, target_ = 1, duration_ = 1;
  bool moving_ = false, pending_ = false, fresh_ = true;
  uint64_t open_serial_ = 0;
  std::chrono::steady_clock::time_point started_, pending_since_;
  std::function<void()> on_hidden_;
};
