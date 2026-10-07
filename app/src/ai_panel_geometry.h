#pragma once
#include <algorithm>
#include <cmath>
#include <string>
namespace rooted {
// Stable page viewport while a fixed-width AI window slides over its right edge.
// Native final layout is committed once on completion, never once per frame.
inline int AIPageRight(int left, int right, int visible_panel, bool moving) {
  return (std::max)(left, right - (moving ? 0 : (std::max)(0, visible_panel)));
}

// AI-CHAT-STYLES-PLAN §10: window shape of the AI panel per «Вид ИИ-чата».
// Must match VIEWS[...].mode in ui-source/ai-views.js.
enum AIPanelMode { kAIPanelDock = 0, kAIPanelFloat = 1, kAIPanelOverlay = 2 };
struct AIPanelLayout {
  int mode = kAIPanelDock;
  int width = 0, height = 0;  // CSS px, floating card only
  int radius = 0, margin = 0;  // CSS px
  bool sheet = false;          // floating card rises from below the content edge
};
inline AIPanelLayout AIPanelLayoutFor(const std::string& style) {
  // 8.9.10.1: every card rises from below the content edge like «Неон» — the
  // old 28 px lift popped the card in at full size and read as a glitch.
  if (style == "paper" || style == "graphite") return {kAIPanelFloat, 400, 640, 22, 16, true};
  if (style == "neon") return {kAIPanelFloat, 390, 720, 36, 16, true};
  if (style == "editorial") return {kAIPanelFloat, 380, 680, 30, 16, true};
  if (style == "glass" || style == "cosmos" || style == "studio") return {kAIPanelOverlay, 0, 0, 0, 0, false};
  return {};
}
// Floating card in client pixels of the main window. progress 0..1 is the
// open/close motion: the card rises by 28 CSS px (a sheet rises by its height).
struct AIPanelRect { int x = 0, y = 0, w = 0, h = 0, visible_h = 0; };
inline int AIPanelPx(int css, int dpi) { return static_cast<int>(std::lround(css * static_cast<double>(dpi) / 96.0)); }
inline AIPanelRect AIFloatRect(const AIPanelLayout& l, int left, int top, int right, int bottom, int dpi, double progress) {
  AIPanelRect r;
  const int m = AIPanelPx(l.margin, dpi);
  r.w = (std::max)(0, (std::min)(AIPanelPx(l.width, dpi), right - left - 2 * m));
  r.h = (std::max)(0, (std::min)(AIPanelPx(l.height, dpi), bottom - top - 2 * m));
  const double p = (std::max)(0.0, (std::min)(1.0, progress));
  const int rise = l.sheet ? r.h + m : AIPanelPx(28, dpi);
  r.x = right - m - r.w;
  r.y = bottom - m - r.h + static_cast<int>(std::lround((1.0 - p) * rise));
  r.visible_h = (std::max)(0, (std::min)(r.h, bottom - r.y));
  return r;
}
}  // namespace rooted
