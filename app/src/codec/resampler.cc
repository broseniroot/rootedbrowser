// See resampler.h.
#include "codec/resampler.h"

#include <cmath>

namespace rooted_codec {
namespace {

constexpr double kPi = 3.14159265358979323846;

double BesselI0(double x) {
  double sum = 1, term = 1;
  for (int k = 1; k < 32; ++k) {
    term *= (x / (2 * k)) * (x / (2 * k));
    sum += term;
    if (term < 1e-12 * sum) break;
  }
  return sum;
}

}  // namespace

Resampler::Resampler(int input_rate, int output_rate, int channels)
    : in_rate_(input_rate > 0 ? input_rate : 48000),
      out_rate_(output_rate > 0 ? output_rate : 48000),
      channels_(channels > 0 ? channels : 1) {
  step_ = double(in_rate_) / double(out_rate_);
  cutoff_ = (step_ > 1.0 ? 1.0 / step_ : 1.0) * 0.95;
  // Table of the kernel at kPhases fractional offsets for each of the
  // 2 * kHalfTaps taps (Kaiser window, beta 8.6).
  table_.resize(size_t(kPhases + 1) * 2 * kHalfTaps);
  for (int p = 0; p <= kPhases; ++p) {
    double frac = double(p) / kPhases;
    for (int k = 0; k < 2 * kHalfTaps; ++k) {
      double x = double(k - kHalfTaps + 1) - frac;
      table_[size_t(p) * 2 * kHalfTaps + size_t(k)] = Kernel(x);
    }
  }
  Reset();
}

float Resampler::Kernel(double x) const {
  double half = double(kHalfTaps);
  if (std::fabs(x) >= half) return 0.f;
  double arg = kPi * x * cutoff_;
  double sinc = std::fabs(x) < 1e-9 ? 1.0 : std::sin(arg) / arg;
  double r = x / half;
  double window = BesselI0(8.6 * std::sqrt(1 - r * r)) / BesselI0(8.6);
  return float(cutoff_ * sinc * window);
}

void Resampler::Reset() {
  // kHalfTaps - 1 frames of silence in front, so output 0 lines up with input
  // 0 and the filter has its full left context.
  buffer_.assign(size_t(kHalfTaps - 1) * size_t(channels_), 0.f);
  pos_ = double(kHalfTaps - 1);
}

void Resampler::Process(const float* in, size_t frames,
                        std::vector<float>* out) {
  if (passthrough()) {
    out->insert(out->end(), in, in + frames * size_t(channels_));
    return;
  }
  buffer_.insert(buffer_.end(), in, in + frames * size_t(channels_));
  Run(out);
}

void Resampler::Drain(std::vector<float>* out) {
  if (passthrough()) return;
  buffer_.insert(buffer_.end(), size_t(kHalfTaps) * size_t(channels_), 0.f);
  Run(out);
  Reset();
}

void Resampler::Run(std::vector<float>* out) {
  const size_t ch = size_t(channels_);
  const size_t frames = buffer_.size() / ch;
  for (;;) {
    double base = std::floor(pos_);
    size_t center = size_t(base);
    // Taps cover center - kHalfTaps + 1 .. center + kHalfTaps.
    if (center + kHalfTaps >= frames) break;
    double frac = pos_ - base;
    double phase = frac * kPhases;
    int p0 = int(phase);
    float mix = float(phase - p0);
    const float* t0 = &table_[size_t(p0) * 2 * kHalfTaps];
    const float* t1 = t0 + 2 * kHalfTaps;
    const float* src = &buffer_[(center + 1 - kHalfTaps) * ch];
    for (size_t c = 0; c < ch; ++c) {
      float acc = 0.f;
      for (int k = 0; k < 2 * kHalfTaps; ++k) {
        float w = t0[k] + (t1[k] - t0[k]) * mix;
        acc += w * src[size_t(k) * ch + c];
      }
      out->push_back(acc);
    }
    pos_ += step_;
  }
  // Keep only what the next call still needs.
  double base = std::floor(pos_);
  size_t keep_from = base > double(kHalfTaps - 1)
                         ? size_t(base) - size_t(kHalfTaps - 1)
                         : 0;
  if (keep_from > frames) keep_from = frames;
  if (keep_from > 0) {
    buffer_.erase(buffer_.begin(), buffer_.begin() + long(keep_from * ch));
    pos_ -= double(keep_from);
  }
}

}  // namespace rooted_codec
