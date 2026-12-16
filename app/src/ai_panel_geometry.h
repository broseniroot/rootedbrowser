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

// AI-CHAT-STYLES-PLAN §10: window shape of the AI panel per the AI chat appearance setting.
// Must match VIEWS[...].mode in ui-source/ai-views.js.
enum AIPanelMode { kAIPanelDock = 0, kAIPanelFloat = 1, kAIPanelOverlay = 2 };
struct AIPanelLayout {
  int mode = kAIPanelDock;
  int width = 0, height = 0;  // CSS px, floating card only
  int radius = 0, margin = 0;  // CSS px
  bool sheet = false;          // floating card rises from below the content edge
};
inline AIPanelLayout AIPanelLayoutFor(const std::string& style) {
  // 8.9.10.1: every card rises from below the content edge like Neon — the
  // old 28 px lift popped the card in at full size and read as a glitch.
  // 8.9.10.2: small radii — a window region has no anti-aliasing, so a big
  // radius shows a long stair; the CSS card uses the same radius (ai-style-*.css).
  // Overlays rise over the page as a full-height sheet instead of popping in.
  if (style == "paper" || style == "graphite") return {kAIPanelFloat, 400, 640, 14, 16, true};
  if (style == "neon") return {kAIPanelFloat, 390, 720, 18, 16, true};
  if (style == "editorial") return {kAIPanelFloat, 380, 680, 16, 16, true};
  if (style == "glass" || style == "cosmos" || style == "studio") return {kAIPanelOverlay, 0, 0, 0, 0, true};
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
// Overlay: the whole content area, rising from below its bottom edge.
inline AIPanelRect AIOverlayRect(int left, int top, int right, int bottom, double progress) {
  AIPanelRect r;
  const double p = (std::max)(0.0, (std::min)(1.0, progress));
  r.w = (std::max)(0, right - left);
  r.h = (std::max)(0, bottom - top);
  r.x = left;
  r.y = top + static_cast<int>(std::lround((1.0 - p) * r.h));
  r.visible_h = (std::max)(0, (std::min)(r.h, bottom - r.y));
  return r;
}
// Rounded window region, row by row: a pixel belongs to the card when its
// centre lies inside the corner circle. Symmetric on all four corners (GDI's
// CreateRoundRectRgn is off by a pixel on the right/bottom and steps unevenly).
// Returns how many pixels row `row` (0 = outermost) is inset at radius r.
inline int AICornerInset(int r, int row) {
  if (r <= 0 || row < 0 || row >= r) return 0;
  const double dy = r - (row + 0.5);
  const double inset = r - std::sqrt((std::max)(0.0, static_cast<double>(r) * r - dy * dy)) - 0.5;
  return (std::max)(0, static_cast<int>(std::ceil(inset - 1e-9)));
}
}  // namespace rooted
