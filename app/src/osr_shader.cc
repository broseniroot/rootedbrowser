// 8.9.10.16: RSL — user-defined OSR effects (osr_shader.h,
// docs/CUSTOM-EFFECTS-PLAN.md). Compiler: recursive descent to a stack
// bytecode; evaluation: a flat loop over doubles, no allocation per run.
#include "osr_shader.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "osr_motion.h"

namespace rooted {
namespace osr {
namespace {

enum Code : uint8_t {
  kConst, kLoad, kStore, kAdd, kSub, kMul, kDiv, kMod, kPow, kNeg, kNot,
  kLt, kGt, kLe, kGe, kEq, kNe, kAnd, kOr, kSelect, kCall,
};
enum Fn : int16_t {
  fSin, fCos, fTan, fAsin, fAcos, fAtan, fAtan2, fAbs, fSign, fFloor, fCeil, fFract, fRound,
  fSqrt, fExp, fLog, fPow, fMin, fMax, fClamp, fMix, fSmoothstep, fStep, fMod, fLength, fHash, fNoise, fEase,
};
struct FnInfo { const char* name; Fn fn; int argc; };
const FnInfo kFns[] = {
  {"sin", fSin, 1}, {"cos", fCos, 1}, {"tan", fTan, 1}, {"asin", fAsin, 1}, {"acos", fAcos, 1}, {"atan", fAtan, 1},
  {"atan2", fAtan2, 2}, {"abs", fAbs, 1}, {"sign", fSign, 1}, {"floor", fFloor, 1}, {"ceil", fCeil, 1},
  {"fract", fFract, 1}, {"round", fRound, 1}, {"sqrt", fSqrt, 1}, {"exp", fExp, 1}, {"log", fLog, 1},
  {"pow", fPow, 2}, {"min", fMin, 2}, {"max", fMax, 2}, {"clamp", fClamp, 3}, {"mix", fMix, 3},
  {"smoothstep", fSmoothstep, 3}, {"step", fStep, 2}, {"mod", fMod, 2}, {"length", fLength, 2},
  {"hash", fHash, 2}, {"noise", fNoise, 2}, {"ease", fEase, 5},
};
const char* kSlotNames[] = {"x", "y", "px", "py", "w", "h", "u", "k", "e", "ax", "ay", "dir", "dur", "pi",
                            "sx", "sy", "alpha", "r", "g", "b"};
static_assert(sizeof(kSlotNames) / sizeof(kSlotNames[0]) == ShaderProgram::kFixedSlots, "slot names");

constexpr size_t kMaxText = 16 * 1024;
constexpr size_t kMaxOps = 4096;
constexpr size_t kMaxVars = 96;
constexpr int kMaxStack = 64;

double Hash(double x, double y) {
  // Stable value hash in [0,1) of two numbers (integer lattice for noise).
  const double v = std::sin(x * 127.1 + y * 311.7) * 43758.5453123;
  return v - std::floor(v);
}
double Noise(double x, double y) {
  const double ix = std::floor(x), iy = std::floor(y), fx = x - ix, fy = y - iy;
  const double ux = fx * fx * (3 - 2 * fx), uy = fy * fy * (3 - 2 * fy);
  const double a = Hash(ix, iy), b = Hash(ix + 1, iy), c = Hash(ix, iy + 1), d = Hash(ix + 1, iy + 1);
  return a + (b - a) * ux + (c - a) * uy + (a - b - c + d) * ux * uy;
}
double Call(Fn fn, const double* a) {
  switch (fn) {
    case fSin: return std::sin(a[0]);
    case fCos: return std::cos(a[0]);
    case fTan: return std::tan(a[0]);
    case fAsin: return std::asin(std::max(-1.0, std::min(1.0, a[0])));
    case fAcos: return std::acos(std::max(-1.0, std::min(1.0, a[0])));
    case fAtan: return std::atan(a[0]);
    case fAtan2: return std::atan2(a[0], a[1]);
    case fAbs: return std::fabs(a[0]);
    case fSign: return a[0] > 0 ? 1 : a[0] < 0 ? -1 : 0;
    case fFloor: return std::floor(a[0]);
    case fCeil: return std::ceil(a[0]);
    case fFract: return a[0] - std::floor(a[0]);
    case fRound: return std::round(a[0]);
    case fSqrt: return a[0] > 0 ? std::sqrt(a[0]) : 0;
    case fExp: return std::exp(std::min(a[0], 700.0));
    case fLog: return a[0] > 0 ? std::log(a[0]) : -1e9;
    case fPow: return std::pow(a[0], a[1]);
    case fMin: return std::min(a[0], a[1]);
    case fMax: return std::max(a[0], a[1]);
    case fClamp: return std::max(a[1], std::min(a[2], a[0]));
    case fMix: return a[0] + (a[1] - a[0]) * a[2];
    case fSmoothstep: {
      const double d = a[1] - a[0];
      const double t = d == 0 ? (a[2] < a[0] ? 0 : 1) : std::max(0.0, std::min(1.0, (a[2] - a[0]) / d));
      return t * t * (3 - 2 * t);
    }
    case fStep: return a[1] < a[0] ? 0 : 1;
    case fMod: return a[1] == 0 ? 0 : a[0] - a[1] * std::floor(a[0] / a[1]);
    case fLength: return std::sqrt(a[0] * a[0] + a[1] * a[1]);
    case fHash: return Hash(a[0], a[1]);
    case fNoise: return Noise(a[0], a[1]);
    case fEase: return CubicBezier(a[1], a[2], a[3], a[4], Clamp01(a[0]));
  }
  return 0;
}

class Compiler {
 public:
  Compiler(const std::string& text, ShaderProgram* p) : s_(text), p_(p) {}
  bool Run(std::string* error) {
    for (int i = 0; i < ShaderProgram::kFixedSlots; ++i) p_->names.push_back(kSlotNames[i]);
    Next();
    while (tok_ != kEnd && ok_) {
      if (tok_ == kSep) { Next(); continue; }
      Statement();
      if (ok_ && tok_ != kSep && tok_ != kEnd) Fail("expected ; or a line break");
    }
    if (ok_ && p_->ops.empty()) Fail("empty program");
    if (ok_ && p_->ops.size() > kMaxOps) Fail("program too long (more than 4096 operations)");
    if (!ok_ && error) *error = error_;
    return ok_;
  }

