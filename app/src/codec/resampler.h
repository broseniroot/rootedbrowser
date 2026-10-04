// Streaming windowed-sinc resampler (docs/MEDIA-CODECS-PLAN.md §9 step 3):
// 44.1 / 22.05 / ... kHz AAC -> 48 kHz Opus. One instance per session, so the
// filter state carries across appends and segment boundaries do not click.
// Portable C++17 without dependencies (replaces the Windows DSP / speexdsp
// options of the plan: same quality class, testable on Linux).
#ifndef ROOTED_CODEC_RESAMPLER_H_
#define ROOTED_CODEC_RESAMPLER_H_

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rooted_codec {

class Resampler {
 public:
  Resampler(int input_rate, int output_rate, int channels);

  // Appends resampled interleaved frames to |out|. Output sample n is the
  // input signal at time n / output_rate (no added delay).
  void Process(const float* in, size_t frames, std::vector<float>* out);
  // End of stream: pushes out the tail held for the filter look-ahead.
  void Drain(std::vector<float>* out);
  void Reset();

  int input_rate() const { return in_rate_; }
  int output_rate() const { return out_rate_; }
  bool passthrough() const { return in_rate_ == out_rate_; }

 private:
  static constexpr int kHalfTaps = 16;
  static constexpr int kPhases = 256;

  float Kernel(double x) const;
  void Run(std::vector<float>* out);

  int in_rate_, out_rate_, channels_;
  double step_;    // input samples per output sample
  double cutoff_;  // normalized to the input Nyquist
  std::vector<float> table_;   // (kPhases + 1) * 2 * kHalfTaps
  std::vector<float> buffer_;  // interleaved input history
  double pos_ = 0;             // next output position, in buffer frames
};

}  // namespace rooted_codec

#endif  // ROOTED_CODEC_RESAMPLER_H_
