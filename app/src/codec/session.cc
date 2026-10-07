// See session.h.
#include "codec/session.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "codec/nal.h"

namespace rooted_codec {

struct Session::Track {
  TrackInfo info;
  bool video = false;
  std::unique_ptr<VideoDecoder> vdec;
  std::unique_ptr<AudioDecoder> adec;
  std::unique_ptr<VideoEncoder> venc;
  std::unique_ptr<OpusStreamEncoder> aenc;
  std::unique_ptr<WebmMuxer> mux;
  WebmTrackConfig mux_config;
  bool init_pending = false;  // a WebM init segment must precede media
  std::vector<uint8_t> param_sets;  // Annex B SPS / PPS (VPS)
  bool need_params = true;
  std::deque<int64_t> idr_pts;  // input IDR times not yet seen on output
  int64_t last_out_pts = INT64_MIN;
  int64_t last_in_dts = INT64_MIN;  // ticks; backwards = new timeline
  int enc_width = 0, enc_height = 0;
  double fps = 30;
  // Source bitrate estimate (bytes / duration over ~2 s windows).
  int64_t window_bytes = 0;
  int64_t window_ticks = 0;
  int target_kbps = 0;
  int out_rate = 0, out_channels = 0;
};

namespace {

bool IsSupportedVideo(CodecId c) {
  return c == CodecId::kH264 || c == CodecId::kHevc;
}
bool IsSupportedAudio(CodecId c) {
  return c == CodecId::kAac || c == CodecId::kAc3 || c == CodecId::kEac3;
}

int GuessKbps(int w, int h, double fps) {
  // ~0.07 bit per pixel for VP9 realtime at typical streaming quality.
  double kbps = double(w) * h * fps * 0.07 / 1000.0;
  return int(std::min(40000.0, std::max(300.0, kbps)));
}

}  // namespace

Session::Session(DecoderFactory factory, SessionOptions options)
    : factory_(factory), options_(options) {}

Session::~Session() = default;

bool Session::Fail(AppendResult* out, const std::string& error) {
  if (error_.empty()) error_ = error;
  if (out) out->error = error_;
  return false;
}

int64_t Session::ToTicks(const Track& t, int64_t media_time) const {
  int64_t shifted = media_time;
  if (t.info.edit_media_time > 0) shifted -= t.info.edit_media_time;
  return Rescale(shifted, kTicksPerSecond, int64_t(t.info.timescale));
}

std::vector<SessionTrackSummary> Session::Tracks() const {
  std::vector<SessionTrackSummary> list;
  for (const auto& t : tracks_) {
    SessionTrackSummary s;
    s.track_id = t->info.track_id;
    s.video = t->video;
    s.source_codec = CodecName(t->info.codec);
    s.mime = t->video ? std::string("video/webm; codecs=\"") +
                            (options_.video_codec == VideoCodecChoice::kVp9
                                 ? "vp9"
                                 : "vp8") +
                            "\""
                      : "audio/webm; codecs=\"opus\"";
    s.width = t->video ? (t->enc_width ? t->enc_width : t->info.width) : 0;
    s.height = t->video ? (t->enc_height ? t->enc_height : t->info.height) : 0;
    s.channels = t->video ? 0 : (t->out_channels ? t->out_channels
                                                 : (t->info.channels == 1 ? 1 : 2));
    s.sample_rate = t->video ? 0 : 48000;
    list.push_back(s);
  }
  return list;
}

bool Session::ConfigureTracks(AppendResult* out) {
  const InitSegment& init = demuxer_.init();
  const TrackInfo* v = init.FirstOfKind(TrackKind::kVideo);
  const TrackInfo* a = init.FirstOfKind(TrackKind::kAudio);
  if (!v && !a) return Fail(out, "codec-unsupported: no audio or video track");
  std::vector<std::unique_ptr<Track>> next;
  for (const TrackInfo* info : {v, a}) {
    if (!info) continue;
    if (info->encrypted) return Fail(out, "codec-unsupported: encrypted");
    bool video = info->kind == TrackKind::kVideo;
    if (video ? !IsSupportedVideo(info->codec) : !IsSupportedAudio(info->codec)) {
      return Fail(out, std::string("codec-unsupported: ") +
                           CodecName(info->codec));
    }
    // Same kind and codec as before (quality switch, new SPS): keep the
    // decoder and encoder running, only refresh the parameters.
    std::unique_ptr<Track> track;
    for (auto& old : tracks_) {
      if (old && old->video == video && old->info.codec == info->codec) {
        track = std::move(old);
        break;
      }
    }
    if (!track) {
      track.reset(new Track());
      track->video = video;
      std::string error;
      if (video) {
        if (!factory_.video) return Fail(out, "codec-unavailable");
        track->vdec = factory_.video(info->codec);
        if (!track->vdec || !track->vdec->Configure(*info, &error)) {
          return Fail(out, error.empty() ? "codec-unavailable" : error);
        }
        track->venc = CreateVpxEncoder(options_.video_codec);
      } else {
        if (!factory_.audio) return Fail(out, "codec-unavailable");
        track->adec = factory_.audio(info->codec);
        if (!track->adec || !track->adec->Configure(*info, &error)) {
          return Fail(out, error.empty() ? "codec-unavailable" : error);
        }
        track->aenc.reset(new OpusStreamEncoder());
      }
    }
    track->info = *info;
    if (video) {
      track->param_sets.clear();
      if (info->codec == CodecId::kH264 && !info->codec_config.empty()) {
        AvcConfigToAnnexB(info->codec_config, &track->param_sets);
      } else if (info->codec == CodecId::kHevc && !info->codec_config.empty()) {
        HevcConfigToAnnexB(info->codec_config, &track->param_sets);
      }
      track->need_params = true;
    }
    next.push_back(std::move(track));
  }
  tracks_ = std::move(next);
  return true;
}

bool Session::Append(const uint8_t* data, size_t size, AppendResult* out) {
  out->error.clear();
  if (failed()) return Fail(out, error_);
  if (size > options_.max_append_bytes) return Fail(out, "limit: append too large");
  auto start = std::chrono::steady_clock::now();
  if (!demuxer_.Append(data, size)) {
    return Fail(out, "parse: " + demuxer_.error());
  }
  if (demuxer_.TakeInitChanged() && !ConfigureTracks(out)) return false;
  std::vector<Sample> samples = demuxer_.TakeSamples();
  double media = 0;
  for (const Sample& s : samples) {
    const TrackInfo* info = demuxer_.init().Find(s.track_id);
    if (info && info->kind == TrackKind::kVideo && info->timescale) {
      media += double(s.duration) / info->timescale;
    }
  }
  if (!ProcessSamples(samples, out)) return false;
  out->gpu = UsesGpu();
  double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                              start).count();
  UpdateSlow(media, wall, out);
  return true;
}

