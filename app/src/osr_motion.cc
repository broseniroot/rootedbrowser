#include "osr_motion.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rooted {
namespace osr {
namespace {

constexpr double kPi = 3.14159265358979323846;

struct Px { double b = 0, g = 0, r = 0, a = 0; };

inline Px Unpack(uint32_t p) {
  return Px{static_cast<double>(p & 255), static_cast<double>((p >> 8) & 255), static_cast<double>((p >> 16) & 255),
            static_cast<double>(p >> 24)};
}
inline uint32_t Pack(double b, double g, double r, double a) {
  const auto c = [](double v) { return static_cast<uint32_t>(std::clamp(v, 0.0, 255.0) + 0.5); };
  uint32_t A = c(a), B = c(b), G = c(g), R = c(r);
  // Premultiplied invariant: no channel above alpha.
  if (B > A) B = A;
  if (G > A) G = A;
  if (R > A) R = A;
  return (A << 24) | (R << 16) | (G << 8) | B;
}
// Source-over of a premultiplied colour onto d.
inline void Over(uint32_t& d, double b, double g, double r, double a) {
  if (a <= 0.001) return;
  if (a >= 254.999 && (d >> 24) == 0) {
    d = Pack(b, g, r, a);
    return;
  }
  const Px o = Unpack(d);
  const double k = 1.0 - a / 255.0;
  d = Pack(b + o.b * k, g + o.g * k, r + o.r * k, a + o.a * k);
}
inline void OverStraight(uint32_t& d, uint32_t argb, double alpha) {
  const double a = (argb >> 24) * std::clamp(alpha, 0.0, 1.0);
  const double k = a / 255.0;
  Over(d, (argb & 255) * k, ((argb >> 8) & 255) * k, ((argb >> 16) & 255) * k, a);
}

double Erf(double x) { return std::erf(x); }
// 1-D Gaussian blur (sigma) of a box [lo,hi] evaluated at x.
inline double BlurBox(double x, double lo, double hi, double sigma) {
  if (sigma <= 0.01) return (x >= lo && x < hi) ? 1.0 : 0.0;
  const double k = 1.0 / (sigma * std::sqrt(2.0));
  return 0.5 * (Erf((hi - x) * k) - Erf((lo - x) * k));
}
// Stroke of width w seen at distance d from its centre line, plus its canvas
// shadow (shadowBlur = 2*sigma, device px).
inline double StrokeCoverage(double d, double w) { return std::clamp(w / 2 - d + 0.5, 0.0, 1.0); }
inline double StrokeShadow(double d, double w, double sigma) { return BlurBox(d, -w / 2, w / 2, sigma); }

inline double Overlap(double a0, double a1, double b0, double b1) { return std::max(0.0, std::min(a1, b1) - std::max(a0, b0)); }

// ---------------------------------------------------------------------------
// Strip renderer. A strip maps one source line (row or column) onto a span of
// one output line, box-filtered (exact coverage at both fractional ends).
void HStrip(Image& out, const Source& src, int y, double x0, double x1, int sy, double alpha, uint32_t tint, double tint_a) {
  if (y < 0 || y >= out.h || x1 - x0 <= 1e-6 || alpha <= 0.0005) return;
  const int sw = src.image().w;
  const int i0 = std::max(0, static_cast<int>(std::floor(x0))), i1 = std::min(out.w, static_cast<int>(std::ceil(x1)));
  const double k = sw / (x1 - x0);
  uint32_t* row = out.Row(y);
  const double tb = (tint & 255), tg = ((tint >> 8) & 255), tr = ((tint >> 16) & 255);
  for (int i = i0; i < i1; ++i) {
    const double a = std::max<double>(i, x0), b = std::min<double>(i + 1, x1), cov = b - a;
    if (cov <= 0) continue;
    double c[4];
    src.SampleRow(sy, (a - x0) * k, (b - x0) * k, c);
    const double m = alpha * cov;
    double cb = c[0] * m, cg = c[1] * m, cr = c[2] * m, ca = c[3] * m;
    if (tint_a > 0) {
      const double t = std::clamp(tint_a, 0.0, 1.0), ka = ca / 255.0;
      cb = cb * (1 - t) + tb * t * ka;
      cg = cg * (1 - t) + tg * t * ka;
      cr = cr * (1 - t) + tr * t * ka;
    }
    Over(row[i], cb, cg, cr, ca);
  }
}
void VStrip(Image& out, const Source& src, int x, double y0, double y1, int sx, double alpha) {
  if (x < 0 || x >= out.w || y1 - y0 <= 1e-6 || alpha <= 0.0005) return;
  const int sh = src.image().h;
  const int i0 = std::max(0, static_cast<int>(std::floor(y0))), i1 = std::min(out.h, static_cast<int>(std::ceil(y1)));
  const double k = sh / (y1 - y0);
  for (int i = i0; i < i1; ++i) {
    const double a = std::max<double>(i, y0), b = std::min<double>(i + 1, y1), cov = b - a;
    if (cov <= 0) continue;
    double c[4];
    src.SampleCol(sx, (a - y0) * k, (b - y0) * k, c);
    const double m = alpha * cov;
    Over(out.Row(i)[x], c[0] * m, c[1] * m, c[2] * m, c[3] * m);
  }
}

// Canonical frame: every strip effect is written for "down" (rows, anchor
// above). The map turns it into the real orientation (OSR-PLAN §5.2):
// up = vertical flip, right = transpose, left = transpose + flip.
enum class Map { kIdentity, kFlipY, kTranspose, kTransposeFlip };

struct Canvas {
  Image& out;
  const Source& src;
  Map map;
  double W, H;  // real output size
  int Lines() const { return (map == Map::kIdentity || map == Map::kFlipY) ? out.h : out.w; }
  int SourceLines() const { return (map == Map::kIdentity || map == Map::kFlipY) ? src.image().h : src.image().w; }
  // canonical line l (y in [l,l+1]), canonical span [x0,x1], source line fraction v
  void Strip(int l, double x0, double x1, double v, double alpha, uint32_t tint = 0, double tint_a = 0) const {
    const int n = SourceLines();
    if (n <= 0) return;
    int s = std::clamp(static_cast<int>(std::floor(v * n)), 0, n - 1);
    switch (map) {
      case Map::kIdentity: HStrip(out, src, l, x0, x1, s, alpha, tint, tint_a); break;
      case Map::kFlipY: HStrip(out, src, out.h - 1 - l, x0, x1, n - 1 - s, alpha, tint, tint_a); break;
      case Map::kTranspose: VStrip(out, src, l, x0, x1, s, TintAlpha(alpha)); break;
      case Map::kTransposeFlip: VStrip(out, src, out.w - 1 - l, x0, x1, n - 1 - s, TintAlpha(alpha)); break;
    }
    if (tint_a > 0 && (map == Map::kTranspose || map == Map::kTransposeFlip)) TintLine(l, x0, x1, tint, tint_a);
  }
  static double TintAlpha(double a) { return a; }
  // Transposed fold shading: source-atop on the pixels just drawn.
  void TintLine(int l, double x0, double x1, uint32_t tint, double t) const {
    const int x = map == Map::kTranspose ? l : out.w - 1 - l;
    if (x < 0 || x >= out.w) return;
    const int i0 = std::max(0, static_cast<int>(std::floor(x0))), i1 = std::min(out.h, static_cast<int>(std::ceil(x1)));
    for (int i = i0; i < i1; ++i) {
      uint32_t& d = out.Row(i)[x];
      const Px p = Unpack(d);
      const double ka = p.a / 255.0, tt = std::clamp(t, 0.0, 1.0);
      d = Pack(p.b * (1 - tt) + (tint & 255) * tt * ka, p.g * (1 - tt) + ((tint >> 8) & 255) * tt * ka,
               p.r * (1 - tt) + ((tint >> 16) & 255) * tt * ka, p.a);
    }
  }
  // Blend a straight colour at canonical pixel (cx, l).
  void Dot(int l, int cx, uint32_t argb, double alpha) const {
    int x = 0, y = 0;
    switch (map) {
      case Map::kIdentity: x = cx; y = l; break;
      case Map::kFlipY: x = cx; y = out.h - 1 - l; break;
      case Map::kTranspose: x = l; y = cx; break;
      case Map::kTransposeFlip: x = out.w - 1 - l; y = cx; break;
    }
    if (x < 0 || y < 0 || x >= out.w || y >= out.h) return;
    OverStraight(out.Row(y)[x], argb, alpha);
  }
  int SpanLimit() const { return (map == Map::kIdentity || map == Map::kFlipY) ? out.w : out.h; }
};

Rect ToCanonical(const Rect& r, Map map, double W, double H) {
  switch (map) {
    case Map::kIdentity: return r;
    case Map::kFlipY: return Rect{r.x, H - r.bottom(), r.w, r.h};
    case Map::kTranspose: return Rect{r.y, r.x, r.h, r.w};
    case Map::kTransposeFlip: return Rect{r.y, W - r.right(), r.h, r.w};
  }
  return r;
}
Map MapFor(Dir d) {
  switch (d) {
    case Dir::kDown: return Map::kIdentity;
    case Dir::kUp: return Map::kFlipY;
    case Dir::kRight: return Map::kTranspose;
    case Dir::kLeft: return Map::kTransposeFlip;
  }
  return Map::kIdentity;
}

// Iterates the integer canonical lines covering [top,bot): f(line, centre, coverage).
template <typename F>
void ForLines(double top, double bot, int lines, F f) {
  if (bot - top <= 1e-6) return;
  const int l0 = std::max(0, static_cast<int>(std::floor(top))), l1 = std::min(lines, static_cast<int>(std::ceil(bot)));
  for (int l = l0; l < l1; ++l) {
    const double cov = Overlap(l, l + 1, top, bot);
    if (cov <= 0) continue;
    const double c = (std::max<double>(l, top) + std::min<double>(l + 1, bot)) / 2;  // centre of the covered part
    f(l, c, cov);
  }
}

// ---------------------------------------------------------------------------
// Popup effects (rooted-popups-motion-demo.html)

void Genie(const Canvas& cv, const Rect& R, const Rect& A, double u, double s) {
  const double q = 1 - u, a = EaseInOut(Clamp01(q / .42)), b = EaseInOut(Clamp01((q - .18) / .82));
  const double tx = A.cx(), ty = A.y + A.h * .55, tw = std::max(10 * s, A.w * .55), D = std::max(1.0, R.bottom() - ty);
  const double top = Lerp(R.y, ty, Clamp01(b * 1.35)), bot = Lerp(R.bottom(), ty, b);
  if (bot - top < .4 * s) return;
  const double alpha = Clamp01(u * 7);
  ForLines(top, bot, cv.Lines(), [&](int l, double y, double cov) {
    const double v = Clamp01((y - ty) / D), sm = .5 - .5 * std::cos(kPi * v);
    const double L = Lerp(R.x, Lerp(tx - tw / 2, R.x, sm), a), Rr = Lerp(R.right(), Lerp(tx + tw / 2, R.right(), sm), a);
    cv.Strip(l, L, Rr, (y - top) / (bot - top), alpha * cov);
  });
}

void Fold(const Canvas& cv, const Rect& R, const Rect& A, double u) {
  const double e = EaseOut(u), th = (1 - e) * kPi * .47, c = std::cos(th), sn = std::sin(th);
  constexpr int N = 4;
  const double ph = R.h / N;
  const double cx = Lerp(A.cx(), R.cx(), EaseSoft(u)), sx = Lerp(.5, 1, EaseSoft(u));
  const auto wk = [&](int k) { return R.w * sx * ((k % 2) ? 1 - .16 * sn : 1); };
  const double ga = Clamp01(u * 2.5), h = ph * c;
  // One pass over the folded height: each output line belongs to the panel
  // holding its centre (two half-covered strips on a seam would conflate).
  ForLines(R.y, R.y + N * h, cv.Lines(), [&](int l, double yc, double cov) {
    const int i = std::clamp(static_cast<int>(std::floor((yc - R.y) / std::max(1e-6, h))), 0, N - 1);
    const double y = R.y + i * h, f = Clamp01((yc - y) / std::max(1e-6, h)), w = Lerp(wk(i), wk(i + 1), f);
    const uint32_t tint = (i % 2) ? 0xFF000000u : 0xFFFFFFFFu;
    const double tint_a = ((i % 2) ? .45 * sn : .06 * sn) * ga;
    cv.Strip(l, cx - w / 2, cx + w / 2, (i + f) / N, ga * cov, tint, tint_a);
  });
}

void Lift(const Canvas& cv, const Rect& R, double u, double s) {
  const double e = EaseOut(u), ang = (1 - e) * .42, f = 900 * s, dy = (1 - e) * 40 * s, sc = Lerp(.92, 1, e);
  const double cx = R.cx(), H = R.h * std::cos(ang) * sc, bottom = R.cy() + H / 2 + dy;
  const double ga = Clamp01(u * 1.8);
  ForLines(bottom - H, bottom, cv.Lines(), [&](int l, double y, double cov) {
    const double t = y - (bottom - H), v = Clamp01(t / std::max(1e-6, H));
    const double z = (1 - v) * R.h * std::sin(ang), k = f / (f + z) * sc, w = R.w * k;
    cv.Strip(l, cx - w / 2, cx + w / 2, v, ga * cov);
  });
}

// Affine draw of the whole snapshot: dest = M * (src placed at R).
// M = [a c e; b d f] maps snapshot-space points (stage coords of the
// untransformed card) to output coords.
struct Affine {
  double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
  static Affine Translate(double x, double y) { return Affine{1, 0, 0, 1, x, y}; }
  static Affine Scale(double sx, double sy) { return Affine{sx, 0, 0, sy, 0, 0}; }
  static Affine Rotate(double t) { return Affine{std::cos(t), std::sin(t), -std::sin(t), std::cos(t), 0, 0}; }
  Affine operator*(const Affine& o) const {  // this ∘ o
    return Affine{a * o.a + c * o.b, b * o.a + d * o.b, a * o.c + c * o.d, b * o.c + d * o.d, a * o.e + c * o.f + e,
                  b * o.e + d * o.f + f};
  }
  bool Invert(Affine* out) const {
    const double det = a * d - b * c;
    if (std::fabs(det) < 1e-12) return false;
    *out = Affine{d / det, -b / det, -c / det, a / det, (c * f - d * e) / det, (b * e - a * f) / det};
    return true;
  }
  void Apply(double x, double y, double* ox, double* oy) const {
    *ox = a * x + c * y + e;
    *oy = b * x + d * y + f;
  }
};

// mask(x,y) in snapshot pixel space -> multiplier (field effect), may be null.
template <typename Mask>
void DrawAffine(Image& out, const Source& src, const Rect& R, const Affine& m, double alpha, Mask mask) {
  if (alpha <= 0.0005 || src.Empty()) return;
  Affine inv;
  if (!m.Invert(&inv)) return;
  const double kx = src.image().w / std::max(1e-6, R.w), ky = src.image().h / std::max(1e-6, R.h);
  double xs[4], ys[4];
  m.Apply(R.x, R.y, &xs[0], &ys[0]);
  m.Apply(R.right(), R.y, &xs[1], &ys[1]);
  m.Apply(R.x, R.bottom(), &xs[2], &ys[2]);
  m.Apply(R.right(), R.bottom(), &xs[3], &ys[3]);
  const int x0 = std::max(0, static_cast<int>(std::floor(*std::min_element(xs, xs + 4))) - 1);
  const int x1 = std::min(out.w, static_cast<int>(std::ceil(*std::max_element(xs, xs + 4))) + 1);
  const int y0 = std::max(0, static_cast<int>(std::floor(*std::min_element(ys, ys + 4))) - 1);
  const int y1 = std::min(out.h, static_cast<int>(std::ceil(*std::max_element(ys, ys + 4))) + 1);
  for (int y = y0; y < y1; ++y) {
    uint32_t* row = out.Row(y);
    for (int x = x0; x < x1; ++x) {
      double sx, sy;
      inv.Apply(x + 0.5, y + 0.5, &sx, &sy);
      sx = (sx - R.x) * kx;
      sy = (sy - R.y) * ky;
      if (sx < -1 || sy < -1 || sx > src.image().w + 1 || sy > src.image().h + 1) continue;
      double c[4];
      src.Bilinear(sx, sy, c);
      if (c[3] <= 0.01) continue;
      const double k = alpha * mask(sx, sy);
      if (k <= 0.0005) continue;
      Over(row[x], c[0] * k, c[1] * k, c[2] * k, c[3] * k);
    }
  }
}
struct NoMask {
  double operator()(double, double) const { return 1.0; }
};

// Signed distance to a rounded rect (negative inside).
double RoundRectSdf(double px, double py, const Rect& r, double radius) {
  radius = std::max(0.0, std::min({radius, r.w / 2, r.h / 2}));
  const double hx = r.w / 2 - radius, hy = r.h / 2 - radius;
  const double qx = std::fabs(px - r.cx()) - hx, qy = std::fabs(py - r.cy()) - hy;
  const double ox = std::max(qx, 0.0), oy = std::max(qy, 0.0);
  return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0) - radius;
}

// Distance from p to segment ab.
inline double SegDist(double px, double py, double ax, double ay, double bx, double by) {
  const double vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
  const double t = std::clamp((wx * vx + wy * vy) / std::max(1e-12, vx * vx + vy * vy), 0.0, 1.0);
  const double dx = wx - vx * t, dy = wy - vy * t;
  return std::sqrt(dx * dx + dy * dy);
}
// The demo's hex tile (s = 14 CSS px, 3s x round(s*sqrt3), three hexes).
double HexStrokeDistance(double x, double y) {
  constexpr double s = 14, w = s * 3, h = 24;  // Math.round(14*Math.sqrt(3)) = 24
  x = std::fmod(x, w);
  if (x < 0) x += w;
  y = std::fmod(y, h);
  if (y < 0) y += h;
  static const double centers[3][2] = {{s / 2, h / 2}, {s * 2, 0}, {s * 2, h}};
  double best = 1e9;
  for (const auto& c : centers) {
    for (int i = 0; i < 6; ++i) {
      const double a0 = kPi / 3 * i, a1 = kPi / 3 * (i + 1);
      best = std::min(best, SegDist(x, y, c[0] + s / 2 * std::cos(a0), c[1] + s / 2 * std::sin(a0), c[0] + s / 2 * std::cos(a1),
                                    c[1] + s / 2 * std::sin(a1)));
    }
  }
  return best;
}

void Field(Image& out, const Source& src, const Scene& sc, double u) {
  const Rect& R = sc.R;
  const Rect& I = sc.inner;
  const Rect& A = sc.A;
  const double s = sc.scale;
  const double e = EaseOut(u), ax = A.cx() - R.x, ay = A.cy() - R.y;
  double maxR = 0;
  for (const auto& p : {std::pair<double, double>{I.x, I.y}, {I.right(), I.y}, {I.x, I.bottom()}, {I.right(), I.bottom()}})
    maxR = std::max(maxR, std::hypot(p.first - R.x - ax, p.second - R.y - ay));
  maxR += 40 * s;
  const double fe = 46 * s, r = Lerp(4 * s, maxR, e);
  const double X = R.x + ax, Y = R.y + ay, scl = Lerp(.94, 1, e);
  const double kx = R.w / std::max(1, src.image().w), ky = R.h / std::max(1, src.image().h);
  // Radial mask in snapshot space: opaque to r-fe, linear to 0 at r.
  const double inner_r = r * Clamp01((r - fe) / std::max(1e-6, r));
  const auto mask = [&](double sx, double sy) {
    const double d = std::hypot(sx * kx - ax, sy * ky - ay);
    if (d <= inner_r || e >= 1) return 1.0;  // at rest the static card (shadow corners included)
    if (d >= r) return 0.0;
    return 1.0 - (d - inner_r) / std::max(1e-6, r - inner_r);
  };
  const Affine m = Affine::Translate(X, Y) * Affine::Scale(scl, scl) * Affine::Translate(-X, -Y);
  DrawAffine(out, src, R, m, Clamp01(u * 3), mask);
  const double ring = 1 - Clamp01((e - .5) / .5);
  if (ring <= 0) return;
  const Rect clip{I.x - 8 * s, I.y - 8 * s, I.w + 16 * s, I.h + 16 * s};
  const double clip_r = 20 * s, rr = std::max(1.0, r - fe * .5), r_in = std::max(0.0, rr - 38 * s);
  const double lw = 2 * s, sigma = 9.0, reach = lw / 2 + 3 * sigma + 1;
  const int x0 = std::max(0, static_cast<int>(std::floor(std::max(clip.x, X - rr - reach))));
  const int x1 = std::min(out.w, static_cast<int>(std::ceil(std::min(clip.right(), X + rr + reach))));
  const int y0 = std::max(0, static_cast<int>(std::floor(std::max(clip.y, Y - rr - reach))));
  const int y1 = std::min(out.h, static_cast<int>(std::ceil(std::min(clip.bottom(), Y + rr + reach))));
  const double hex_half = .6 * s;
  for (int y = y0; y < y1; ++y) {
    uint32_t* row = out.Row(y);
    for (int x = x0; x < x1; ++x) {
      const double px = x + .5, py = y + .5;
      const double d = std::hypot(px - X, py - Y);
      if (d > rr + reach) continue;
      if (d < r_in - 1 && d < rr - reach) continue;
      const double cclip = std::clamp(.5 - RoundRectSdf(px, py, clip, clip_r), 0.0, 1.0);
      if (cclip <= 0) continue;
      // hex pattern in the annulus [rr-38, rr] (evenodd), alpha .5*ring
      const double ann = std::clamp(rr - d + .5, 0.0, 1.0) * std::clamp(d - r_in + .5, 0.0, 1.0);
      if (ann > 0) {
        const double hd = HexStrokeDistance((sc.origin_x + px) / s, (sc.origin_y + py) / s) * s;
        const double hc = std::clamp(hex_half - hd + .5, 0.0, 1.0);
        if (hc > 0) OverStraight(row[x], sc.accent, hc * ann * .5 * ring * cclip);
      }
      // glowing circle: canvas shadow first, then the 2px stroke
      const double dd = std::fabs(d - rr);
      const double sh = StrokeShadow(dd, lw, sigma);
      if (sh > 0.002) OverStraight(row[x], sc.accent, sh * ring * cclip);
      const double st = StrokeCoverage(dd, lw);
      if (st > 0) OverStraight(row[x], sc.accent, st * ring * cclip);
    }
  }
}

Rect AnchorSideOffset(Dir d, double amount) {
  switch (d) {
    case Dir::kDown: return Rect{0, -amount, 0, 0};
    case Dir::kUp: return Rect{0, amount, 0, 0};
    case Dir::kRight: return Rect{-amount, 0, 0, 0};
    case Dir::kLeft: return Rect{amount, 0, 0, 0};
  }
  return Rect{};
}

// ---------------------------------------------------------------------------
// AI chat effects (rooted-ai-chat-motion-demo.html). Strip effects are written
// for the "right" geometry (rows, travel along +x); the bottom geometry uses
// the transposed canvas.

struct AiGeo { double b0, ext, dist; };


template <typename SpanF>
void AiStrips(const Canvas& cv, const Rect& R, SpanF span, double alpha) {
  ForLines(R.y, R.bottom(), cv.Lines(), [&](int l, double y, double cov) {
    const double v = Clamp01((y - R.y) / std::max(1e-6, R.h));
    double a0, a1;
    span(v, &a0, &a1);
    cv.Strip(l, a0, a1, v, alpha * cov);
  });
}

template <typename LeadF>
void Glow(const Canvas& cv, const Rect& R, LeadF lead, double alpha, double s, uint32_t accent) {
  if (alpha <= .01) return;
  const double lw = 2.2 * s, sigma = 9.0, reach = lw / 2 + 3 * sigma + 1;
  const int limit = cv.SpanLimit();
  ForLines(R.y, R.bottom(), cv.Lines(), [&](int l, double y, double) {
    const double v = Clamp01((y - R.y) / std::max(1e-6, R.h)), dv = 1.0 / std::max(8.0, R.h);
    const double x = lead(v);
    const double slope = (lead(std::min(1.0, v + dv)) - lead(std::max(0.0, v - dv))) / (2 * dv * std::max(1e-6, R.h));
    const double cs = 1.0 / std::sqrt(1 + slope * slope);
    const int i0 = std::max(0, static_cast<int>(std::floor(x - reach))), i1 = std::min(limit, static_cast<int>(std::ceil(x + reach)));
    for (int i = i0; i < i1; ++i) {
      const double d = std::fabs(i + .5 - x) * cs;
      const double sh = StrokeShadow(d, lw, sigma);
      if (sh > .002) cv.Dot(l, i, accent, sh * alpha);
      const double st = StrokeCoverage(d, lw);
      if (st > 0) cv.Dot(l, i, accent, st * alpha);
    }
  });
}

void RenderAi(Effect effect, const Source& src, const Scene& sc, double u, Image& out) {
  const double s = sc.scale;
  const bool right = sc.ai_right;
  // Rows for the dock panel, columns (transposed) for cards / overlays.
  const Map rows_map = right ? Map::kIdentity : Map::kTranspose;
  const auto geo = [&](const Rect& Rc, double stage_w) { return AiGeo{Rc.x, Rc.w, stage_w - Rc.x + 30 * s}; };
  switch (effect) {
    case Effect::kCurtain: {
      const Canvas cv{out, src, rows_map, static_cast<double>(out.w), static_cast<double>(out.h)};
      const Rect Rc = ToCanonical(sc.R, rows_map, out.w, out.h);
      const AiGeo g = geo(Rc, right ? sc.stage_w : sc.stage_h);
      const double o = (1 - EaseSoft(u)) * g.dist, env = std::sin(kPi * u), amp = (right ? 18 : 22) * s * env;
      const auto w = [&](double v) { return amp * std::sin(2 * kPi * v * 1.3 + u * 7); };
      const auto lead = [&](double v) { return g.b0 + o + w(v); };
      AiStrips(cv, Rc, [&](double v, double* a0, double* a1) { *a0 = lead(v); *a1 = g.b0 + g.ext + o + w(v) * .2; }, 1.0);
      Glow(cv, Rc, lead, env * .95, s, sc.accent);
      break;
    }
    case Effect::kJelly: {
      const Canvas cv{out, src, rows_map, static_cast<double>(out.w), static_cast<double>(out.h)};
      const Rect Rc = ToCanonical(sc.R, rows_map, out.w, out.h);
      const AiGeo g = geo(Rc, right ? sc.stage_w : sc.stage_h);
      const double o = (1 - EaseOut(u)) * g.dist, B = (right ? 80 : 90) * s * std::sin(kPi * 1.5 * u) * std::pow(1 - u, .6);
      AiStrips(cv, Rc, [&](double v, double* a0, double* a1) {
        *a0 = g.b0 + o + B * (1 - (2 * v - 1) * (2 * v - 1));
        *a1 = g.b0 + g.ext + o;
      }, 1.0);
      break;
    }
    case Effect::kSpring: {
      const Canvas cv{out, src, rows_map, static_cast<double>(out.w), static_cast<double>(out.h)};
      const Rect Rc = ToCanonical(sc.R, rows_map, out.w, out.h);
      const AiGeo g = geo(Rc, right ? sc.stage_w : sc.stage_h);
      const double sv = 1 - std::exp(-5.2 * u) * std::cos(9.4 * u), o = (1 - std::min(1.0, sv)) * g.dist;
      const double st = std::max(0.0, sv - 1) * g.ext * .32, sq = std::max(0.0, sv - 1) * .5;
      AiStrips(cv, Rc, [&](double v, double* a0, double* a1) {
        const double k = st * (1 - sq * (2 * v - 1) * (2 * v - 1));
        *a0 = g.b0 + o - k;
        *a1 = g.b0 + g.ext + o;
      }, 1.0);
      break;
    }
    case Effect::kDepth: {
      // Written in rows for the bottom geometry; the dock panel uses columns.
      const Map m = right ? Map::kTranspose : Map::kIdentity;
      const Canvas cv{out, src, m, static_cast<double>(out.w), static_cast<double>(out.h)};
      const Rect R = ToCanonical(sc.R, m, out.w, out.h);
      const double e = EaseOut(u), scl = Lerp(.84, 1, e), tilt = (1 - e) * .16;
      const double H = R.h * scl, y0 = R.bottom() - H + (1 - e) * 40 * s, ga = Clamp01(u * 1.6);
      ForLines(y0, y0 + H, cv.Lines(), [&](int l, double y, double cov) {
        const double v = Clamp01((y - y0) / std::max(1e-6, H)), w = R.w * scl * (1 - tilt * (1 - v));
        cv.Strip(l, R.cx() - w / 2, R.cx() + w / 2, v, ga * cov);
      });
      break;
    }
    case Effect::kDrift: {
      const Rect& R = sc.R;
      const double e = EaseSoft(u), dx = (right ? 110 : 50) * s, dy = (right ? -50 : 110) * s;
      const double px = R.right(), py = right ? R.y : R.bottom();
      const double k = Lerp(.94, 1, e);
      const Affine m = Affine::Translate((1 - e) * dx, (1 - e) * dy) * Affine::Translate(px, py) *
                       Affine::Rotate((1 - e) * (right ? .08 : -.05)) * Affine::Scale(k, k) * Affine::Translate(-px, -py);
      DrawAffine(out, src, R, m, Clamp01(u * 1.4), NoMask{});
      break;
    }
    case Effect::kSlide: {
      const Rect& R = sc.R;
      const double dist = right ? (sc.stage_w - R.x + 30 * s) : (sc.stage_h - R.y + 30 * s);
      const double o = (1 - EaseSoft(u)) * dist, sp = std::sin(kPi * u);
      const auto at = [&](double off, double a) {
        DrawAffine(out, src, R, right ? Affine::Translate(off, 0) : Affine::Translate(0, off), a, NoMask{});
      };
      for (int k = 3; k >= 1; --k) at(o + k * 16 * s * sp, .12 * sp);
      at(o, 1);
      break;
    }
    case Effect::kFade: {
      const Rect& R = sc.R;
      const Canvas cv{out, src, Map::kIdentity, static_cast<double>(out.w), static_cast<double>(out.h)};
      const double dy = (1 - EaseSoft(u)) * 16 * s;
      ForLines(R.y + dy, R.bottom() + dy, cv.Lines(), [&](int l, double y, double cov) {
        const double v = Clamp01((y - dy - R.y) / std::max(1e-6, R.h));
        const double a = EaseFade(Clamp01(u * 1.6 - v * .6));
        if (a > 0) cv.Strip(l, R.x, R.right(), v, a * cov);
      });
      break;
    }
    case Effect::kGenie: {
      const Map m = MapFor(sc.dir);
      const Canvas cv{out, src, m, static_cast<double>(out.w), static_cast<double>(out.h)};
      Genie(cv, ToCanonical(sc.R, m, out.w, out.h), ToCanonical(sc.A, m, out.w, out.h), u, s);
      break;
    }
    default: break;
  }
}

void RenderPopup(Effect effect, const Source& src, const Scene& sc, double u, Image& out) {
  const double s = sc.scale;
  switch (effect) {
    case Effect::kGenie:
    case Effect::kFold: {
      const Map m = MapFor(sc.dir);
      const Canvas cv{out, src, m, static_cast<double>(out.w), static_cast<double>(out.h)};
      const Rect R = ToCanonical(sc.R, m, out.w, out.h), A = ToCanonical(sc.A, m, out.w, out.h);
      if (effect == Effect::kGenie) Genie(cv, R, A, u, s);
      else Fold(cv, R, A, u);
      break;
    }
    case Effect::kField: Field(out, src, sc, u); break;
    case Effect::kLift: {
      FillScrim(out, sc.scrim * EaseFade(u));
      const Canvas cv{out, src, Map::kIdentity, static_cast<double>(out.w), static_cast<double>(out.h)};
      Lift(cv, sc.R, u, s);
      break;
    }
    case Effect::kFade: {
      // OSR-PLAN §4.3: opacity + a light 0.98 -> 1 scale about the card centre.
      const double e = EaseFade(u), k = Lerp(.98, 1, e), X = sc.inner.cx(), Y = sc.inner.cy();
      DrawAffine(out, src, sc.R, Affine::Translate(X, Y) * Affine::Scale(k, k) * Affine::Translate(-X, -Y), e, NoMask{});
      break;
    }
    case Effect::kSlide: {
      // OSR-PLAN §4.3: 14 px out of the anchor side + opacity.
      const Rect off = AnchorSideOffset(sc.dir, (1 - EaseOut(u)) * 14 * s);
      DrawAffine(out, src, sc.R, Affine::Translate(off.x, off.y), EaseFade(u), NoMask{});
      break;
    }
    default: break;
  }
}

}  // namespace

