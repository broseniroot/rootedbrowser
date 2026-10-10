#pragma once
// 8.9.10.13 (OSR-PLAN stage 3): the AI chat window opens / closes as a
// snapshot. Close: PrintWindow of the live chat at rest; the live window goes
// at once (the page takes its width back underneath) and the snapshot plays
// the AI catalog effect (curtain / genie / slide / spring / jelly / depth /
// drift / fade, docs/osr-demos/rooted-ai-motion-demo) on a layered stage over
// the client area. Open: the cached snapshot of the last close plays forward,
// then the live window is shown under it and the stage drops two vsyncs later.
// No usable snapshot (blank PrintWindow, size/theme changed, first open) =
// the old native window motion.
#include <chrono>
#include <functional>

#include "osr_surface.h"

// PrintWindow(hwnd, flags | PW_RENDERFULLCONTENT) into an opaque image.
bool RootedOsrCapture(HWND hwnd, bool client_only, rooted::osr::Image* out);

class RootedAiStage : public RootedOsrSurface {
 public:
  static CefRefPtr<RootedAiStage> Create(HWND main);
  // card / anchor in main-window client px. show: u 0->1 (on_done at u=1,
  // the stage stays two more vsyncs above the live window); else 1->0.
  void Play(rooted::osr::Effect effect, const rooted::osr::Image& snapshot, const RECT& card, const RECT& anchor, bool ai_right,
            uint32_t accent, bool show, int ms, std::function<void()> on_done);
  void Stop();
  bool Playing() const { return playing_ || hold_ > 0; }

 protected:
  void OnTick() override;

 private:
  explicit RootedAiStage(HWND main);
  void Draw();

  rooted::osr::Source snap_;
  rooted::osr::Scene scene_;
  rooted::osr::Effect effect_ = rooted::osr::Effect::kCurtain;
  rooted::osr::Image out_;
  bool show_ = false, playing_ = false;
  int hold_ = 0;
  double u_ = 0, duration_ = 1;
  std::chrono::steady_clock::time_point started_;
  std::function<void()> on_done_;
};
