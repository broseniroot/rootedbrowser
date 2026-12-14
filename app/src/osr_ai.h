#pragma once
// 8.9.10.13 (OSR-PLAN stage 3): the AI chat window opens / closes as a
// snapshot. Close: PrintWindow of the live chat at rest; the live window goes
// at once (the page takes its width back underneath) and the snapshot plays
// the AI catalog effect (curtain / genie / slide / spring / jelly / depth /
// drift / fade, docs/osr-demos/rooted-ai-motion-demo) on a layered stage over
// the client area. Open: the cached snapshot of the last close plays forward,
// then the live window is shown under it and the stage drops two vsyncs later.
// No cached snapshot (first open, size/theme/design changed): the chat is
// laid out at rest with an empty window region (on screen nothing changes),
// DevTools Page.captureScreenshot takes the picture (RootedAiDevToolsShot) and
// the open plays from it. A failed / late (> 1.5 s) capture or a blank
// PrintWindow = the old native window motion.
#include <chrono>
#include <functional>
#include <memory>

#include "osr_surface.h"

// PrintWindow(hwnd, flags | PW_RENDERFULLCONTENT) into an opaque image.
bool RootedOsrCapture(HWND hwnd, bool client_only, rooted::osr::Image* out);
// DevTools Page.captureScreenshot (PNG of the viewport, no front-end needed)
// into an opaque image; works while the window shows nothing on screen. UI
// thread; done runs exactly once (false on error, blank picture or timeout).
void RootedAiDevToolsShot(CefRefPtr<CefBrowser> browser, int timeout_ms, std::function<void(bool, rooted::osr::Image)> done);
// Fits a capture to w x h (bilinear when the size differs) and gives a
// floating card (radius_px > 0) its anti-aliased corners.
void RootedAiFitShot(rooted::osr::Image& shot, int w, int h, int radius_px);

class RootedAiStage : public RootedOsrSurface {
 public:
  static CefRefPtr<RootedAiStage> Create(HWND main);
  // card / anchor in main-window client px. show: u 0->1 (on_done at u=1,
  // the stage stays two more vsyncs above the live window); else 1->0.
  void Play(rooted::osr::Effect effect, const rooted::osr::Image& snapshot, const RECT& card, const RECT& anchor, bool ai_right,
            uint32_t accent, bool show, int ms, std::function<void()> on_done,
            std::shared_ptr<const rooted::osr::CustomMotion> custom = nullptr);
  // Turns a running motion (or the hold after an open) around from the
  // current frame; false when there is nothing to reverse.
  bool Reverse(bool show, int ms, std::function<void()> on_done);
  void Stop();
  bool Playing() const { return playing_ || hold_ > 0; }

 protected:
  void OnTick() override;

 private:
  explicit RootedAiStage(HWND main);
  void Draw();

  rooted::osr::Source snap_;
  rooted::osr::Scene scene_;
  std::shared_ptr<const rooted::osr::CustomMotion> custom_;
  rooted::osr::Effect effect_ = rooted::osr::Effect::kCurtain;
  rooted::osr::Image out_;
  bool show_ = false, playing_ = false;
  int hold_ = 0;
  double u_ = 0, duration_ = 1;
  std::chrono::steady_clock::time_point started_;
  std::function<void()> on_done_;
};