// ---------------------------------------------------------------------------

void Image::Resize(int width, int height) {
  w = std::max(0, width);
  h = std::max(0, height);
  px.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
}
void Image::Clear() { std::fill(px.begin(), px.end(), 0u); }

double Clamp01(double v) { return v < 0 ? 0 : (v > 1 ? 1 : (std::isnan(v) ? 0 : v)); }
double Lerp(double a, double b, double t) { return a + (b - a) * t; }

double CubicBezier(double x1, double y1, double x2, double y2, double t) {
  if (!(t > 0)) return 0;
  if (t >= 1) return 1;
  const auto bx = [&](double u) { return ((1 - 3 * x2 + 3 * x1) * u + (3 * x2 - 6 * x1)) * u * u + 3 * x1 * u; };
  const auto by = [&](double u) { return ((1 - 3 * y2 + 3 * y1) * u + (3 * y2 - 6 * y1)) * u * u + 3 * y1 * u; };
  const auto dx = [&](double u) { return 3 * (1 - 3 * x2 + 3 * x1) * u * u + 2 * (3 * x2 - 6 * x1) * u + 3 * x1; };
  double u = t;
  for (int i = 0; i < 8; ++i) {
    const double e = bx(u) - t, d = dx(u);
    if (std::fabs(e) < 1e-6) return by(u);
    if (std::fabs(d) < 1e-6) break;
    u -= e / d;
  }
  double lo = 0, hi = 1;
  u = t;
  for (int i = 0; i < 40; ++i) {
    const double x = bx(u);
    if (std::fabs(x - t) < 1e-6) break;
    if (x < t) lo = u;
    else hi = u;
    u = (lo + hi) / 2;
  }
  return by(u);
}
double EaseSoft(double t) { return CubicBezier(.2, .8, .2, 1, t); }
double EaseOut(double t) { return CubicBezier(.16, 1, .3, 1, t); }
double EaseInOut(double t) { return CubicBezier(.65, 0, .35, 1, t); }
double EaseFade(double t) { return CubicBezier(.4, 0, .2, 1, t); }
double EasePop(double t) { return CubicBezier(.34, 1.45, .64, 1, t); }