bool Session::PushSamples(std::vector<Sample> samples, AppendResult* out) {
  out->error.clear();
  if (failed()) return Fail(out, error_);
  if (!demuxer_.has_init()) return Fail(out, "parse: samples before init");
  return ProcessSamples(samples, out);
}

void Session::UpdateSlow(double media_seconds, double wall_seconds,
                         AppendResult* out) {
  if (media_seconds <= 0) {
    out->slow = load_ > 0.85;
    return;
  }
  double ratio = wall_seconds / media_seconds;
  load_ = load_ == 0 ? ratio : load_ * 0.8 + ratio * 0.2;
  out->slow = load_ > 0.85;
}

bool Session::ProcessSamples(std::vector<Sample>& samples, AppendResult* out) {
  // Per-track output gathered in order; one MediaSegment per track.
  std::vector<std::vector<EncodedFrame>> encoded(tracks_.size());
  for (const Sample& s : samples) {
    for (size_t i = 0; i < tracks_.size(); ++i) {
      Track& t = *tracks_[i];
      if (t.info.track_id != s.track_id) continue;
      // MSE allows appending an earlier time range without abort() or a new
      // timestampOffset (seek back; Twitch restarts its timeline at 0 after a
      // long pause on a live stream). The decoders, encoders and the WebM
      // muxer need monotonic time, so start a fresh timeline for the track.
      const int64_t dts = ToTicks(t, s.dts);
      if (t.last_in_dts != INT64_MIN && dts < t.last_in_dts) {
        if (!Emit(t, encoded[i], out)) return false;
        Discontinuity(t, dts);
      }
      t.last_in_dts = dts;
      bool ok = t.video ? FeedVideo(t, s, &encoded[i], out)
                        : FeedAudio(t, s, &encoded[i], out);
      if (!ok) return Fail(out, error_);
    }
  }
  for (size_t i = 0; i < tracks_.size(); ++i) {
    if (!Emit(*tracks_[i], encoded[i], out)) return false;
  }
  return true;
}

