// Fragmented MP4 (ISO BMFF / CMAF) demuxer for the H.264/AAC compatibility
// path (docs/MEDIA-CODECS-PLAN.md §3.3). Portable C++17, no Windows or CEF
// dependencies: it is compiled into rooted_codec_host.exe and into the Linux
// offline tests (app/tests/codec_core_offline.*).
//
// Input comes from arbitrary websites (whatever their player passes to
// SourceBuffer.appendBuffer), so every read is bounds-checked and every size
// is capped. Bytes may arrive in any split (MSE allows partial boxes, and
// low-latency players append small CMAF chunks), so the demuxer buffers
// incomplete top-level boxes until they are complete.
#ifndef ROOTED_CODEC_FMP4_H_
#define ROOTED_CODEC_FMP4_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rooted_codec {

enum class TrackKind { kUnknown, kVideo, kAudio };

enum class CodecId {
  kUnknown,
  kH264,  // avc1 / avc3
  kHevc,  // hvc1 / hev1
  kAac,   // mp4a + esds object type 0x40 / 0x66 / 0x67 / 0x68
  kMp3,   // mp4a + esds object type 0x69 / 0x6B
  kAc3,   // ac-3
  kEac3,  // ec-3
  kOpus,  // Opus
  kFlac,  // fLaC
  kVp9,   // vp09
  kAv1,   // av01
};

const char* CodecName(CodecId codec);

struct TrackInfo {
  uint32_t track_id = 0;
  TrackKind kind = TrackKind::kUnknown;
  CodecId codec = CodecId::kUnknown;
  std::string fourcc;            // sample entry type, e.g. "avc1"
  bool encrypted = false;        // encv / enca (EME): out of scope
  uint32_t timescale = 0;        // mdhd
  int64_t edit_media_time = -1;  // first elst entry media_time, -1 = none
  // Video.
  uint16_t width = 0;
  uint16_t height = 0;
  uint8_t nal_length_size = 0;   // H.264 / HEVC length prefix size (1, 2, 4)
  // Audio.
  uint16_t channels = 0;
  uint32_t sample_rate = 0;
  uint8_t aac_object_type = 0;   // AudioSpecificConfig audioObjectType
  uint8_t esds_object_type = 0;  // DecoderConfigDescriptor objectTypeIndication
  // avcC / hvcC payload, AudioSpecificConfig, dac3 / dec3 payload.
  std::vector<uint8_t> codec_config;
  // trex defaults.
  uint32_t default_sample_duration = 0;
  uint32_t default_sample_size = 0;
  uint32_t default_sample_flags = 0;
};

struct InitSegment {
  std::vector<TrackInfo> tracks;
  const TrackInfo* Find(uint32_t track_id) const;
  const TrackInfo* FirstOfKind(TrackKind kind) const;
};

struct Sample {
  uint32_t track_id = 0;
  int64_t dts = 0;        // in the track timescale
  int64_t pts = 0;        // dts + composition offset
  uint32_t duration = 0;  // in the track timescale
  bool keyframe = false;  // sync sample per sample flags
  std::vector<uint8_t> data;
};

class Fmp4Demuxer {
 public:
  // Hard limits for untrusted input.
  static constexpr uint64_t kMaxBoxSize = 64ull * 1024 * 1024;
  static constexpr uint32_t kMaxSamplesPerFragment = 1u << 16;
  static constexpr size_t kMaxTracks = 16;

  // Feeds the next bytes of the stream. Returns false on a fatal parse error
  // (see error()); after that every call fails until Reset().
  bool Append(const uint8_t* data, size_t size);

  // MSE resetParserState() / abort(): drops buffered partial data and a moof
  // still waiting for its mdat. Keeps the init segment and track timelines.
  void ResetParserState();
  // Forgets everything, including the init segment.
  void Reset();

  bool has_init() const { return has_init_; }
  const InitSegment& init() const { return init_; }
  // True once after every new init segment (also changeType / quality switch).
  bool TakeInitChanged();
  // Samples completed so far, in stream order; clears the internal list.
  std::vector<Sample> TakeSamples();

  bool failed() const { return !error_.empty(); }
  const std::string& error() const { return error_; }
  // Bytes currently buffered while waiting for the rest of a box.
  size_t buffered_bytes() const { return pending_.size(); }

 private:
  struct RunSample {
    uint32_t track_id;
    int64_t dts;
    int64_t pts;
    uint32_t duration;
    bool keyframe;
    uint64_t offset;  // relative to the first byte of the moof box
    uint32_t size;
  };
  struct TrackTimeline {
    uint32_t track_id;
    int64_t next_dts;
  };

  bool Fail(const std::string& message);
  bool ParseTopLevelBox(const uint8_t* box, size_t size, uint32_t type,
                        size_t header_size);
  bool ParseMoov(const uint8_t* body, size_t size);
  bool ParseMoof(const uint8_t* box, size_t size, size_t header_size);
  bool ResolveMdat(size_t size, const uint8_t* box, size_t header_size);
  int64_t* NextDts(uint32_t track_id);

  std::vector<uint8_t> pending_;
  InitSegment init_;
  bool has_init_ = false;
  bool init_changed_ = false;
  std::vector<Sample> ready_;
  std::vector<RunSample> run_samples_;
  bool moof_open_ = false;
  uint64_t bytes_since_moof_ = 0;  // moof size plus boxes seen after it
  std::vector<TrackTimeline> timelines_;
  std::string error_;
};

}  // namespace rooted_codec

#endif  // ROOTED_CODEC_FMP4_H_