Timing PopupTiming(Effect e) {
  switch (e) {
    case Effect::kGenie: return {520, 430};
    case Effect::kFold: return {560, 420};
    case Effect::kField: return {540, 420};
    case Effect::kFade: return {440, 320};
    case Effect::kSlide: return {420, 320};
    case Effect::kLift: return {420, 300};
    default: return {0, 0};
  }
}
Timing AiTiming(Effect e) {
  switch (e) {
    case Effect::kCurtain: return {560, 420};
    case Effect::kGenie: return {580, 460};
    case Effect::kSlide: return {420, 320};
    case Effect::kSpring: return {760, 520};
    case Effect::kJelly: return {700, 460};
    case Effect::kDepth: return {480, 340};
    case Effect::kDrift: return {540, 380};
    case Effect::kFade: return {440, 320};
    default: return {0, 0};
  }
}
const char* EffectId(Effect e) {
  switch (e) {
    case Effect::kNone: return "none";
    case Effect::kGenie: return "genie";
    case Effect::kFold: return "fold";
    case Effect::kField: return "field";
    case Effect::kFade: return "fade";
    case Effect::kSlide: return "slide";
    case Effect::kLift: return "lift";
    case Effect::kCurtain: return "curtain";
    case Effect::kSpring: return "spring";
    case Effect::kJelly: return "jelly";
    case Effect::kDepth: return "depth";
    case Effect::kDrift: return "drift";
  }
  return "none";
}

