// Continuous Opus encoder for one audio track of a session
// (docs/MEDIA-CODECS-PLAN.md §3.3, §9 step 3). One encoder and one
// resampler for the whole session; output timestamps come from a sample
// counter anchored at the first input timestamp, not from the input
// segments, so 1024-sample AAC frames and 20 ms Opus frames never leave
// gaps or clicks at segment boundaries. Portable C++17 over libopus.
#ifndef ROOTED_CODEC_OPUS_ENCODER_H_
#define ROOTED_CODEC_OPUS_ENCODER_H_

#include <memory>
#include <string>
#include <vector>

#include "codec/media_types.h"
#include "codec/resampler.h"

struct OpusEncoder;

namespace rooted_codec {

class OpusStreamEncoder {
 public:
  static constexpr int kRate = 48000;
  static constexpr int kFrame = 960;  // 20 ms

  OpusStreamEncoder();
  ~OpusStreamEncoder();
  OpusStreamEncoder(const OpusStreamEncoder&) = delete;
  OpusStreamEncoder& operator=(const OpusStreamEncoder&) = delete;

  // |input_channels| > 2 is downmixed to stereo (WAVE order FL FR FC LFE BL
  // BR ...); output is mono or stereo.
  bool Configure(int input_rate, int input_channels, int bitrate_bps,
                 std::string* error);
  int output_channels() const { return out_channels_; }
  int pre_skip() const { return pre_skip_; }  // 48 kHz samples
  // OpusHead for the WebM CodecPrivate.
  std::vector<uint8_t> OpusHead() const;
  uint64_t codec_delay_ns() const;

  // Input timestamps are only used to anchor the stream (first frame after
  // Configure / Reset) and to detect real discontinuities (> 200 ms off the
  // running clock), which restart the stream.
  bool Encode(const AudioFrame& frame, std::vector<EncodedFrame>* out,
              std::string* error);
  // End of stream: flushes the look-ahead, last packet carries
  // DiscardPadding.
  bool Drain(std::vector<EncodedFrame>* out, std::string* error);
  // Seek / abort: forgets buffered audio and the anchor.
  void Reset();

 private:
  bool EncodeReady(std::vector<EncodedFrame>* out, std::string* error);
  void Downmix(const AudioFrame& frame, std::vector<float>* out) const;
  int64_t InputClock() const;  // 100 ns, where the next input sample sits

  OpusEncoder* enc_ = nullptr;
  std::unique_ptr<Resampler> resampler_;
  int in_rate_ = 0, in_channels_ = 0, out_channels_ = 0, pre_skip_ = 0;
  bool anchored_ = false;
  int64_t anchor_ = 0;           // 100 ns
  int64_t packets_ = 0;          // packets emitted since the anchor
  int64_t input_frames_ = 0;     // input-rate frames consumed since anchor
  std::vector<float> fifo_;      // 48 kHz interleaved, not yet encoded
  std::vector<float> scratch_;
};

}  // namespace rooted_codec

#endif  // ROOTED_CODEC_OPUS_ENCODER_H_
