// 8.9.10.13: offline contract of the native OSR motion engine (osr_motion.cc).
#include "osr_motion.h"
#include "osr_shader.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace rooted::osr;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

static Image Card(int w, int h) {
  Image f; f.Resize(w, h);
  for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
    unsigned r = 30 + (x * 200) / w, g = 40 + (y * 180) / h, b = (x / 7 + y / 5) % 2 ? 90 : 60;
    if (y % 23 == 0) r = g = b = 230;
    f.Row(y)[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
  }
  return f;
}
static int MaxDiff(const Image& a, const Image& b) {
  CHECK(a.w == b.w && a.h == b.h);
  int m = 0;
  for (size_t i = 0; i < a.px.size(); ++i) for (int s = 0; s < 32; s += 8)
    m = std::max(m, std::abs(static_cast<int>((a.px[i] >> s) & 255) - static_cast<int>((b.px[i] >> s) & 255)));
  return m;
}
static bool Premultiplied(const Image& im) {
  for (uint32_t p : im.px) { const uint32_t a = p >> 24; if ((p & 255) > a || ((p >> 8) & 255) > a || ((p >> 16) & 255) > a) return false; }
  return true;
}
static bool AnyPixel(const Image& im) { for (uint32_t p : im.px) if (p >> 24) return true; return false; }
static Image FlipY(const Image& s) { Image o; o.Resize(s.w, s.h); for (int y = 0; y < s.h; ++y) for (int x = 0; x < s.w; ++x) o.Row(s.h - 1 - y)[x] = s.Row(y)[x]; return o; }
static Image Transpose(const Image& s) { Image o; o.Resize(s.h, s.w); for (int y = 0; y < s.h; ++y) for (int x = 0; x < s.w; ++x) o.Row(x)[y] = s.Row(y)[x]; return o; }