std::string MigrateMotionSetting(const std::string& v) {
  if (v == "fade" || v == "slide" || v == "none" || v == "genie") return v;
  return "genie";  // macos softScale spring elastic drift custom, empty, unknown
}
bool ParsePopupMode(const std::string& m, Effect* out) {
  Effect e;
  if (m == "genie" || m == "macos") e = Effect::kGenie;
  else if (m == "fold") e = Effect::kFold;
  else if (m == "field") e = Effect::kField;
  else if (m == "fade" || m == "custom") e = Effect::kFade;
  else if (m == "slide") e = Effect::kSlide;
  else if (m == "lift") e = Effect::kLift;
  else if (m == "none") e = Effect::kNone;
  else if (m == "softScale" || m == "spring" || m == "elastic" || m == "drift") e = Effect::kGenie;
  else return false;
  if (out) *out = e;
  return true;
}
bool ParseAiMode(const std::string& m, Effect* out) {
  Effect e;
  if (m == "curtain") e = Effect::kCurtain;
  else if (m == "genie" || m == "macos") e = Effect::kGenie;
  else if (m == "slide") e = Effect::kSlide;
  else if (m == "spring") e = Effect::kSpring;
  else if (m == "jelly" || m == "elastic") e = Effect::kJelly;
  else if (m == "depth" || m == "softScale") e = Effect::kDepth;
  else if (m == "drift") e = Effect::kDrift;
  else if (m == "fade" || m == "custom") e = Effect::kFade;
  else if (m == "none") e = Effect::kNone;
  else return false;
  if (out) *out = e;
  return true;
}
Effect AiAutoEffect(const std::string& style) {
  if (style == "paper") return Effect::kJelly;
  if (style == "graphite" || style == "studio") return Effect::kDepth;
  if (style == "editorial") return Effect::kFade;
  if (style == "cosmos") return Effect::kGenie;
  return Effect::kCurtain;  // base neon glass, unknown
}