 private:
  enum Tok { kEnd, kNum, kIdent, kOp, kSep };
  void Fail(const std::string& why) {
    if (!ok_) return;
    ok_ = false;
    error_ = "shader: " + why + " at " + std::to_string(line_) + ":" + std::to_string(col_);
  }
  void SkipSpace() {
    while (i_ < s_.size()) {
      const char c = s_[i_];
      if (c == '\n') {
        if (depth_ > 0) { Advance(); continue; }
        return;
      }
      if (c == ' ' || c == '\t' || c == '\r') { Advance(); continue; }
      if (c == '/' && i_ + 1 < s_.size() && s_[i_ + 1] == '/') {
        while (i_ < s_.size() && s_[i_] != '\n') Advance();
        continue;
      }
      if (c == '/' && i_ + 1 < s_.size() && s_[i_ + 1] == '*') {
        Advance(); Advance();
        while (i_ < s_.size() && !(s_[i_] == '*' && i_ + 1 < s_.size() && s_[i_ + 1] == '/')) Advance();
        if (i_ < s_.size()) { Advance(); Advance(); }
        continue;
      }
      return;
    }
  }
  void Advance() {
    if (s_[i_] == '\n') { ++line_; col_ = 1; } else { ++col_; }
    ++i_;
  }
  void Next() {
    SkipSpace();
    text_.clear();
    if (i_ >= s_.size()) { tok_ = kEnd; return; }
    const char c = s_[i_];
    if (c == ';' || c == '\n') { tok_ = kSep; Advance(); return; }
    if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && i_ + 1 < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i_ + 1])))) {
      const char* begin = s_.c_str() + i_;
      char* end = nullptr;
      num_ = std::strtod(begin, &end);
      size_t n = static_cast<size_t>(end - begin);
      if (!n) { Fail("bad number"); tok_ = kEnd; return; }
      for (size_t k = 0; k < n; ++k) Advance();
      tok_ = kNum;
      return;
    }
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
      while (i_ < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[i_])) || s_[i_] == '_')) { text_ += s_[i_]; Advance(); }
      tok_ = kIdent;
      return;
    }
    static const char* two[] = {"<=", ">=", "==", "!=", "&&", "||"};
    for (const char* t : two)
      if (s_.compare(i_, 2, t) == 0) { text_ = t; Advance(); Advance(); tok_ = kOp; return; }
    if (std::strchr("+-*/%^<>!?:(),=", c)) {
      text_ = std::string(1, c);
      if (c == '(') ++depth_;
      if (c == ')' && depth_ > 0) --depth_;
      Advance();
      tok_ = kOp;
      return;
    }
    Fail(std::string("unexpected character '") + c + "'");
    tok_ = kEnd;
  }
  bool Is(const char* op) const { return tok_ == kOp && text_ == op; }
  void Expect(const char* op) {
    if (!Is(op)) { Fail(std::string("expected '") + op + "'"); return; }
    Next();
  }
  void Emit(uint8_t code, int16_t slot = 0, double k = 0, uint8_t argc = 0, int push = 0) {
    ShaderProgram::Op op;
    op.code = code; op.slot = slot; op.k = k; op.argc = argc;
    p_->ops.push_back(op);
    sp_ += push;
    if (sp_ > p_->stack) p_->stack = sp_;
    if (sp_ > kMaxStack) Fail("expression too deep");
    if (p_->ops.size() > kMaxOps) Fail("program too long (more than 4096 operations)");
  }
  int Slot(const std::string& name, bool create) {
    for (size_t i = 0; i < p_->names.size(); ++i)
      if (p_->names[i] == name) return static_cast<int>(i);
    if (!create) return -1;
    if (p_->names.size() >= kMaxVars) { Fail("too many variables (96)"); return 0; }
    p_->names.push_back(name);
    return static_cast<int>(p_->names.size() - 1);
  }
  void Statement() {
    if (tok_ != kIdent) { Fail("expected name = expression"); return; }
    const std::string name = text_;
    for (const auto& f : kFns)
      if (name == f.name) { Fail("'" + name + "' is a function"); return; }
    if (name == "pi") { Fail("pi is a constant"); return; }
    Next();
    Expect("=");
    if (!ok_) return;
    Expr();
    if (!ok_) return;
    Emit(kStore, static_cast<int16_t>(Slot(name, true)), 0, 0, -1);
  }
  void Expr() {
    Or();
    if (ok_ && Is("?")) {
      Next();
      Expr();
      Expect(":");
      Expr();
      Emit(kSelect, 0, 0, 0, -2);
    }
  }
  void Or() { And(); while (ok_ && Is("||")) { Next(); And(); Emit(kOr, 0, 0, 0, -1); } }
  void And() { Cmp(); while (ok_ && Is("&&")) { Next(); Cmp(); Emit(kAnd, 0, 0, 0, -1); } }
  void Cmp() {
    Add();
    static const std::pair<const char*, Code> ops[] = {{"<", kLt}, {">", kGt}, {"<=", kLe}, {">=", kGe}, {"==", kEq}, {"!=", kNe}};
    for (const auto& o : ops)
      if (ok_ && Is(o.first)) { Next(); Add(); Emit(o.second, 0, 0, 0, -1); return; }
  }
  void Add() {
    Mul();
    while (ok_ && (Is("+") || Is("-"))) { const bool plus = Is("+"); Next(); Mul(); Emit(plus ? kAdd : kSub, 0, 0, 0, -1); }
  }
  void Mul() {
    Unary();
    while (ok_ && (Is("*") || Is("/") || Is("%"))) {
      const Code c = Is("*") ? kMul : Is("/") ? kDiv : kMod;
      Next(); Unary(); Emit(c, 0, 0, 0, -1);
    }
  }
  void Unary() {
    if (Is("-")) { Next(); Unary(); Emit(kNeg); return; }
    if (Is("+")) { Next(); Unary(); return; }
    if (Is("!")) { Next(); Unary(); Emit(kNot); return; }
    Power();
  }
  void Power() {
    Primary();
    if (ok_ && Is("^")) { Next(); Unary(); Emit(kPow, 0, 0, 0, -1); }
  }
  void Primary() {
    if (!ok_) return;
    if (tok_ == kNum) { Emit(kConst, 0, num_, 0, 1); Next(); return; }
    if (Is("(")) { Next(); Expr(); Expect(")"); return; }
    if (tok_ == kIdent) {
      const std::string name = text_;
      Next();
      if (Is("(")) {
        const FnInfo* info = nullptr;
        for (const auto& f : kFns) if (name == f.name) info = &f;
        if (!info) { Fail("unknown function '" + name + "'"); return; }
        Next();
        int argc = 0;
        if (!Is(")")) {
          for (;;) {
            Expr(); ++argc;
            if (!ok_) return;
            if (Is(",")) { Next(); continue; }
            break;
          }
        }
        Expect(")");
        if (ok_ && argc != info->argc) { Fail(name + "() takes " + std::to_string(info->argc) + " argument(s)"); return; }
        Emit(kCall, info->fn, 0, static_cast<uint8_t>(argc), 1 - argc);
        return;
      }
      const int slot = Slot(name, false);
      if (slot < 0) { Fail("unknown variable '" + name + "'"); return; }
      Emit(kLoad, static_cast<int16_t>(slot), 0, 0, 1);
      return;
    }
    Fail(tok_ == kEnd ? "unexpected end" : "unexpected '" + text_ + "'");
  }

  const std::string& s_;
  ShaderProgram* p_;
  size_t i_ = 0;
  int line_ = 1, col_ = 1, depth_ = 0, sp_ = 0;
  Tok tok_ = kEnd;
  std::string text_;
  double num_ = 0;
  bool ok_ = true;
  std::string error_;
};