bool Session::FeedVideo(Track& t, const Sample& s,
                        std::vector<EncodedFrame>* enc, AppendResult* out) {
  DecoderInput in;
  in.pts = ToTicks(t, s.pts);
  in.duration = Rescale(s.duration, kTicksPerSecond, t.info.timescale);
  bool irap = t.info.codec == CodecId::kHevc
                  ? HevcSampleHasIrap(s.data.data(), s.data.size(),
                                      t.info.nal_length_size)
                  : H264SampleHasIdr(s.data.data(), s.data.size(),
                                     t.info.nal_length_size);
  in.keyframe = s.keyframe || irap;
  if (t.need_params || irap) {
    in.data = t.param_sets;  // also before every IDR: survives decoder flush
    t.need_params = false;
  }
  if (!LengthPrefixedToAnnexB(s.data.data(), s.data.size(),
                              t.info.nal_length_size, &in.data)) {
    return Fail(nullptr, "parse: bad NAL length prefix");
  }
  if (irap) t.idr_pts.push_back(in.pts);
  if (in.duration > 0 && in.duration < kTicksPerSecond) {
    t.fps = 0.9 * t.fps + 0.1 * (double(kTicksPerSecond) / in.duration);
    if (t.window_ticks == 0 && t.enc_width == 0) {
      t.fps = double(kTicksPerSecond) / in.duration;  // first sample
    }
  }
  t.window_bytes += int64_t(s.data.size());
  t.window_ticks += in.duration;
  if (t.window_ticks >= 2 * kTicksPerSecond) {
    double kbps = double(t.window_bytes) * 8 / 1000 /
                  (double(t.window_ticks) / kTicksPerSecond);
    int target = options_.video_bitrate_kbps > 0
                     ? options_.video_bitrate_kbps
                     : int(std::min(40000.0, std::max(300.0, kbps * options_.bitrate_factor)));
    t.target_kbps = t.target_kbps ? (t.target_kbps * 2 + target) / 3 : target;
    if (t.enc_width) t.venc->SetBitrate(t.target_kbps);
    t.window_bytes = 0;
    t.window_ticks = 0;
  }
  std::vector<VideoFrame> frames;
  std::string error;
  if (!t.vdec->Decode(in, &frames, &error)) {
    return Fail(nullptr, error.empty() ? "decode-failed" : error);
  }
  return EncodeVideo(t, frames, enc, out);
}

bool Session::EncodeVideo(Track& t, std::vector<VideoFrame>& frames,
                          std::vector<EncodedFrame>* enc, AppendResult* out) {
  std::string error;
  for (VideoFrame& f : frames) {
    if (f.pts < 0 || f.pts <= t.last_out_pts) {
      // Before the presentation start (edit list) or out of order: the
      // decoder already reorders, so this only happens on broken input.
      while (!t.idr_pts.empty() && t.idr_pts.front() <= f.pts) t.idr_pts.pop_front();
      continue;
    }
    bool key = false;
    while (!t.idr_pts.empty() && t.idr_pts.front() <= f.pts) {
      if (t.idr_pts.front() == f.pts) key = true;
      t.idr_pts.pop_front();
    }
    // A hole in the output (decoder dropped a broken frame, source with a
    // missing sample) makes MSE skip everything up to the next keyframe:
    // put a keyframe right after the hole instead.
    int64_t nominal = int64_t(kTicksPerSecond / t.fps);
    if (t.last_out_pts != INT64_MIN && f.pts - t.last_out_pts > nominal * 3 / 2 + 1) {
      key = true;
      static const bool debug = std::getenv("ROOTED_CODEC_DEBUG") != nullptr;
      if (debug) {
        std::fprintf(stderr, "session: hole %.4f s -> %.4f s (frame %.4f s), keyframe\n",
                     double(t.last_out_pts) / kTicksPerSecond,
                     double(f.pts) / kTicksPerSecond, double(nominal) / kTicksPerSecond);
      }
    }
    if (f.width != t.enc_width || f.height != t.enc_height) {
      // First frame or resolution change (quality switch): new encoder, new
      // WebM init segment, first frame is a keyframe.
      if (t.enc_width) {
        if (!t.venc->Flush(enc, &error)) return Fail(nullptr, error);
        if (!Emit(t, *enc, out)) return false;
      }
      int kbps = options_.video_bitrate_kbps > 0
                     ? options_.video_bitrate_kbps
                     : (t.target_kbps ? t.target_kbps
                                      : GuessKbps(f.width, f.height, t.fps));
      if (!t.venc->Configure(f.width, f.height, t.fps, kbps, &error)) {
        return Fail(nullptr, error);
      }
      t.enc_width = f.width;
      t.enc_height = f.height;
      t.mux_config = WebmTrackConfig();
      t.mux_config.type = WebmTrackConfig::Type::kVideo;
      t.mux_config.codec_id = t.venc->WebmCodecId();
      t.mux_config.width = uint32_t(f.width);
      t.mux_config.height = uint32_t(f.height);
      t.init_pending = true;
      key = true;
    }
    if (f.duration <= 0) f.duration = int64_t(kTicksPerSecond / t.fps);
    if (!t.venc->Encode(f, key, enc, &error)) return Fail(nullptr, error);
    t.last_out_pts = f.pts;
  }
  return true;
}