Dir DirectionFor(const Rect& card, const Rect& a) {
  // The side of the anchor the card is attached to (OSR-PLAN §5.1).
  const double below = card.y - a.bottom(), above = a.y - card.bottom();
  const double right = card.x - a.right(), left = a.x - card.right();
  const double best = std::max({below, above, right, left});
  if (best == below) return Dir::kDown;
  if (best == above) return Dir::kUp;
  if (best == right) return Dir::kRight;
  return Dir::kLeft;
}

void Source::Set(const Image& image) {
  image_ = image;
  BuildRows();
}
void Source::Set(Image&& image) {
  image_ = std::move(image);
  BuildRows();
}
void Source::BuildRows() {
  cols_.clear();
  const int w = image_.w, h = image_.h;
  rows_.assign(static_cast<size_t>(w + 1) * 4 * static_cast<size_t>(std::max(0, h)), 0u);
  for (int y = 0; y < h; ++y) {
    uint32_t* p = rows_.data() + static_cast<size_t>(y) * (w + 1) * 4;
    const uint32_t* s = image_.Row(y);
    for (int x = 0; x < w; ++x) {
      const uint32_t v = s[x];
      p[(x + 1) * 4 + 0] = p[x * 4 + 0] + (v & 255);
      p[(x + 1) * 4 + 1] = p[x * 4 + 1] + ((v >> 8) & 255);
      p[(x + 1) * 4 + 2] = p[x * 4 + 2] + ((v >> 16) & 255);
      p[(x + 1) * 4 + 3] = p[x * 4 + 3] + (v >> 24);
    }
  }
}
void Source::EnsureCols() const {
  if (!cols_.empty() || image_.Empty()) return;
  const int w = image_.w, h = image_.h;
  cols_.assign(static_cast<size_t>(h + 1) * 4 * static_cast<size_t>(w), 0u);
  for (int x = 0; x < w; ++x) {
    uint32_t* p = cols_.data() + static_cast<size_t>(x) * (h + 1) * 4;
    for (int y = 0; y < h; ++y) {
      const uint32_t v = image_.Row(y)[x];
      p[(y + 1) * 4 + 0] = p[y * 4 + 0] + (v & 255);
      p[(y + 1) * 4 + 1] = p[y * 4 + 1] + ((v >> 8) & 255);
      p[(y + 1) * 4 + 2] = p[y * 4 + 2] + ((v >> 16) & 255);
      p[(y + 1) * 4 + 3] = p[y * 4 + 3] + (v >> 24);
    }
  }
}
namespace {
// Shared box/linear sampler over one prefix line of n pixels.
inline void SampleLine(const uint32_t* pre, int n, double a, double b, double out[4]) {
  a = std::clamp(a, 0.0, static_cast<double>(n));
  b = std::clamp(b, 0.0, static_cast<double>(n));
  if (n <= 0) {
    out[0] = out[1] = out[2] = out[3] = 0;
    return;
  }
  if (b - a < 1.0) {
    // Magnifying (or a sliver): linear interpolation at the interval centre.
    const double t = (a + b) / 2 - .5;
    int i0 = static_cast<int>(std::floor(t));
    const double f = t - i0;
    const int j0 = std::clamp(i0, 0, n - 1), j1 = std::clamp(i0 + 1, 0, n - 1);
    for (int c = 0; c < 4; ++c) {
      const double p0 = static_cast<double>(pre[(j0 + 1) * 4 + c] - pre[j0 * 4 + c]);
      const double p1 = static_cast<double>(pre[(j1 + 1) * 4 + c] - pre[j1 * 4 + c]);
      out[c] = p0 + (p1 - p0) * f;
    }
    return;
  }
  const auto F = [&](double t, int c) {
    const int i = std::min(n, static_cast<int>(std::floor(t)));
    double v = pre[i * 4 + c];
    if (i < n) v += (t - i) * static_cast<double>(pre[(i + 1) * 4 + c] - pre[i * 4 + c]);
    return v;
  };
  const double inv = 1.0 / (b - a);
  for (int c = 0; c < 4; ++c) out[c] = (F(b, c) - F(a, c)) * inv;
}
}  // namespace
void Source::SampleRow(int y, double a, double b, double out[4]) const {
  if (image_.Empty()) {
    out[0] = out[1] = out[2] = out[3] = 0;
    return;
  }
  y = std::clamp(y, 0, image_.h - 1);
  SampleLine(rows_.data() + static_cast<size_t>(y) * (image_.w + 1) * 4, image_.w, a, b, out);
}
void Source::SampleCol(int x, double a, double b, double out[4]) const {
  if (image_.Empty()) {
    out[0] = out[1] = out[2] = out[3] = 0;
    return;
  }
  EnsureCols();
  x = std::clamp(x, 0, image_.w - 1);
  SampleLine(cols_.data() + static_cast<size_t>(x) * (image_.h + 1) * 4, image_.h, a, b, out);
}
void Source::Bilinear(double x, double y, double out[4]) const {
  out[0] = out[1] = out[2] = out[3] = 0;
  if (image_.Empty()) return;
  const double fx = x - .5, fy = y - .5;
  const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
  const double ax = fx - x0, ay = fy - y0;
  const double wts[4] = {(1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay};
  const int xs[4] = {x0, x0 + 1, x0, x0 + 1}, ys[4] = {y0, y0, y0 + 1, y0 + 1};
  for (int k = 0; k < 4; ++k) {
    if (xs[k] < 0 || ys[k] < 0 || xs[k] >= image_.w || ys[k] >= image_.h || wts[k] <= 0) continue;  // transparent outside
    const uint32_t v = image_.Row(ys[k])[xs[k]];
    out[0] += (v & 255) * wts[k];
    out[1] += ((v >> 8) & 255) * wts[k];
    out[2] += ((v >> 16) & 255) * wts[k];
    out[3] += (v >> 24) * wts[k];
  }
}

void Render(Effect effect, bool ai, const Source& snap, const Scene& scene, double u, Image& out) {
  out.Clear();
  if (snap.Empty() || out.Empty()) return;
  u = Clamp01(u);
  if (u <= 0) {
    // Fully closed: nothing but (for lift) no scrim either.
    return;
  }
  if (ai) RenderAi(effect, snap, scene, u, out);
  else RenderPopup(effect, snap, scene, u, out);
}

double RoundRectCoverage(double px, double py, const Rect& r, double radius) {
  return std::clamp(.5 - RoundRectSdf(px + .5, py + .5, r, radius), 0.0, 1.0);
}

namespace {
struct Shadow { double dy, blur, alpha; };
// Box-shadow / drop-shadow of a rect (rounded corners ignored: sigma >> radius
// for the large layer; the small layer sits under the card body).
void ShadowAlphaRows(const Rect& card, const Shadow* layers, int n, double scale, int w, int h, std::vector<double>& alpha) {
  alpha.assign(static_cast<size_t>(w) * h, 0.0);
  for (int k = 0; k < n; ++k) {
    const double sigma = layers[k].blur * scale / 2, dy = layers[k].dy * scale;
    std::vector<double> gx(w), gy(h);
    for (int x = 0; x < w; ++x) gx[x] = BlurBox(x + .5, card.x, card.right(), sigma);
    for (int y = 0; y < h; ++y) gy[y] = BlurBox(y + .5, card.y + dy, card.bottom() + dy, sigma);
    for (int y = 0; y < h; ++y) {
      if (gy[y] < 1e-4) continue;
      double* row = alpha.data() + static_cast<size_t>(y) * w;
      for (int x = 0; x < w; ++x) {
        const double a = layers[k].alpha * gx[x] * gy[y];
        row[x] = row[x] + a * (1 - row[x]);
      }
    }
  }
}
constexpr Shadow kCardShadow[2] = {{16, 36, .34}, {2, 6, .18}};
constexpr Shadow kOmniShadow[2] = {{12, 28, .45}, {2, 6, .35}};

void ComposeInto(const uint32_t* frame, int w, int h, int stride, double scale, int radius, int ox, int oy, Image& out,
                 bool shadow) {
  const Rect card{static_cast<double>(ox), static_cast<double>(oy), static_cast<double>(w), static_cast<double>(h)};
  if (shadow) {
    std::vector<double> sa;
    ShadowAlphaRows(card, kCardShadow, 2, scale, out.w, out.h, sa);
    for (int y = 0; y < out.h; ++y) {
      uint32_t* row = out.Row(y);
      const double* s = sa.data() + static_cast<size_t>(y) * out.w;
      for (int x = 0; x < out.w; ++x)
        if (s[x] > 0.0005) Over(row[x], 0, 0, 0, s[x] * 255);
    }
  }
  const double r = radius;
  for (int y = 0; y < h; ++y) {
    const int oyy = oy + y;
    if (oyy < 0 || oyy >= out.h) continue;
    uint32_t* row = out.Row(oyy);
    const uint32_t* src = frame + static_cast<size_t>(y) * stride;
    const bool corner_row = y < radius + 1 || y >= h - radius - 1;
    for (int x = 0; x < w; ++x) {
      const int oxx = ox + x;
      if (oxx < 0 || oxx >= out.w) continue;
      double cov = 1.0;
      if (corner_row && (x < radius + 1 || x >= w - radius - 1)) cov = RoundRectCoverage(oxx, oyy, card, r);
      if (cov <= 0) continue;
      const Px p = Unpack(src[x]);
      if (cov >= 1 && p.a >= 255) {
        row[oxx] = src[x] | 0xFF000000u;
        continue;
      }
      Over(row[oxx], p.b * cov, p.g * cov, p.r * cov, p.a * cov);
    }
  }
}
}  // namespace

void ComposeCard(const uint32_t* frame, int w, int h, int stride_px, double scale, int radius_px, int pad_px, Image& out) {
  out.Resize(w + 2 * pad_px, h + 2 * pad_px);
  if (!frame || w <= 0 || h <= 0) return;
  ComposeInto(frame, w, h, stride_px, scale, radius_px, pad_px, pad_px, out, true);
}
void ComposeCardAt(const uint32_t* frame, int w, int h, int stride_px, double scale, int radius_px, int x, int y, Image& out) {
  if (!frame || w <= 0 || h <= 0 || out.Empty()) return;
  ComposeInto(frame, w, h, stride_px, scale, radius_px, x, y, out, true);
}
void FillScrim(Image& out, double alpha) {
  const uint32_t a = static_cast<uint32_t>(std::clamp(alpha, 0.0, 1.0) * 255 + .5);
  if (!a) return;
  for (auto& p : out.px) {
    if ((p >> 24) == 0) p = a << 24;
    else Over(p, 0, 0, 0, a);
  }
}
void BlendOver(const Image& src, int x0, int y0, Image& dst) {
  for (int y = 0; y < src.h; ++y) {
    const int dy = y0 + y;
    if (dy < 0 || dy >= dst.h) continue;
    const uint32_t* s = src.Row(y);
    uint32_t* d = dst.Row(dy);
    for (int x = 0; x < src.w; ++x) {
      const int dx = x0 + x;
      if (dx < 0 || dx >= dst.w || !(s[x] >> 24)) continue;
      const Px p = Unpack(s[x]);
      Over(d[dx], p.b, p.g, p.r, p.a);
    }
  }
}

bool LooksBlank(const Image& im) {
  if (im.Empty()) return true;
  const int step_x = std::max(1, im.w / 64), step_y = std::max(1, im.h / 64);
  for (int y = step_y / 2; y < im.h; y += step_y) {
    const uint32_t* row = im.Row(y);
    for (int x = step_x / 2; x < im.w; x += step_x) {
      const uint32_t p = row[x];
      if ((p >> 24) > 8 && ((p & 255) > 2 || ((p >> 8) & 255) > 2 || ((p >> 16) & 255) > 2)) return false;
    }
  }
  return true;
}

// ---------------------------------------------------------------------------
// CRT: @keyframes crtoff {0% none; 40% scale(1,.012) brightness(2.2)
// saturate(.5); 66% scale(.16,.008) brightness(3.5); 100% scale(0,.004)
// brightness(5) opacity 0}, each segment eased with cubic-bezier(.6,0,.4,1);
// ::after white flash, linear: 0 -> .75 @35% -> 1.
CrtState CrtAt(double t) {
  t = Clamp01(t);
  struct K { double at, sx, sy, br, sat, op; };
  static const K k[4] = {{0, 1, 1, 1, 1, 1}, {.40, 1, .012, 2.2, .5, 1}, {.66, .16, .008, 3.5, 1, 1}, {1, 0, .004, 5, 1, 0}};
  int i = 0;
  while (i < 2 && t > k[i + 1].at) ++i;
  const double local = Clamp01((t - k[i].at) / (k[i + 1].at - k[i].at));
  const double e = CubicBezier(.6, 0, .4, 1, local);
  CrtState s;
  s.sx = Lerp(k[i].sx, k[i + 1].sx, e);
  s.sy = Lerp(k[i].sy, k[i + 1].sy, e);
  s.brightness = Lerp(k[i].br, k[i + 1].br, e);
  s.saturate = Lerp(k[i].sat, k[i + 1].sat, e);
  s.opacity = Lerp(k[i].op, k[i + 1].op, e);
  s.flash = t <= .35 ? .75 * (t / .35) : .75 + .25 * ((t - .35) / .65);
  return s;
}

void RenderCrt(const Image& src, double t, Image& out) {
  if (out.w != src.w || out.h != src.h) out.Resize(src.w, src.h);
  out.Clear();
  if (src.Empty()) return;
  const CrtState st = CrtAt(t);
  if (st.opacity <= 0.001 || st.sx <= 1e-6 || st.sy <= 1e-6) return;
  const double W = src.w, H = src.h, cx = W / 2, cy = H / 2;
  const double dw = W * st.sx, dh = H * st.sy, rx0 = cx - dw / 2, rx1 = cx + dw / 2, ry0 = cy - dh / 2, ry1 = cy + dh / 2;
  std::vector<double> line(static_cast<size_t>(src.w) * 4), pre(static_cast<size_t>(src.w + 1) * 4);
  const double s = st.saturate, br = st.brightness, fl = st.flash;
  const int y0 = std::max(0, static_cast<int>(std::floor(ry0))), y1 = std::min(out.h, static_cast<int>(std::ceil(ry1)));
  const int x0 = std::max(0, static_cast<int>(std::floor(rx0))), x1 = std::min(out.w, static_cast<int>(std::ceil(rx1)));
  for (int y = y0; y < y1; ++y) {
    const double a = std::max<double>(y, ry0), b = std::min<double>(y + 1, ry1), covy = b - a;
    if (covy <= 0) continue;
    // Area average of the source rows mapped onto this output row.
    double s0 = (a - ry0) / st.sy, s1 = (b - ry0) / st.sy;
    s0 = std::clamp(s0, 0.0, H);
    s1 = std::clamp(s1, 0.0, H);
    std::fill(line.begin(), line.end(), 0.0);
    double total = 0;
    if (s1 - s0 < 1) {
      const int r = std::clamp(static_cast<int>(std::floor((s0 + s1) / 2)), 0, src.h - 1);
      const uint32_t* p = src.Row(r);
      for (int x = 0; x < src.w; ++x) {
        line[x * 4 + 0] = p[x] & 255;
        line[x * 4 + 1] = (p[x] >> 8) & 255;
        line[x * 4 + 2] = (p[x] >> 16) & 255;
        line[x * 4 + 3] = p[x] >> 24;
      }
      total = 1;
    } else {
      for (int r = static_cast<int>(std::floor(s0)); r < std::min(src.h, static_cast<int>(std::ceil(s1))); ++r) {
        const double wgt = Overlap(r, r + 1, s0, s1);
        if (wgt <= 0) continue;
        total += wgt;
        const uint32_t* p = src.Row(r);
        for (int x = 0; x < src.w; ++x) {
          line[x * 4 + 0] += (p[x] & 255) * wgt;
          line[x * 4 + 1] += ((p[x] >> 8) & 255) * wgt;
          line[x * 4 + 2] += ((p[x] >> 16) & 255) * wgt;
          line[x * 4 + 3] += (p[x] >> 24) * wgt;
        }
      }
    }
    if (total <= 0) continue;
    for (int c = 0; c < 4; ++c) pre[c] = 0;
    for (int x = 0; x < src.w; ++x)
      for (int c = 0; c < 4; ++c) pre[(x + 1) * 4 + c] = pre[x * 4 + c] + line[x * 4 + c] / total;
    uint32_t* row = out.Row(y);
    for (int x = x0; x < x1; ++x) {
      const double xa = std::max<double>(x, rx0), xb = std::min<double>(x + 1, rx1), covx = xb - xa;
      if (covx <= 0) continue;
      double t0 = std::clamp((xa - rx0) / st.sx, 0.0, W), t1 = std::clamp((xb - rx0) / st.sx, 0.0, W);
      double c[4];
      if (t1 - t0 < 1) {
        const int i = std::clamp(static_cast<int>(std::floor((t0 + t1) / 2)), 0, src.w - 1);
        for (int k = 0; k < 4; ++k) c[k] = pre[(i + 1) * 4 + k] - pre[i * 4 + k];
      } else {
        const auto F = [&](double tt, int k) {
          const int i = std::min(src.w, static_cast<int>(std::floor(tt)));
          double v = pre[i * 4 + k];
          if (i < src.w) v += (tt - i) * (pre[(i + 1) * 4 + k] - pre[i * 4 + k]);
          return v;
        };
        for (int k = 0; k < 4; ++k) c[k] = (F(t1, k) - F(t0, k)) / (t1 - t0);
      }
      // white ::after flash (inside the filtered element), then the filters
      double al = c[3] / 255.0;
      double R = c[2] / 255.0, G = c[1] / 255.0, B = c[0] / 255.0;  // premultiplied
      R = R * (1 - fl) + fl;
      G = G * (1 - fl) + fl;
      B = B * (1 - fl) + fl;
      al = al * (1 - fl) + fl;
      R = std::min(al, R * br);
      G = std::min(al, G * br);
      B = std::min(al, B * br);
      const double r2 = (0.213 + 0.787 * s) * R + (0.715 - 0.715 * s) * G + (0.072 - 0.072 * s) * B;
      const double g2 = (0.213 - 0.213 * s) * R + (0.715 + 0.285 * s) * G + (0.072 - 0.072 * s) * B;
      const double b2 = (0.213 - 0.213 * s) * R + (0.715 - 0.715 * s) * G + (0.072 + 0.928 * s) * B;
      const double k = st.opacity * covx * covy * 255;
      row[x] = Pack(std::clamp(b2, 0.0, al) * k, std::clamp(g2, 0.0, al) * k, std::clamp(r2, 0.0, al) * k, al * k);
    }
  }
}

double OmniboxOpenEase(double t) { return CubicBezier(.2, .8, .2, 1, t); }
double OmniboxCloseEase(double t) { return CubicBezier(.4, 0, .9, .6, t); }

void ComposeOmnibox(const uint32_t* frame, int w, int h, int stride, double scale, double visible, double full, bool up, int pad,
                    uint32_t surface_argb, Image& out) {
  if (out.w != w + 2 * pad || out.h != h + 2 * pad) out.Resize(w + 2 * pad, h + 2 * pad);
  else out.Clear();
  if (!frame || w <= 0 || h <= 0) return;
  visible = std::clamp(visible, 0.0, static_cast<double>(h));
  if (visible <= 0.5) return;
  full = std::max(1.0, std::min(full, static_cast<double>(h)));
  const double p = std::min(1.0, visible / full), opacity = std::min(1.0, p * 1.7);
  const double ty = (1 - p) * (up ? 6 : -6) * scale, radius = 8 * scale;
  const Rect clip{static_cast<double>(pad), pad + (up ? h - visible : 0.0), static_cast<double>(w), visible};
  // .pop.s2 filter: drop-shadow(0 12px 28px .45) drop-shadow(0 2px 6px .35)
  std::vector<double> sa;
  ShadowAlphaRows(clip, kOmniShadow, 2, scale, out.w, out.h, sa);
  for (int y = 0; y < out.h; ++y) {
    uint32_t* row = out.Row(y);
    const double* s = sa.data() + static_cast<size_t>(y) * out.w;
    for (int x = 0; x < out.w; ++x)
      if (s[x] > 0.0005) Over(row[x], 0, 0, 0, s[x] * 255);
  }
  // rim colour: the card's top border (row 0 of the card, middle)
  const int card_top = up ? static_cast<int>(std::lround(h - full)) : 0;
  const uint32_t rim_px = frame[static_cast<size_t>(std::clamp(card_top, 0, h - 1)) * stride + w / 2];
  const Px rp = Unpack(rim_px);
  uint32_t rim = 0;
  if (rp.a > 0) {
    const double k = 255.0 / rp.a;
    rim = 0xFF000000u | (static_cast<uint32_t>(std::min(255.0, rp.r * k)) << 16) | (static_cast<uint32_t>(std::min(255.0, rp.g * k)) << 8) |
          static_cast<uint32_t>(std::min(255.0, rp.b * k));
  }
  const int y0 = std::max(0, static_cast<int>(std::floor(clip.y))), y1 = std::min(out.h, static_cast<int>(std::ceil(clip.bottom())));
  const double shift = ty;
  for (int y = y0; y < y1; ++y) {
    uint32_t* row = out.Row(y);
    // source row of the view for this output row (card translated by ty)
    const double sy = (y + .5 - pad) - shift;
    const int sy0 = static_cast<int>(std::floor(sy - .5));
    const double fy = (sy - .5) - sy0;
    for (int x = pad; x < pad + w; ++x) {
      const double cov = std::clamp(.5 - RoundRectSdf(x + .5, y + .5, clip, radius), 0.0, 1.0);
      if (cov <= 0) continue;
      // .clip background (surface)
      uint32_t d = 0;
      OverStraight(d, surface_argb | 0xFF000000u, 1.0);
      // card (vertically interpolated: sub-pixel translate)
      double c[4] = {0, 0, 0, 0};
      for (int k = 0; k < 2; ++k) {
        const int r = sy0 + k;
        const double wgt = k ? fy : 1 - fy;
        if (r < 0 || r >= h || wgt <= 0) continue;
        const uint32_t v = frame[static_cast<size_t>(r) * stride + (x - pad)];
        c[0] += (v & 255) * wgt;
        c[1] += ((v >> 8) & 255) * wgt;
        c[2] += ((v >> 16) & 255) * wgt;
        c[3] += (v >> 24) * wgt;
      }
      Over(d, c[0] * opacity, c[1] * opacity, c[2] * opacity, c[3] * opacity);
      // rim: 1px border following the visible clip
      if (rim) {
        const double sd = RoundRectSdf(x + .5, y + .5, clip, radius);
        const double rc = std::clamp(1.0 - std::fabs(sd + .5), 0.0, 1.0);
        if (rc > 0) OverStraight(d, rim, rc);
      }
      const Px q = Unpack(d);
      Over(row[x], q.b * cov, q.g * cov, q.r * cov, q.a * cov);
    }
  }
}

}  // namespace osr
}  // namespace rooted