inline double Finite(double v, double fallback) { return std::isfinite(v) ? v : fallback; }

}  // namespace

void ShaderProgram::Run(double* v, double* st) const {
  int sp = 0;
  for (const Op& op : ops) {
    switch (op.code) {
      case kConst: st[sp++] = op.k; break;
      case kLoad: st[sp++] = v[op.slot]; break;
      case kStore: v[op.slot] = st[--sp]; break;
      case kAdd: --sp; st[sp - 1] += st[sp]; break;
      case kSub: --sp; st[sp - 1] -= st[sp]; break;
      case kMul: --sp; st[sp - 1] *= st[sp]; break;
      case kDiv: --sp; st[sp - 1] = st[sp] == 0 ? 0 : st[sp - 1] / st[sp]; break;
      case kMod: --sp; st[sp - 1] = st[sp] == 0 ? 0 : std::fmod(st[sp - 1], st[sp]); break;
      case kPow: --sp; st[sp - 1] = std::pow(st[sp - 1], st[sp]); break;
      case kNeg: st[sp - 1] = -st[sp - 1]; break;
      case kNot: st[sp - 1] = st[sp - 1] == 0 ? 1 : 0; break;
      case kLt: --sp; st[sp - 1] = st[sp - 1] < st[sp]; break;
      case kGt: --sp; st[sp - 1] = st[sp - 1] > st[sp]; break;
      case kLe: --sp; st[sp - 1] = st[sp - 1] <= st[sp]; break;
      case kGe: --sp; st[sp - 1] = st[sp - 1] >= st[sp]; break;
      case kEq: --sp; st[sp - 1] = st[sp - 1] == st[sp]; break;
      case kNe: --sp; st[sp - 1] = st[sp - 1] != st[sp]; break;
      case kAnd: --sp; st[sp - 1] = (st[sp - 1] != 0 && st[sp] != 0) ? 1 : 0; break;
      case kOr: --sp; st[sp - 1] = (st[sp - 1] != 0 || st[sp] != 0) ? 1 : 0; break;
      case kSelect: sp -= 2; st[sp - 1] = st[sp - 1] != 0 ? st[sp] : st[sp + 1]; break;
      case kCall: {
        sp -= op.argc;
        st[sp] = Call(static_cast<Fn>(op.slot), st + sp);
        ++sp;
        break;
      }
    }
  }
}

