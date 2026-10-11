#pragma once
// 8.9.10.13: native motion engine for the OSR surfaces (docs/OSR-PLAN.md §4).
// Pure C++17, no Windows/CEF types: every frame is a function of the progress
// u in [0,1] (0 = closed, 1 = open), computed from a snapshot of the card.
// The formulas are ported 1:1 from docs/osr-demos (rooted-popups-motion-demo,
// rooted-ai-chat-motion-demo); CSS px of the demo are multiplied by Scene::scale.
// Images are premultiplied BGRA, one uint32 per pixel (0xAARRGGBB), the same
// bytes CEF hands to OnPaint and UpdateLayeredWindow expects.
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace rooted {
namespace osr {

struct ShaderProgram;  // osr_shader.h (8.9.10.16, RSL)

struct Image {
  int w = 0, h = 0;
  std::vector<uint32_t> px;
  void Resize(int width, int height);  // cleared to transparent
  void Clear();
  bool Empty() const { return w <= 0 || h <= 0 || px.empty(); }
  uint32_t* Row(int y) { return px.data() + static_cast<size_t>(y) * static_cast<size_t>(w); }
  const uint32_t* Row(int y) const { return px.data() + static_cast<size_t>(y) * static_cast<size_t>(w); }
};

struct Rect {
  double x = 0, y = 0, w = 0, h = 0;
  double right() const { return x + w; }
  double bottom() const { return y + h; }
  double cx() const { return x + w / 2; }
  double cy() const { return y + h / 2; }
};

double Clamp01(double v);
double Lerp(double a, double b, double t);
// CSS cubic-bezier(x1,y1,x2,y2) at time t, solved exactly like the demo
// (8 Newton steps, then 40 bisection steps).
double CubicBezier(double x1, double y1, double x2, double y2, double t);
double EaseSoft(double t);   // (.2,.8,.2,1)
double EaseOut(double t);    // (.16,1,.3,1)
double EaseInOut(double t);  // (.65,0,.35,1)
double EaseFade(double t);   // (.4,0,.2,1)
double EasePop(double t);    // (.34,1.45,.64,1)

enum class Effect {
  kNone,
  // toolbar popups (menu, downloads, shields) and the close confirm
  kGenie, kFold, kField, kFade, kSlide, kLift,
  // AI chat only (kGenie / kFade / kSlide are shared ids, AI variants)
  kCurtain, kSpring, kJelly, kDepth, kDrift,
  // Design API panelMotion.mode "custom": CSS @keyframes of the collapse
  // (panelMotion.keyframes / easing), played natively (any scope).
  kCustom,
};
enum class Dir { kDown, kUp, kRight, kLeft };

// CSS timing function: linear, ease, ease-in, ease-out, ease-in-out,
// cubic-bezier(), steps(n[, jump-start|start|jump-end|end|jump-none|jump-both]),
// step-start, step-end, linear(<stops>).
struct Easing {
  enum class Kind { kBezier, kSteps, kLinearFn } kind = Kind::kBezier;
  double x1 = .25, y1 = .1, x2 = .25, y2 = 1;  // CSS "ease"
  int steps = 1;
  int jump = 1;  // 0 jump-start, 1 jump-end, 2 jump-none, 3 jump-both
  std::vector<std::pair<double, double>> points;  // linear(): (input, output)
  double At(double t) const;
};
bool ParseEasing(const std::string& text, Easing* out);

// One transform function; lengths in CSS px, translate also keeps its % part.
struct TransformFn {
  enum class Kind { kTranslate, kScale, kRotate, kSkew, kMatrix } kind = Kind::kTranslate;
  double v[6] = {0, 0, 0, 0, 0, 0};
  // translate: x px, x %, y px, y %; scale: sx, sy; rotate: rad; skew: ax, ay (rad);
  // matrix: a b c d e f (e, f in CSS px)
};
using TransformList = std::vector<TransformFn>;  // empty = none

// Design API panelMotion {mode:"custom", keyframes, easing, duration}: the
// body of `@keyframes … { from{…} 40%{…} to{…} }` that describes the COLLAPSE
// (the page used it with animation-direction normal to close, reverse to open;
// common.js panelMotionConfig). Same semantics natively: position k = 1 - u
// (u = open progress), animation-timing-function per keyframe segment
// (keyframe's own, else the panelMotion easing), implicit from/to = the card
// at rest, transform-origin 100% 0% of the card like the page. Animated:
// opacity, transform (translate[X|Y|3d], scale[X|Y|3d], rotate[Z], skew[X|Y],
// matrix, none) and the individual translate / rotate / scale properties.
// Anything else (border-radius, filter, …) is ignored like an unsupported
// declaration.
struct CustomMotion {
  struct Stop {
    double offset = 0;
    double opacity = 1;
    TransformList fns;
    Easing easing;
  };
  std::vector<Stop> opacity, transform, translate, rotate, scale;  // per-property tracks, by offset
  Easing easing;
  double origin_x = 1, origin_y = 0;  // fraction of the card
  // 8.9.10.16 (docs/CUSTOM-EFFECTS-PLAN.md): panelMotion.shader — a per-pixel /
  // per-mesh-vertex program (osr_shader.h) on top of the keyframes; null = none.
  std::shared_ptr<const ShaderProgram> shader;
  double duration_ms = 0;  // for the program's `dur`
};
// false (and *error) when nothing usable was found: the caller falls back to
// the scope's default effect like the page did for empty keyframes.
bool ParseCustomMotion(const std::string& keyframes, const std::string& easing, CustomMotion* out, std::string* error = nullptr);
// 8.9.10.16: keyframes and/or an RSL shader (panelMotion.shader, mesh in CSS px
// — <= 1 per pixel —, overflow = extra output area in CSS px). Either part may
// be empty; true when at least one is usable. *warning gets a non-fatal
// problem (e.g. the shader did not compile, the keyframes are used alone).
bool ParseCustomEffect(const std::string& keyframes, const std::string& easing, const std::string& shader, double mesh_css,
                       double overflow_css, CustomMotion* out, std::string* error = nullptr, std::string* warning = nullptr);
// At collapse position k in [0,1]: opacity, and the 2D matrix [a b c d e f]
// (x' = a x + c y + e) that maps the untransformed card (output px, inner =
// the card box, scale = CSS px -> px) to its frame position.
double CustomOpacityAt(const CustomMotion& m, double k);
void CustomMatrixAt(const CustomMotion& m, double k, const Rect& inner, double scale, double out[6]);
// Bounds of R (snapshot rect) over the whole motion (sampled), output px.
Rect CustomExtent(const CustomMotion& m, const Rect& R, const Rect& inner, double scale);

struct Timing {
  int open_ms = 0, close_ms = 0;
  std::shared_ptr<const CustomMotion> custom;  // Effect::kCustom only
};
Timing PopupTiming(Effect e);
Timing AiTiming(Effect e);
const char* EffectId(Effect e);

// «Анимация панелей и меню» (setting "motion"): genie | fade | slide | none.
// Old ids migrate to genie (OSR-PLAN §6.1).
std::string MigrateMotionSetting(const std::string& value);
// Design API scopes.<popup>.panelMotion.mode. Returns false for an empty,
// unknown or "inherit" mode (= use the setting). custom -> kCustom (the
// caller parses panelMotion.keyframes, ParseCustomMotion).
bool ParsePopupMode(const std::string& mode, Effect* out);
// AI chat: curtain genie slide spring jelly depth drift fade custom none
// (+ old ids macos/softScale/elastic). "auto"/empty/unknown -> false.
bool ParseAiMode(const std::string& mode, Effect* out);
Effect AiAutoEffect(const std::string& chat_style);

// Direction of opening: side of the anchor the card is attached to.
Dir DirectionFor(const Rect& card, const Rect& anchor);

struct Scene {
  Rect R;      // padded snapshot rect in output pixels (card + pad)
  Rect inner;  // the card itself
  Rect A;      // anchor (toolbar button) in output pixels
  Dir dir = Dir::kDown;
  double scale = 1.0;            // CSS px -> physical px
  uint32_t accent = 0xFFB6E9C7;  // straight ARGB (glow / ring / hex)
  double stage_w = 0, stage_h = 0;  // output size (AI travel distance)
  double origin_x = 0, origin_y = 0;  // output origin in window px (pattern phase)
  bool ai_right = false;  // AI: dock panel at the right edge (rows) vs bottom (columns)
  double scrim = 0.38;    // lift / custom on the confirm: backdrop alpha at rest (0 = none)
  const CustomMotion* custom = nullptr;  // Effect::kCustom
};

// A snapshot plus cached prefix sums (box-filtered strips). Build once per
// snapshot, render many frames.
class Source {
 public:
  void Set(const Image& image);
  void Set(Image&& image);
  const Image& image() const { return image_; }
  bool Empty() const { return image_.Empty(); }
  // Sums of the half-open source interval [a,b) along row y / column x,
  // premultiplied channels (B,G,R,A) as doubles averaged over the interval.
  void SampleRow(int y, double a, double b, double out[4]) const;
  void SampleCol(int x, double a, double b, double out[4]) const;
  // Bilinear sample at continuous source coordinates (pixel centers at +.5).
  void Bilinear(double x, double y, double out[4]) const;

 private:
  void BuildRows();
  void EnsureCols() const;
  Image image_;
  std::vector<uint32_t> rows_;          // (w+1)*4 per row
  mutable std::vector<uint32_t> cols_;  // (h+1)*4 per column, lazy
};

// Renders one frame into out (must be stage-sized; it is cleared first).
// ai=false: popup catalog (genie fold field fade slide lift none);
// ai=true: AI catalog (curtain genie slide spring jelly depth drift fade).
void Render(Effect effect, bool ai, const Source& snap, const Scene& scene, double u, Image& out);

// Card at rest: shadow `0 16px 36px rgba(0,0,0,.34), 0 2px 6px rgba(0,0,0,.18)`
// under the frame masked by an anti-aliased rounded rect. out is
// (w+2*pad) x (h+2*pad); the frame lands at (pad,pad).
void ComposeCard(const uint32_t* frame, int w, int h, int stride_px, double scale, int radius_px, int pad_px, Image& out);
// Same compose for a sub-rectangle frame placed at (x,y) of an existing image
// (used by the close confirm whose output also carries the scrim).
void ComposeCardAt(const uint32_t* frame, int w, int h, int stride_px, double scale, int radius_px, int x, int y, Image& out);
// Fills the whole image with black at the given alpha (premultiplied).
void FillScrim(Image& out, double alpha);
// Copies src over dst at (x,y) with source-over.
void BlendOver(const Image& src, int x, int y, Image& dst);

// Anti-aliased coverage of a rounded rect at pixel (px,py) (pixel square).
double RoundRectCoverage(double px, double py, const Rect& r, double radius);

// Window snapshot sanity: true when the image is all (near) black or fully
// transparent — some GPUs return that from PrintWindow; then no animation.
bool LooksBlank(const Image& image);

// Close-window CRT (popups demo, @keyframes crtoff + crtflash): t in [0,1]
// of 680 ms. src is the opaque window snapshot, out the same size.
constexpr int kCrtMs = 680;
struct CrtState { double sx = 1, sy = 1, brightness = 1, saturate = 1, opacity = 1, flash = 0; };
CrtState CrtAt(double t);
void RenderCrt(const Image& src, double t, Image& out);

// Omnibox stage 2 (omnibox demo, mode s2): open 180 ms outSoft, close
// 120 ms inSoft, resize 120 ms (curve by direction).
constexpr int kOmniboxOpenMs = 180, kOmniboxCloseMs = 120, kOmniboxResizeMs = 120;
double OmniboxOpenEase(double t);   // (.2,.8,.2,1)
double OmniboxCloseEase(double t);  // (.4,0,.9,.6)
// Composes the visible part of the suggestion card: frame (view size w x h,
// card at the top, or at the bottom when up), visible height `visible` px of
// card height `full` px, clip radius, drop shadows of s2, rim colour sampled
// from the card's top border. out is (w+2*pad) x (h+2*pad).
void ComposeOmnibox(const uint32_t* frame, int w, int h, int stride_px, double scale, double visible, double full, bool up,
                    int pad_px, uint32_t surface_argb, Image& out);

}  // namespace osr
}  // namespace rooted