bool Session::FeedAudio(Track& t, const Sample& s,
                        std::vector<EncodedFrame>* enc, AppendResult* out) {
  DecoderInput in;
  in.pts = ToTicks(t, s.pts);
  in.duration = Rescale(s.duration, kTicksPerSecond, t.info.timescale);
  in.keyframe = true;
  in.data = s.data;
  std::vector<AudioFrame> frames;
  std::string error;
  if (!t.adec->Decode(in, &frames, &error)) {
    return Fail(nullptr, error.empty() ? "decode-failed" : error);
  }
  return EncodeAudio(t, frames, enc, out);
}

bool Session::EncodeAudio(Track& t, std::vector<AudioFrame>& frames,
                          std::vector<EncodedFrame>* enc, AppendResult* out) {
  std::string error;
  for (AudioFrame& f : frames) {
    if (f.frames() == 0) continue;
    if (f.pts < 0) {
      // Priming before the presentation start: drop the leading part.
      size_t skip = size_t(Rescale(-f.pts, f.sample_rate, kTicksPerSecond));
      if (skip >= f.frames()) continue;
      f.pcm.erase(f.pcm.begin(), f.pcm.begin() + long(skip * size_t(f.channels)));
      f.pts = 0;
    }
    int want_channels = f.channels == 1 ? 1 : 2;
    if (t.out_rate != f.sample_rate || t.out_channels != want_channels) {
      // First frame or new decoded format (HE-AAC / PS reveal themselves
      // only in the decoder output).
      if (t.out_rate) {
        // Finish the old format with its own init segment first.
        if (!t.aenc->Drain(enc, &error)) return Fail(nullptr, error);
        if (!Emit(t, *enc, out)) return false;
      }
      if (!t.aenc->Configure(f.sample_rate, f.channels,
                             options_.audio_bitrate_bps, &error)) {
        return Fail(nullptr, error);
      }
      t.out_rate = f.sample_rate;
      t.out_channels = t.aenc->output_channels();
      t.mux_config = WebmTrackConfig();
      t.mux_config.type = WebmTrackConfig::Type::kAudio;
      t.mux_config.codec_id = "A_OPUS";
      t.mux_config.sample_rate = OpusStreamEncoder::kRate;
      t.mux_config.channels = uint32_t(t.out_channels);
      t.mux_config.codec_private = t.aenc->OpusHead();
      t.mux_config.codec_delay_ns = t.aenc->codec_delay_ns();
      t.mux_config.seek_preroll_ns = 80000000;
      t.init_pending = true;
    }
    if (!t.aenc->Encode(f, enc, &error)) return Fail(nullptr, error);
  }
  return true;
}

TrackOutput& Session::OutputFor(Track& t, AppendResult* out) {
  for (TrackOutput& o : out->tracks) {
    if (o.video == t.video) return o;
  }
  TrackOutput o;
  o.track_id = t.info.track_id;
  o.video = t.video;
  if (t.video) {
    o.mime = std::string("video/webm; codecs=\"") +
             (t.venc ? t.venc->MimeCodec() : "vp9") + "\"";
  } else {
    o.mime = "audio/webm; codecs=\"opus\"";
  }
  out->tracks.push_back(std::move(o));
  return out->tracks.back();
}