int main() {
  // curves (OSR-PLAN §4.2)
  for (double (*f)(double) : {EaseSoft, EaseOut, EaseInOut, EaseFade}) {
    CHECK(f(0) == 0 && f(1) == 1);
    double prev = 0;
    for (int i = 0; i <= 1000; ++i) { const double v = f(i / 1000.0); CHECK(v >= prev - 1e-9 && v <= 1 + 1e-9); prev = v; }
  }
  bool overshoot = false;
  for (int i = 0; i <= 100; ++i) overshoot = overshoot || EasePop(i / 100.0) > 1.0;
  CHECK(overshoot);
  for (int i = 0; i <= 100; ++i) CHECK(std::fabs(CubicBezier(1.0 / 3, 1.0 / 3, 2.0 / 3, 2.0 / 3, i / 100.0) - i / 100.0) < 1e-5);
  CHECK(std::fabs(EaseInOut(.5) - .5) < 1e-6);
  // catalog (OSR-PLAN §4.3)
  CHECK(PopupTiming(Effect::kGenie).open_ms == 520 && PopupTiming(Effect::kGenie).close_ms == 430);
  CHECK(PopupTiming(Effect::kFold).open_ms == 560 && PopupTiming(Effect::kFold).close_ms == 420);
  CHECK(PopupTiming(Effect::kField).open_ms == 540 && PopupTiming(Effect::kField).close_ms == 420);
  CHECK(PopupTiming(Effect::kFade).open_ms == 440 && PopupTiming(Effect::kFade).close_ms == 320);
  CHECK(PopupTiming(Effect::kSlide).open_ms == 420 && PopupTiming(Effect::kSlide).close_ms == 320);
  CHECK(PopupTiming(Effect::kLift).open_ms == 420 && PopupTiming(Effect::kLift).close_ms == 300);
  const int ai_t[][3] = {{(int)Effect::kCurtain, 560, 420}, {(int)Effect::kGenie, 580, 460}, {(int)Effect::kSlide, 420, 320},
                         {(int)Effect::kSpring, 760, 520}, {(int)Effect::kJelly, 700, 460}, {(int)Effect::kDepth, 480, 340},
                         {(int)Effect::kDrift, 540, 380}, {(int)Effect::kFade, 440, 320}};
  for (const auto& t : ai_t) CHECK(AiTiming(static_cast<Effect>(t[0])).open_ms == t[1] && AiTiming(static_cast<Effect>(t[0])).close_ms == t[2]);
  for (const char* old : {"macos", "softScale", "spring", "elastic", "drift", "custom", "", "x"}) CHECK(MigrateMotionSetting(old) == "genie");
  for (const char* keep : {"genie", "fade", "slide", "none"}) CHECK(MigrateMotionSetting(keep) == keep);
  Effect e = Effect::kNone;
  CHECK(ParsePopupMode("macos", &e) && e == Effect::kGenie);
  CHECK(ParsePopupMode("field", &e) && e == Effect::kField);
  CHECK(ParsePopupMode("none", &e) && e == Effect::kNone);
  CHECK(!ParsePopupMode("inherit", &e) && !ParsePopupMode("", &e));
  CHECK(ParseAiMode("softScale", &e) && e == Effect::kDepth);
  CHECK(ParseAiMode("elastic", &e) && e == Effect::kJelly);
  CHECK(!ParseAiMode("auto", &e));
  CHECK(AiAutoEffect("base") == Effect::kCurtain && AiAutoEffect("paper") == Effect::kJelly && AiAutoEffect("graphite") == Effect::kDepth);
  CHECK(AiAutoEffect("neon") == Effect::kCurtain && AiAutoEffect("editorial") == Effect::kFade && AiAutoEffect("glass") == Effect::kCurtain);
  CHECK(AiAutoEffect("cosmos") == Effect::kGenie && AiAutoEffect("studio") == Effect::kDepth);
  CHECK(DirectionFor(Rect{100, 80, 300, 400}, Rect{360, 40, 30, 30}) == Dir::kDown);
  CHECK(DirectionFor(Rect{100, 100, 300, 400}, Rect{360, 520, 30, 30}) == Dir::kUp);
  CHECK(DirectionFor(Rect{80, 10, 300, 400}, Rect{10, 60, 30, 30}) == Dir::kRight);
  CHECK(DirectionFor(Rect{100, 10, 300, 400}, Rect{440, 60, 30, 30}) == Dir::kLeft);

  // popup frames
  const double scale = 1.25;
  const int cw = 300, ch = 360, pad = 35, radius = 15;
  Image frame = Card(cw, ch), card;
  ComposeCard(frame.px.data(), cw, ch, cw, scale, radius, pad, card);
  CHECK(card.w == cw + 2 * pad && card.h == ch + 2 * pad && Premultiplied(card));
  CHECK(card.Row(pad + ch / 2)[pad + cw / 2] == (frame.Row(ch / 2)[cw / 2] | 0xFF000000u));
  CHECK((card.Row(pad)[pad] >> 24) < 255);
  CHECK((card.Row(pad + ch + pad / 2)[pad + cw / 2] >> 24) > (card.Row(pad / 2)[pad + cw / 2] >> 24));
  Source src; src.Set(card);
  const int W = 700, H = 640;
  Scene sc;
  sc.scale = scale;
  sc.inner = Rect{300, 120, (double)cw, (double)ch};
  sc.R = Rect{sc.inner.x - pad, sc.inner.y - pad, (double)card.w, (double)card.h};
  sc.A = Rect{560, 60, 40, 40};
  sc.dir = DirectionFor(sc.inner, sc.A);
  sc.stage_w = W; sc.stage_h = H;
  Image out, rest; out.Resize(W, H); rest.Resize(W, H);
  BlendOver(card, (int)sc.R.x, (int)sc.R.y, rest);
  for (Effect fx : {Effect::kGenie, Effect::kFold, Effect::kField, Effect::kFade, Effect::kSlide}) {
    Render(fx, false, src, sc, 1.0, out);
    if (MaxDiff(out, rest) > 1) { std::fprintf(stderr, "effect %s diff %d\n", EffectId(fx), MaxDiff(out, rest)); CHECK(false); }
    Render(fx, false, src, sc, 0.0, out);
    CHECK(!AnyPixel(out));
    for (double u : {.05, .2, .42, .6, .85, .97}) { Render(fx, false, src, sc, u, out); CHECK(Premultiplied(out)); }
  }
  {
    Image scrim; scrim.Resize(W, H); FillScrim(scrim, .38); BlendOver(card, (int)sc.R.x, (int)sc.R.y, scrim);
    Render(Effect::kLift, false, src, sc, 1.0, out);
    CHECK(MaxDiff(out, scrim) <= 1);
  }
  Render(Effect::kGenie, false, src, sc, .15, out);
  { int minx = W, maxx = 0;
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) if (out.Row(y)[x] >> 24) { minx = std::min(minx, x); maxx = std::max(maxx, x); }
    CHECK(maxx > minx && minx > sc.R.x + 10); }
  for (Effect fx : {Effect::kGenie, Effect::kFold}) for (double u : {.3, .7}) {
    Render(fx, false, src, sc, u, out);
    Source fsrc; fsrc.Set(FlipY(card));
    Scene up = sc;
    up.R.y = H - sc.R.bottom(); up.inner.y = H - sc.inner.bottom(); up.A.y = H - sc.A.bottom();
    up.dir = DirectionFor(up.inner, up.A);
    CHECK(up.dir == Dir::kUp);
    Image o2; o2.Resize(W, H); Render(fx, false, fsrc, up, u, o2);
    CHECK(MaxDiff(o2, FlipY(out)) <= 1);
    Source tsrc; tsrc.Set(Transpose(card));
    Scene rt = sc;
    rt.R = Rect{sc.R.y, sc.R.x, sc.R.h, sc.R.w}; rt.inner = Rect{sc.inner.y, sc.inner.x, sc.inner.h, sc.inner.w}; rt.A = Rect{sc.A.y, sc.A.x, sc.A.h, sc.A.w};
    rt.dir = DirectionFor(rt.inner, rt.A);
    CHECK(rt.dir == Dir::kRight);
    Image o3; o3.Resize(H, W); Render(fx, false, tsrc, rt, u, o3);
    CHECK(MaxDiff(o3, Transpose(out)) <= 1);
  }
  // AI chat (dock right / card bottom)
  for (bool right : {true, false}) {
    const int aw = right ? 400 : 380, ah = right ? 560 : 420, apad = right ? 0 : pad;
    Image af = Card(aw, ah), asnap;
    if (apad) ComposeCard(af.px.data(), aw, ah, aw, scale, radius, apad, asnap); else asnap = af;
    Source as; as.Set(asnap);
    const int SW = 1000, SH = 640;
    Scene a; a.scale = scale; a.ai_right = right; a.stage_w = SW; a.stage_h = SH;
    a.inner = right ? Rect{SW - 400.0, 0, 400, 560} : Rect{SW - 396.0, SH - 436.0, 380, 420};
    a.R = Rect{a.inner.x - apad, a.inner.y - apad, (double)asnap.w, (double)asnap.h};
    a.A = Rect{SW - 120.0, -40, 30, 30};
    Image o, r; o.Resize(SW, SH); r.Resize(SW, SH);
    BlendOver(asnap, (int)a.R.x, (int)a.R.y, r);
    for (Effect fx : {Effect::kCurtain, Effect::kGenie, Effect::kSlide, Effect::kJelly, Effect::kDepth, Effect::kDrift, Effect::kFade, Effect::kSpring}) {
      Render(fx, true, as, a, 1.0, o);
      if (fx != Effect::kSpring && MaxDiff(o, r) > 2) { std::fprintf(stderr, "ai %s right=%d diff %d\n", EffectId(fx), right, MaxDiff(o, r)); CHECK(false); }
      for (double u : {.1, .5, .9}) { Render(fx, true, as, a, u, o); CHECK(Premultiplied(o)); }
      Render(fx, true, as, a, 0.0, o);
      CHECK(!AnyPixel(o));
    }
  }
  // CRT (@keyframes crtoff)
  {
    CrtState s0 = CrtAt(0), s4 = CrtAt(.4), s66 = CrtAt(.66), s1 = CrtAt(1);
    CHECK(s0.sx == 1 && s0.sy == 1 && s0.brightness == 1 && s0.opacity == 1 && s0.flash == 0);
    CHECK(std::fabs(s4.sy - .012) < 1e-9 && std::fabs(s4.brightness - 2.2) < 1e-9 && std::fabs(s4.saturate - .5) < 1e-9);
    CHECK(std::fabs(s66.sx - .16) < 1e-9 && std::fabs(s66.brightness - 3.5) < 1e-9);
    CHECK(s1.sx == 0 && s1.opacity == 0 && std::fabs(CrtAt(.35).flash - .75) < 1e-9);
    Image win = Card(640, 400), o;
    RenderCrt(win, 0, o); CHECK(MaxDiff(o, win) <= 1);
    RenderCrt(win, 1, o); CHECK(!AnyPixel(o));
    RenderCrt(win, .5, o); CHECK(Premultiplied(o) && AnyPixel(o));
    int rows = 0;
    for (int y = 0; y < o.h; ++y) { bool any = false; for (int x = 0; x < o.w; ++x) any = any || (o.Row(y)[x] >> 24); rows += any; }
    CHECK(rows <= 6);
  }
  { Image black; black.Resize(200, 100); for (auto& p : black.px) p = 0xFF000000u;
    CHECK(LooksBlank(black)); Image empty; empty.Resize(10, 10); CHECK(LooksBlank(empty)); CHECK(!LooksBlank(Card(200, 100))); }
  // omnibox stage 2
  {
    const int ow = 320, oh = 392, full = 240, op = 20;
    Image view; view.Resize(ow, oh);
    for (int y = 0; y < full; ++y) for (int x = 0; x < ow; ++x) view.Row(y)[x] = (y == 0) ? 0xFF505050u : 0xFF202428u;
    Image o;
    ComposeOmnibox(view.px.data(), ow, oh, ow, 1.0, full, full, false, op, 0xFF202428u, o);
    CHECK(o.w == ow + 2 * op && Premultiplied(o));
    CHECK(o.Row(op + full / 2)[op + ow / 2] == 0xFF202428u);
    CHECK((o.Row(op + full + 4)[op + ow / 2] >> 24) > 0);
    ComposeOmnibox(view.px.data(), ow, oh, ow, 1.0, 60, full, false, op, 0xFF202428u, o);
    CHECK((o.Row(op + 120)[op + ow / 2] >> 24) < 200);
    ComposeOmnibox(view.px.data(), ow, oh, ow, 1.0, 0, full, false, op, 0xFF202428u, o);
    CHECK(!AnyPixel(o));
  }
  // panelMotion "custom": CSS @keyframes of the collapse (OSR-PLAN §10.2)
  {
    CHECK(ParsePopupMode("custom", &e) && e == Effect::kCustom);
    CHECK(ParseAiMode("custom", &e) && e == Effect::kCustom);
    CHECK(std::string(EffectId(Effect::kCustom)) == "custom");
    Easing ez;
    CHECK(ParseEasing("ease-in-out", &ez) && std::fabs(ez.At(.3) - CubicBezier(.42, 0, .58, 1, .3)) < 1e-9);
    CHECK(ParseEasing("cubic-bezier(.22, 1, .36, 1)", &ez) && std::fabs(ez.At(.5) - CubicBezier(.22, 1, .36, 1, .5)) < 1e-9);
    CHECK(ParseEasing("steps(4)", &ez) && std::fabs(ez.At(.3) - .25) < 1e-9 && ez.At(1) == 1);
    CHECK(ParseEasing("steps(2, start)", &ez) && std::fabs(ez.At(.1) - .5) < 1e-9);
    CHECK(ParseEasing("linear(0, .8 50%, 1)", &ez) && std::fabs(ez.At(.25) - .4) < 1e-9 && std::fabs(ez.At(.75) - .9) < 1e-9);
    CHECK(!ParseEasing("bounce", &ez) && !ParseEasing("cubic-bezier(2,0,1,1)", &ez));
    CustomMotion cm;
    std::string why;
    CHECK(!ParseCustomMotion("", "linear", &cm, &why) && !why.empty());
    CHECK(!ParseCustomMotion("from{color:red}to{border-radius:30px}", "linear", &cm, &why));
    CHECK(!ParseCustomMotion("left{opacity:0}", "linear", &cm, &why));
    const Rect box{100, 50, 200, 100};
    double m[6];
    CHECK(ParseCustomMotion("from{opacity:1;transform:none}to{opacity:0;transform:translateY(-10px) scale(.5)}", "linear", &cm, &why));
    CHECK(std::fabs(CustomOpacityAt(cm, .5) - .5) < 1e-9 && CustomOpacityAt(cm, 0) == 1 && CustomOpacityAt(cm, 1) == 0);
    CustomMatrixAt(cm, 0, box, 2, m);
    CHECK(std::fabs(m[0] - 1) < 1e-9 && std::fabs(m[3] - 1) < 1e-9 && std::fabs(m[4]) < 1e-9 && std::fabs(m[5]) < 1e-9);
    CustomMatrixAt(cm, 1, box, 2, m);
    // origin 100% 0% (top-right corner) stays, lifted by 10 CSS px = 20 px; the left edge halves towards it
    CHECK(std::fabs(m[0] * 300 + m[2] * 50 + m[4] - 300) < 1e-9 && std::fabs(m[1] * 300 + m[3] * 50 + m[5] - 30) < 1e-9);
    CHECK(std::fabs(m[0] * 100 + m[2] * 50 + m[4] - 200) < 1e-9);
    CHECK(ParseCustomMotion("to{opacity:0}", "linear", &cm, &why) && std::fabs(CustomOpacityAt(cm, .25) - .75) < 1e-9);
    CHECK(ParseCustomMotion("0%,100%{opacity:1}50%{opacity:0;animation-timing-function:steps(1,end)}", "linear", &cm, &why));
    CHECK(std::fabs(CustomOpacityAt(cm, .5)) < 1e-9 && std::fabs(CustomOpacityAt(cm, .25) - .5) < 1e-9 && std::fabs(CustomOpacityAt(cm, .75)) < 1e-9);
    CHECK(ParseCustomMotion("/* c */ @keyframes x { to { transform: translateX(50%); opacity: .2 !important } }", "linear", &cm, &why));
    CustomMatrixAt(cm, 1, box, 2, m);
    CHECK(std::fabs(m[4] - 100) < 1e-9 && CustomOpacityAt(cm, 1) == 1);
    // lists that do not match: decomposed matrices, exact at both ends
    CHECK(ParseCustomMotion("from{transform:rotate(0deg)}to{transform:scale(2) rotate(90deg)}", "linear", &cm, &why));
    CustomMatrixAt(cm, 1, Rect{0, 0, 0, 0}, 1, m);
    CHECK(std::fabs(m[0]) < 1e-9 && std::fabs(m[1] - 2) < 1e-9 && std::fabs(m[2] + 2) < 1e-9 && std::fabs(m[3]) < 1e-9);
    CustomMatrixAt(cm, .5, Rect{0, 0, 0, 0}, 1, m);
    CHECK(std::fabs(std::sqrt(m[0] * m[0] + m[1] * m[1]) - 1.5) < 1e-9 && std::fabs(std::atan2(m[1], m[0]) - 3.14159265358979 / 4) < 1e-9);
    CHECK(ParseCustomMotion("to{translate:20px 10%;rotate:90deg;scale:.5}", "linear", &cm, &why));
    CustomMatrixAt(cm, 1, Rect{0, 0, 200, 100}, 1, m);
    // origin (200,0): T(200,0) T(20,10) R(90) S(.5) T(-200,0): the point (200,0) -> (220,10)
    CHECK(std::fabs(m[0] * 200 + m[4] - 220) < 1e-9 && std::fabs(m[1] * 200 + m[5] - 10) < 1e-9 && std::fabs(m[1] - .5) < 1e-9);
    // rendering: rest == the card, closed == nothing, extent covers the travel
    CHECK(ParseCustomMotion("from{opacity:1}60%{opacity:.7;transform:translate3d(-40px,-12px,0) scale(.8) skewY(-2deg)}to{opacity:0;transform:translate3d(-120px,-30px,0) scale(.2)}", "ease-in", &cm, &why));
    Scene cs = sc;
    cs.custom = &cm;
    cs.scrim = 0;
    Render(Effect::kCustom, false, src, cs, 1.0, out);
    CHECK(MaxDiff(out, rest) <= 1);
    Render(Effect::kCustom, false, src, cs, 0.0, out);
    CHECK(!AnyPixel(out));
    Render(Effect::kCustom, true, src, cs, .4, out);
    CHECK(Premultiplied(out) && AnyPixel(out));
    const Rect ext = CustomExtent(cm, cs.R, cs.inner, cs.scale);
    CHECK(ext.x <= cs.R.x && ext.right() >= cs.R.right() - 1 && ext.y <= cs.R.y - 5);
    cs.scrim = .38;
    Render(Effect::kCustom, false, src, cs, .5, out);
    CHECK((out.Row(2)[2] >> 24) > 20);
  }
  // 8.9.10.16: RSL shader effects (osr_shader.h, docs/CUSTOM-EFFECTS-PLAN.md)
  {
    ShaderProgram p;
    std::string why;
    CHECK(CompileShader("a = 2 + 3 * 4 ^ 2 / 8\nb = a > 7 ? -a : a; c = clamp(mix(0, 10, .25), 0, 2) // note\n/* x */ d = min(1, 2) + max(3, 4) + mod(-1, 3)", &p, &why));
    std::vector<double> v(p.names.size(), 0), st(static_cast<size_t>(p.stack) + 1, 0);
    p.Run(v.data(), st.data());
    const auto var = [&](const char* n) { for (size_t i = 0; i < p.names.size(); ++i) if (p.names[i] == n) return v[i]; CHECK(false); return 0.0; };
    CHECK(std::fabs(var("a") - 8) < 1e-12 && std::fabs(var("b") + 8) < 1e-12 && std::fabs(var("c") - 2) < 1e-12 && std::fabs(var("d") - 7) < 1e-12);
    CHECK(CompileShader("q = (1 +\n 2)\nr = q", &p, &why));
    for (const char* bad : {"", "x =", "x = foo(1)", "x = sin(1, 2)", "x = y2", "sin = 1", "x = 1 +* 2", "x = (1", "x = 1 $ 2", "pi = 3"}) {
      why.clear();
      CHECK(!CompileShader(bad, &p, &why));
      CHECK(why.rfind("shader: ", 0) == 0);
    }
    CHECK(!CompileShader(std::string(17 * 1024, ' ') + "x = 1", &p, &why));
    // identity program == the card at rest; alpha 0 == nothing; mesh and per-pixel agree for an affine warp
    const int W = 120, H = 90, pad = 10;
    const Image card = Card(W, H);
    Image snap; snap.Resize(W + 2 * pad, H + 2 * pad);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) snap.Row(y + pad)[x + pad] = card.Row(y)[x];
    Source s; s.Set(snap);
    Scene sc; sc.R = Rect{0, 0, double(snap.w), double(snap.h)}; sc.inner = Rect{double(pad), double(pad), double(W), double(H)};
    sc.A = Rect{100, 0, 20, 10}; sc.scale = 1; sc.scrim = 0;
    CustomMotion cm;
    CHECK(ParseCustomEffect("", "linear", "sx = x; sy = y", 0, 0, &cm, &why));
    CHECK(cm.shader && cm.opacity.empty());
    sc.custom = &cm;
    Image a; a.Resize(snap.w, snap.h);
    Render(Effect::kCustom, false, s, sc, 1.0, a);
    CHECK(MaxDiff(a, snap) <= 1);
    CHECK(ParseCustomEffect("", "linear", "alpha = 0", 0, 0, &cm, &why));
    Render(Effect::kCustom, false, s, sc, .5, a);
    CHECK(!AnyPixel(a));
    CustomMotion pixel, mesh;
    CHECK(ParseCustomEffect("", "linear", "sx = (x - .5) / (.5 + .5 * u) + .5\nsy = y + k * .2; alpha = e", 0, 0, &pixel, &why));
    CHECK(ParseCustomEffect("", "linear", "sx = (x - .5) / (.5 + .5 * u) + .5\nsy = y + k * .2; alpha = e", 6, 0, &mesh, &why));
    Image b; b.Resize(snap.w, snap.h);
    sc.custom = &pixel; Render(Effect::kCustom, false, s, sc, .6, a);
    sc.custom = &mesh; Render(Effect::kCustom, false, s, sc, .6, b);
    CHECK(Premultiplied(a) && Premultiplied(b) && AnyPixel(a) && MaxDiff(a, b) <= 3);
    // a non-linear warp (ripple + noise + colour), with keyframes on top
    CHECK(ParseCustomEffect("to{opacity:0;transform:translateY(-20px) scale(.5)}", "ease-out",
                            "d = length(x - ax, y - ay)\nsx = x + sin(d * 30 - u * 12) * .03 * k\nsy = y + (noise(x * 8, y * 8) - .5) * .05 * k\nr = 1 + k; g = 1; b = 1 - k * .5",
                            8, 40, &mesh, &why));
    CHECK(mesh.shader && !mesh.opacity.empty() && std::fabs(mesh.shader->overflow_css - 40) < 1e-9);
    sc.custom = &mesh;
    Render(Effect::kCustom, false, s, sc, .5, b);
    CHECK(Premultiplied(b) && AnyPixel(b));
    const Rect ext = CustomExtent(mesh, sc.R, sc.inner, 1);
    CHECK(ext.x <= -40 && ext.right() >= sc.R.right() + 40);
    // a broken shader falls back to the keyframes (warning), both broken = error
    std::string warn;
    CHECK(ParseCustomEffect("to{opacity:0}", "", "sx = ", 8, 0, &cm, &why, &warn));
    CHECK(!cm.shader && !cm.opacity.empty() && warn.find("shader:") != std::string::npos);
    CHECK(!ParseCustomEffect("", "", "sx = ", 8, 0, &cm, &why));
    CHECK(!ParseCustomEffect("", "", "", 8, 0, &cm, &why));
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i) Render(Effect::kCustom, false, s, sc, .3 + i * .05, b);
    std::printf("osr_shader: mesh frame %dx%d %.2f ms\n", b.w, b.h, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 10);
  }
  { const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i) Render(Effect::kGenie, false, src, sc, .3 + i * .05, out);
    std::printf("osr_motion: genie frame %dx%d %.2f ms\n", W, H, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 10); }
  std::puts("osr_motion_offline: OK");
  return 0;
}