bool CompileShader(const std::string& text, ShaderProgram* out, std::string* error) {
  if (text.size() > kMaxText) {
    if (error) *error = "shader: longer than 16 KiB";
    return false;
  }
  ShaderProgram p;
  Compiler c(text, &p);
  if (!c.Run(error)) return false;
  if (out) {
    p.mesh_css = out->mesh_css;
    p.overflow_css = out->overflow_css;
    *out = std::move(p);
  }
  return true;
}

void RenderShader(const ShaderProgram& prog, const Source& src, const Rect& R, const Rect& inner, const ShaderFrame& f, Image& out) {
  if (prog.Empty() || src.Empty() || out.Empty() || inner.w <= 0 || inner.h <= 0 || R.w <= 0 || R.h <= 0) return;
  const double scale = f.scale > 0 ? f.scale : 1;
  const double kx = src.image().w / R.w, ky = src.image().h / R.h;
  std::vector<double> vars(prog.names.size(), 0.0), stack(static_cast<size_t>(std::max(1, prog.stack)) + 1, 0.0);
  double* v = vars.data();
  // Evaluates the program for output point (ox, oy); res = sx sy alpha r g b.
  const auto eval = [&](double ox, double oy, double res[6]) {
    double qx = ox, qy = oy;
    if (f.inverse) {
      const double* m = f.inverse;
      qx = m[0] * ox + m[2] * oy + m[4];
      qy = m[1] * ox + m[3] * oy + m[5];
    }
    const double x = (qx - inner.x) / inner.w, y = (qy - inner.y) / inner.h;
    v[ShaderProgram::kX] = x; v[ShaderProgram::kY] = y;
    v[ShaderProgram::kPX] = (qx - inner.x) / scale; v[ShaderProgram::kPY] = (qy - inner.y) / scale;
    v[ShaderProgram::kW] = inner.w / scale; v[ShaderProgram::kH] = inner.h / scale;
    v[ShaderProgram::kU] = f.u; v[ShaderProgram::kK] = 1 - f.u; v[ShaderProgram::kE] = f.e;
    v[ShaderProgram::kAX] = f.ax; v[ShaderProgram::kAY] = f.ay; v[ShaderProgram::kDir] = f.dir;
    v[ShaderProgram::kDur] = f.dur_ms; v[ShaderProgram::kPi] = 3.14159265358979323846;
    v[ShaderProgram::kSX] = x; v[ShaderProgram::kSY] = y;
    v[ShaderProgram::kAlpha] = 1; v[ShaderProgram::kR] = v[ShaderProgram::kG] = v[ShaderProgram::kB] = 1;
    for (size_t i = ShaderProgram::kFixedSlots; i < vars.size(); ++i) v[i] = 0;
    prog.Run(v, stack.data());
    res[0] = Finite(v[ShaderProgram::kSX], -10);
    res[1] = Finite(v[ShaderProgram::kSY], -10);
    res[2] = Clamp01(Finite(v[ShaderProgram::kAlpha], 0));
    res[3] = std::max(0.0, std::min(4.0, Finite(v[ShaderProgram::kR], 1)));
    res[4] = std::max(0.0, std::min(4.0, Finite(v[ShaderProgram::kG], 1)));
    res[5] = std::max(0.0, std::min(4.0, Finite(v[ShaderProgram::kB], 1)));
  };
  const auto shade = [&](uint32_t& dst, const double r[6]) {
    const double alpha = r[2] * f.opacity;
    if (alpha <= 0.0005) return;
    const double sx = (inner.x + r[0] * inner.w - R.x) * kx, sy = (inner.y + r[1] * inner.h - R.y) * ky;
    if (sx < -1 || sy < -1 || sx > src.image().w + 1 || sy > src.image().h + 1) return;
    double c[4];
    src.Bilinear(sx, sy, c);
    if (c[3] <= 0.01) return;
    const double a = std::min(255.0, c[3] * alpha);
    const double cb = std::min(a, c[0] * alpha * r[5]), cg = std::min(a, c[1] * alpha * r[4]), cr = std::min(a, c[2] * alpha * r[3]);
    // premultiplied source-over
    const double inv = 1 - a / 255.0;
    const double db = (dst & 255) * inv + cb, dg = ((dst >> 8) & 255) * inv + cg, dr = ((dst >> 16) & 255) * inv + cr, da = (dst >> 24) * inv + a;
    const auto q = [](double x) { return static_cast<uint32_t>(std::lround(std::max(0.0, std::min(255.0, x)))); };
    dst = q(db) | (q(dg) << 8) | (q(dr) << 16) | (q(da) << 24);
  };
  const double cell = prog.mesh_css * scale;
  if (prog.mesh_css <= 1 || cell <= 1.5) {
    double r[6];
    for (int y = 0; y < out.h; ++y) {
      uint32_t* row = out.Row(y);
      for (int x = 0; x < out.w; ++x) { eval(x + .5, y + .5, r); shade(row[x], r); }
    }
    return;
  }
  // Mesh: the program runs at the vertices, every pixel interpolates (a warp
  // mesh like a GPU vertex stage; fine detail needs a smaller mesh).
  const int gw = static_cast<int>(std::ceil(out.w / cell)) + 1, gh = static_cast<int>(std::ceil(out.h / cell)) + 1;
  std::vector<double> grid(static_cast<size_t>(gw) * gh * 6);
  for (int gy = 0; gy < gh; ++gy)
    for (int gx = 0; gx < gw; ++gx) eval(gx * cell, gy * cell, &grid[(static_cast<size_t>(gy) * gw + gx) * 6]);
  for (int y = 0; y < out.h; ++y) {
    uint32_t* row = out.Row(y);
    const double fy = (y + .5) / cell;
    const int gy = std::min(gh - 2, static_cast<int>(fy));
    const double ty = fy - gy;
    for (int x = 0; x < out.w; ++x) {
      const double fx = (x + .5) / cell;
      const int gx = std::min(gw - 2, static_cast<int>(fx));
      const double tx = fx - gx;
      const double* a = &grid[(static_cast<size_t>(gy) * gw + gx) * 6];
      const double* b = a + 6;
      const double* c = &grid[(static_cast<size_t>(gy + 1) * gw + gx) * 6];
      const double* d = c + 6;
      double r[6];
      for (int i = 0; i < 6; ++i) r[i] = (a[i] * (1 - tx) + b[i] * tx) * (1 - ty) + (c[i] * (1 - tx) + d[i] * tx) * ty;
      shade(row[x], r);
    }
  }
}

}  // namespace osr
}  // namespace rooted