bool Session::Emit(Track& t, std::vector<EncodedFrame>& enc, AppendResult* out) {
  if (enc.empty()) return true;
  TrackOutput& o = OutputFor(t, out);
  if (t.init_pending || !t.mux) {
    // A format switch inside one append puts the second init segment inline
    // in |media|: MSE accepts init segments between media segments.
    t.mux.reset(new WebmMuxer(t.mux_config));
    std::vector<uint8_t> init = t.mux->InitSegment();
    if (o.media.empty() && o.init.empty()) {
      o.init = std::move(init);
    } else {
      o.media.insert(o.media.end(), init.begin(), init.end());
    }
    t.init_pending = false;
  }
  std::vector<WebmFrame> frames;
  frames.reserve(enc.size());
  for (EncodedFrame& e : enc) {
    WebmFrame w;
    w.timestamp_ns = e.pts * 100;
    w.duration_ns = uint64_t(std::max<int64_t>(0, e.duration)) * 100;
    w.keyframe = e.keyframe;
    w.discard_padding_ns = e.discard_padding * 100;
    w.data = std::move(e.data);
    frames.push_back(std::move(w));
  }
  enc.clear();
  if (!t.mux->MediaSegment(frames, &o.media)) {
    return Fail(out, "mux: timestamps went backwards");
  }
  return true;
}

bool Session::EndOfStream(AppendResult* out) {
  out->error.clear();
  if (failed()) return Fail(out, error_);
  std::string error;
  for (auto& tp : tracks_) {
    Track& t = *tp;
    std::vector<EncodedFrame> enc;
    if (t.video) {
      std::vector<VideoFrame> frames;
      if (!t.vdec->Drain(&frames, &error)) return Fail(out, error);
      if (!EncodeVideo(t, frames, &enc, out)) return Fail(out, error_);
      if (t.enc_width && !t.venc->Flush(&enc, &error)) return Fail(out, error);
    } else {
      std::vector<AudioFrame> frames;
      if (!t.adec->Drain(&frames, &error)) return Fail(out, error);
      if (!EncodeAudio(t, frames, &enc, out)) return Fail(out, error_);
      if (t.out_rate && !t.aenc->Drain(&enc, &error)) return Fail(out, error);
    }
    if (!Emit(t, enc, out)) return false;
  }
  return true;
}

bool Session::UsesGpu() const {
  for (const auto& t : tracks_) {
    if (t->video && t->vdec && t->vdec->hardware()) return true;
  }
  return false;
}

void Session::Discontinuity(Track& t, int64_t dts) {
  static const bool debug = std::getenv("ROOTED_CODEC_DEBUG") != nullptr;
  if (debug) {
    std::fprintf(stderr, "session: %s timeline went back %.3f s -> %.3f s, restart\n",
                 t.video ? "video" : "audio", double(t.last_in_dts) / kTicksPerSecond,
                 double(dts) / kTicksPerSecond);
  }
  // Frames of the old timeline still inside the decoder are dropped.
  if (t.vdec) t.vdec->Flush();
  if (t.adec) t.adec->Flush();
  if (t.venc && t.enc_width) {
    std::vector<EncodedFrame> drop;
    std::string ignored;
    t.venc->Flush(&drop, &ignored);  // next frame is a keyframe
  }
  if (t.aenc) t.aenc->Reset();
  t.idr_pts.clear();
  t.last_out_pts = INT64_MIN;
  t.need_params = true;
  if (t.mux) t.mux.reset(new WebmMuxer(t.mux_config));
}

void Session::Reset() {
  demuxer_.ResetParserState();
  for (auto& tp : tracks_) {
    Track& t = *tp;
    if (t.vdec) t.vdec->Flush();
    if (t.adec) t.adec->Flush();
    if (t.venc && t.enc_width) {
      std::vector<EncodedFrame> drop;
      std::string ignored;
      t.venc->Flush(&drop, &ignored);  // next frame is a keyframe
    }
    if (t.aenc) t.aenc->Reset();
    t.idr_pts.clear();
    t.last_out_pts = INT64_MIN;
    t.last_in_dts = INT64_MIN;
    t.need_params = true;
    // Timestamps may go backwards after a seek: same track config, fresh
    // muxer state (the real SourceBuffer keeps its init segment).
    if (t.mux) t.mux.reset(new WebmMuxer(t.mux_config));
  }
  error_.clear();
}

}  // namespace rooted_codec
