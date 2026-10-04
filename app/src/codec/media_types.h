// Raw media frames and the decoder / encoder interfaces of the transcoding
// pipeline (docs/MEDIA-CODECS-PLAN.md §9, steps 2-4). Portable C++17: the
// Windows implementations live in mf_decoder.cc, the encoders in
// vpx_encoder.cc / opus_encoder.cc, and the Linux offline tests plug in
// synthetic decoders through the same interfaces.
#ifndef ROOTED_CODEC_MEDIA_TYPES_H_
#define ROOTED_CODEC_MEDIA_TYPES_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "codec/fmp4.h"

namespace rooted_codec {

// Media Foundation counts time in 100 ns units; the pipeline does too.
constexpr int64_t kTicksPerSecond = 10000000;

// Scales |value| * |num| / |den| without overflowing int64 for any value an
// MP4 timescale can produce (splits into quotient and remainder).
inline int64_t Rescale(int64_t value, int64_t num, int64_t den) {
  if (den <= 0) return 0;
  int64_t q = value / den;
  int64_t r = value % den;
  return q * num + (r * num) / den;
}

// One decoded picture in NV12 (Y plane, then interleaved UV), tightly packed:
// stride == width, chroma rows = (height + 1) / 2.
struct VideoFrame {
  int64_t pts = 0;       // 100 ns
  int64_t duration = 0;  // 100 ns, 0 = unknown
  int width = 0;
  int height = 0;
  std::vector<uint8_t> nv12;
};

// Decoded audio, interleaved float in [-1, 1].
struct AudioFrame {
  int64_t pts = 0;  // 100 ns, -1 = continues the previous frame
  int sample_rate = 0;
  int channels = 0;
  std::vector<float> pcm;  // frames * channels
  size_t frames() const { return channels ? pcm.size() / size_t(channels) : 0; }
};

// Compressed input for a decoder: one MP4 sample, already in the byte format
// the decoder expects (Annex B for H.264 / HEVC, raw frames for audio).
struct DecoderInput {
  int64_t pts = 0;       // 100 ns
  int64_t duration = 0;  // 100 ns
  bool keyframe = false;
  std::vector<uint8_t> data;
};

class VideoDecoder {
 public:
  virtual ~VideoDecoder() = default;
  // |track| comes from the init segment. Returns false with |error| set to
  // "codec-unavailable" when Windows has no decoder for it.
  virtual bool Configure(const TrackInfo& track, std::string* error) = 0;
  // Zero or more frames, in presentation order.
  virtual bool Decode(const DecoderInput& input, std::vector<VideoFrame>* out,
                      std::string* error) = 0;
  // Drops everything buffered (seek / abort).
  virtual void Flush() = 0;
  // End of stream: returns the frames still held for reordering.
  virtual bool Drain(std::vector<VideoFrame>* out, std::string* error) = 0;
  // True while frames come from the GPU decoder (D3D11 / DXVA).
  virtual bool hardware() const { return false; }
};

class AudioDecoder {
 public:
  virtual ~AudioDecoder() = default;
  virtual bool Configure(const TrackInfo& track, std::string* error) = 0;
  virtual bool Decode(const DecoderInput& input, std::vector<AudioFrame>* out,
                      std::string* error) = 0;
  virtual void Flush() = 0;
  virtual bool Drain(std::vector<AudioFrame>* out, std::string* error) = 0;
};

struct EncodedFrame {
  int64_t pts = 0;       // 100 ns
  int64_t duration = 0;  // 100 ns
  bool keyframe = false;
  int64_t discard_padding = 0;  // 100 ns (Opus end trimming)
  std::vector<uint8_t> data;
};

class VideoEncoder {
 public:
  virtual ~VideoEncoder() = default;
  virtual bool Configure(int width, int height, double fps, int bitrate_kbps,
                         std::string* error) = 0;
  virtual bool SetBitrate(int bitrate_kbps) = 0;
  // One input frame -> zero or more packets (one with lag 0).
  virtual bool Encode(const VideoFrame& frame, bool force_keyframe,
                      std::vector<EncodedFrame>* out, std::string* error) = 0;
  virtual bool Flush(std::vector<EncodedFrame>* out, std::string* error) = 0;
  virtual const char* WebmCodecId() const = 0;  // "V_VP9" / "V_VP8"
  virtual const char* MimeCodec() const = 0;    // "vp9" / "vp8"
};

// Factories. The Windows build links mf_decoder.cc; tests link their own.
struct DecoderFactory {
  std::unique_ptr<VideoDecoder> (*video)(CodecId codec) = nullptr;
  std::unique_ptr<AudioDecoder> (*audio)(CodecId codec) = nullptr;
};

enum class VideoCodecChoice { kVp9, kVp8 };
std::unique_ptr<VideoEncoder> CreateVpxEncoder(VideoCodecChoice codec);

}  // namespace rooted_codec

#endif  // ROOTED_CODEC_MEDIA_TYPES_H_
