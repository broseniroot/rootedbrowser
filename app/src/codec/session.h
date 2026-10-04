// Transcoding session = one virtual SourceBuffer of a page
// (docs/MEDIA-CODECS-PLAN.md §3.3, §9 step 4).
//
//   bytes from appendBuffer -> Fmp4Demuxer -> samples -> MF decoder
//     -> frames -> VP9 / Opus encoder -> WebmMuxer -> WebM per track
//
// The session keeps its state across appends: one demuxer, one decoder and
// one encoder per track for the whole session. Output time = input time
// (pts of the MP4 sample, minus the edit list offset), so buffered ranges,
// seeking and timestampOffset of the real SourceBuffers match what the
// player expects. Video keyframes are placed only where the input has an
// IDR / IRAP. Portable C++17: the platform decoders come in through a
// DecoderFactory.
#ifndef ROOTED_CODEC_SESSION_H_
#define ROOTED_CODEC_SESSION_H_

#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "codec/fmp4.h"
#include "codec/media_types.h"
#include "codec/opus_encoder.h"
#include "codec/webm_muxer.h"

namespace rooted_codec {

struct SessionOptions {
  VideoCodecChoice video_codec = VideoCodecChoice::kVp9;
  int video_bitrate_kbps = 0;   // 0 = follow the source (factor below)
  double bitrate_factor = 1.75; // VP9 realtime vs H.264 High (§3.3)
  int audio_bitrate_bps = 0;    // 0 = 160 kbit/s stereo, 96 kbit/s mono
  size_t max_append_bytes = 16u << 20;
};

struct TrackOutput {
  uint32_t track_id = 0;  // id of the source MP4 track
  bool video = false;
  std::string mime;       // video/webm; codecs="vp9" ...
  std::vector<uint8_t> init;   // non-empty when a (new) init segment is due
  std::vector<uint8_t> media;  // complete clusters, may be empty
};

struct AppendResult {
  std::vector<TrackOutput> tracks;  // only tracks with output
  bool slow = false;     // transcoding is slower than real time
  bool gpu = false;      // video decoded on the GPU (D3D11 / DXVA)
  std::string error;     // set when Append / EndOfStream returned false
};

struct SessionTrackSummary {
  uint32_t track_id = 0;
  bool video = false;
  std::string source_codec;  // h264, aac, ...
  std::string mime;          // output type for the real SourceBuffer
  int width = 0, height = 0, channels = 0, sample_rate = 0;
};

class Session {
 public:
  Session(DecoderFactory factory, SessionOptions options);
  ~Session();

  // Any bytes the player passed to appendBuffer (not necessarily whole
  // boxes). Fails with error "codec-unavailable" / "codec-unsupported" /
  // "limit" / "parse: ..." / decoder or encoder errors.
  bool Append(const uint8_t* data, size_t size, AppendResult* out);
  // Samples from a progressive MP4 (mp4_file.h) after its moov went through
  // Append.
  bool PushSamples(std::vector<Sample> samples, AppendResult* out);
  // MediaSource.endOfStream(): drains decoders and encoders.
  bool EndOfStream(AppendResult* out);
  // abort(), timestampOffset / appendWindow / mode change, changeType(),
  // seek: drops partial data and everything buffered in the codecs.
  void Reset();

  bool has_init() const { return demuxer_.has_init(); }
  std::vector<SessionTrackSummary> Tracks() const;
  bool failed() const { return !error_.empty(); }
  // True when the video track is decoded on the GPU right now.
  bool UsesGpu() const;
  const std::string& error() const { return error_; }

 private:
  struct Track;

  bool Fail(AppendResult* out, const std::string& error);
  bool ConfigureTracks(AppendResult* out);
  bool ProcessSamples(std::vector<Sample>& samples, AppendResult* out);
  bool FeedVideo(Track& t, const Sample& s, std::vector<EncodedFrame>* enc,
                 AppendResult* out);
  bool FeedAudio(Track& t, const Sample& s, std::vector<EncodedFrame>* enc,
                 AppendResult* out);
  bool EncodeVideo(Track& t, std::vector<VideoFrame>& frames,
                   std::vector<EncodedFrame>* enc, AppendResult* out);
  bool EncodeAudio(Track& t, std::vector<AudioFrame>& frames,
                   std::vector<EncodedFrame>* enc, AppendResult* out);
  bool Emit(Track& t, std::vector<EncodedFrame>& enc, AppendResult* out);
  void Discontinuity(Track& t, int64_t dts);
  TrackOutput& OutputFor(Track& t, AppendResult* out);
  int64_t ToTicks(const Track& t, int64_t media_time) const;
  void UpdateSlow(double media_seconds, double wall_seconds, AppendResult* out);

  DecoderFactory factory_;
  SessionOptions options_;
  Fmp4Demuxer demuxer_;
  std::vector<std::unique_ptr<Track>> tracks_;
  std::string error_;
  double load_ = 0;  // smoothed wall time / media time
};

}  // namespace rooted_codec

#endif  // ROOTED_CODEC_SESSION_H_
