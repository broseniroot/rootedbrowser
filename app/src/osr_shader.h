#pragma once
// 8.9.10.16 (owner request 4, docs/CUSTOM-EFFECTS-PLAN.md): user-defined
// animation effects of any level for the OSR surfaces — a small expression
// language ("RSL", ROOTED shader language) compiled once to bytecode and run
// natively per mesh vertex or per pixel. Pure C++17, no Windows/CEF types, so
// app/tests/osr_motion_offline.cc builds it with g++ like osr_motion.cc.
//
// A program is a list of assignments `name = expression` separated by `;` or
// line breaks. Inputs (read; may be reassigned):
//   x, y      position of the output pixel in the card at rest, 0..1 (outside
//             the card <0 or >1 — padding / overflow area)
//   px, py    the same in CSS px from the card's top-left corner
//   w, h      card size in CSS px
//   u         open progress 0..1 (0 = closed), k = 1 - u (collapse position)
//   e         u through panelMotion.easing
//   ax, ay    anchor (toolbar button) centre in card coordinates 0..1
//   dir       opening side: 0 down, 1 up, 2 right, 3 left
//   dur       motion duration in ms, pi
// Outputs (default in brackets):
//   sx, sy    where to sample the card snapshot, 0..1 [x, y]
//   alpha     opacity multiplier [1]; r, g, b colour multipliers [1]
// Operators: + - * / % ^ (power), unary - !, < > <= >= == !=, && ||, c ? a : b.
// Functions: sin cos tan asin acos atan atan2 abs sign floor ceil fract round
// sqrt exp log pow min max clamp mix smoothstep step mod length hash noise
// ease(t, x1, y1, x2, y2) (CSS cubic-bezier).
// Comments: // … and /* … */. Errors are reported with the position; the
// caller then falls back (keyframes only, or the scope's default effect).
#include <cstdint>
#include <string>
#include <vector>

namespace rooted {
namespace osr {

struct Image;
class Source;
struct Rect;

struct ShaderProgram {
  struct Op {
    uint8_t code = 0;
    uint8_t argc = 0;
    int16_t slot = 0;
    double k = 0;
  };
  // Fixed slots, then the program's own variables.
  enum Slot {
    kX, kY, kPX, kPY, kW, kH, kU, kK, kE, kAX, kAY, kDir, kDur, kPi,
    kSX, kSY, kAlpha, kR, kG, kB, kFixedSlots
  };
  std::vector<Op> ops;
  std::vector<std::string> names;  // slot -> name
  int stack = 0;                   // max stack depth
  double mesh_css = 8;             // mesh cell in CSS px; <= 1 = per pixel
  double overflow_css = 0;         // extra output area around the card, CSS px
  bool Empty() const { return ops.empty(); }
  // vars: names.size() doubles, inputs filled; outputs are written in place.
  void Run(double* vars, double* stack_mem) const;
};

// text: the program. Limits: 16 KiB, 4096 ops, 96 variables, stack 64.
bool CompileShader(const std::string& text, ShaderProgram* out, std::string* error = nullptr);

struct ShaderFrame {
  double u = 1, e = 1;      // open progress, eased
  double dur_ms = 0;
  double scale = 1;         // CSS px -> output px
  double ax = .5, ay = 0;   // anchor centre in card coordinates
  int dir = 0;
  double opacity = 1;       // keyframe opacity multiplier
  const double* inverse = nullptr;  // 2D affine [a b c d e f] output -> rest (keyframes), null = identity
};
// Draws the snapshot (covering R, output px) through the program into out
// (source-over; out is not cleared). inner = the card at rest, output px.
void RenderShader(const ShaderProgram& program, const Source& src, const Rect& R, const Rect& inner, const ShaderFrame& f, Image& out);

}  // namespace osr
}  // namespace rooted
