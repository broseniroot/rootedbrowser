#pragma once
// 8.9.10.13 (OSR-PLAN stage 1): menu ≡, downloads, shields and the close
// confirm as fully off-screen surfaces. At rest the layered window shows the
// live CEF frame as a card (anti-aliased radius, native shadow; the confirm
// also carries the .38 scrim). Opening/closing is native: the last frame is
// frozen into a snapshot and warped per frame by rooted::osr::Render
// (genie / fold / field / fade / slide / lift / Design API custom keyframes), interruptible from the
// current progress like the demo (docs/osr-demos/rooted-popups-motion-demo).
#include <chrono>
#include <functional>

#include "osr_surface.h"

class RootedOsrPopup : public RootedOsrSurface {
 public:
  enum class Kind { kMenu, kDownloads, kShields, kConfirm };
  // Null when the window cannot be created (caller keeps the windowed path).
  static CefRefPtr<RootedOsrPopup> Create(HWND main, Kind kind);

  Kind kind() const { return kind_; }
  // Card and anchor in main-window client px. The output window covers the
  // card plus its shadow pad and the path to the anchor (the confirm: the
  // whole client area for the scrim).
  void Place(const RECT& card, const RECT& anchor);
  // show=false ends with on_hidden once the card has gone (or at once).
  void Animate(bool show, rooted::osr::Effect effect, rooted::osr::Timing timing, std::function<void()> on_hidden = nullptr);
  void HideNow();
  bool Shown() const { return target_ > 0 || moving_ || pending_; }
  bool Moving() const { return moving_ || pending_; }
  double Progress() const { return u_; }
  void SetAccent(uint32_t argb) { accent_ = argb; }

 protected:
  void OnFrame() override;
  void OnTick() override;

 private:
  RootedOsrPopup(HWND main, Kind kind);
  void ComposeCardNow();
  void PresentRest();
  void PresentMotion();
  void StartMotion();
  void Finish();
  rooted::osr::Scene SceneNow() const;

  Kind kind_;
  RECT card_{0, 0, 1, 1}, anchor_{0, 0, 1, 1};
  int pad_ = 28, radius_ = 12;
  double scale_ = 1.0;
  uint32_t accent_ = 0xFFB6E9C7;
  rooted::osr::Image card_image_, out_;
  rooted::osr::Source snap_;
  uint64_t card_serial_ = 0, open_serial_ = 0;
  rooted::osr::Effect effect_ = rooted::osr::Effect::kGenie;
  rooted::osr::Timing timing_;
  double u_ = 0, from_ = 0, target_ = 0, duration_ = 1;
  bool moving_ = false, pending_ = false;
  std::chrono::steady_clock::time_point started_, pending_since_;
  std::function<void()> on_hidden_;
};
