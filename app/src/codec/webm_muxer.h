// Minimal WebM writer for Media Source Extensions
// (docs/MEDIA-CODECS-PLAN.md §3.3). One muxer per track: the shim splits a
// combined H.264+AAC SourceBuffer into a video-only and an audio-only real
// SourceBuffer, so every output stream carries exactly one track.
//
// InitSegment() = EBML header + Segment (unknown size) + Info + Tracks.
// MediaSegment() = one or more complete Clusters. The last frame of every
// cluster is written as a BlockGroup with BlockDuration, so the browser does
// not have to guess its duration and no gaps appear between appends.
// Portable C++17.
#ifndef ROOTED_CODEC_WEBM_MUXER_H_
#define ROOTED_CODEC_WEBM_MUXER_H_

#include <cstdint>
#include <climits>
#include <string>
#include <vector>

namespace rooted_codec {

struct WebmTrackConfig {
  enum class Type { kVideo, kAudio };
  Type type = Type::kVideo;
  std::string codec_id = "V_VP8";  // V_VP8, V_VP9, V_AV1, A_OPUS
  // Video.
  uint32_t width = 0;
  uint32_t height = 0;
  // Audio.
  double sample_rate = 48000.0;
  uint32_t channels = 2;
  std::vector<uint8_t> codec_private;  // OpusHead for A_OPUS
  uint64_t codec_delay_ns = 0;         // Opus pre-skip in nanoseconds
  uint64_t seek_preroll_ns = 0;        // 80 ms for Opus
};

struct WebmFrame {
  int64_t timestamp_ns = 0;  // presentation time; >= 0, never backwards
  uint64_t duration_ns = 0;
  bool keyframe = false;
  // Opus end trimming (Matroska DiscardPadding), 0 = none. Such frames are
  // written as BlockGroups.
  int64_t discard_padding_ns = 0;
  std::vector<uint8_t> data;
};

class WebmMuxer {
 public:
  explicit WebmMuxer(WebmTrackConfig config);

  std::vector<uint8_t> InitSegment() const;
  // Empty output for an empty frame list. Starts a new cluster at every
  // keyframe and whenever the 16-bit relative block timecode would overflow.
  // Returns false (and leaves |out| untouched) if a timestamp is negative or
  // goes backwards.
  bool MediaSegment(const std::vector<WebmFrame>& frames,
                    std::vector<uint8_t>* out);

  static constexpr uint64_t kTimecodeScaleNs = 1000000;  // 1 ms ticks

 private:
  WebmTrackConfig config_;
  int64_t last_timestamp_ns_ = INT64_MIN;
};

// RFC 7845 §5.1 identification header for A_OPUS CodecPrivate.
std::vector<uint8_t> BuildOpusHead(uint8_t channels, uint16_t pre_skip,
                                   uint32_t input_sample_rate);

}  // namespace rooted_codec

#endif  // ROOTED_CODEC_WEBM_MUXER_H_
