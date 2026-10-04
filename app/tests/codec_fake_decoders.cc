// Synthetic "decoders" for the Linux offline tests of the transcoding
// pipeline (app/tests/codec_pipeline_offline.py). They implement the same
// interfaces as the Media Foundation decoders in app/src/codec/mf_decoder.cc
// but do not decode: video produces a moving test pattern per input sample
// and re-orders output by pts with a 4-frame delay (like a decoder with
// B-frames); AAC produces 1024 samples of a tone per frame. Everything after
// the decoder (keyframe placement, VP9 / Opus, resampling, WebM, timing) is
// the real code.
#include <algorithm>
#include <cmath>
#include <map>

#include "codec/platform.h"

namespace rooted_codec {
namespace {

class FakeVideoDecoder : public VideoDecoder {
 public:
  bool Configure(const TrackInfo& track, std::string*) override {
    w_ = track.width ? track.width : 320;
    h_ = track.height ? track.height : 240;
    if (const char* force = std::getenv("ROOTED_FAKE_SWITCH_AT")) {
      switch_at_ = std::atoll(force) * kTicksPerSecond;
    }
    return true;
  }
  bool Decode(const DecoderInput& in, std::vector<VideoFrame>* out,
              std::string* error) override {
    if (in.data.size() < 5 || in.data[0] != 0 || in.data[1] != 0) {
      *error = "fake: input is not Annex B";
      return false;
    }
    if (!started_ && !in.keyframe) return true;  // like MF: wait for IDR
    started_ = true;
    VideoFrame f;
    f.pts = in.pts;
    f.duration = in.duration;
    int w = w_, h = h_;
    if (switch_at_ > 0 && in.pts >= switch_at_) {
      w = w_ / 2 / 2 * 2;
      h = h_ / 2 / 2 * 2;
    }
    f.width = w;
    f.height = h;
    f.nv12.assign(size_t(w) * h + size_t((w + 1) / 2) * ((h + 1) / 2) * 2, 128);
    int bar = int((in.pts / 100000) % std::max(1, w));
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        f.nv12[size_t(y) * w + x] = uint8_t(((x ^ y) & 31) * 4 + (std::abs(x - bar) < 8 ? 120 : 0));
      }
    }
    held_.emplace(f.pts, std::move(f));
    while (held_.size() > 4) {
      out->push_back(std::move(held_.begin()->second));
      held_.erase(held_.begin());
    }
    return true;
  }
  void Flush() override {
    held_.clear();
    started_ = false;
  }
  bool Drain(std::vector<VideoFrame>* out, std::string*) override {
    for (auto& kv : held_) out->push_back(std::move(kv.second));
    held_.clear();
    return true;
  }

 private:
  int w_ = 0, h_ = 0;
  int64_t switch_at_ = 0;
  bool started_ = false;
  std::map<int64_t, VideoFrame> held_;
};

class FakeAudioDecoder : public AudioDecoder {
 public:
  bool Configure(const TrackInfo& track, std::string* error) override {
    if (track.codec != CodecId::kAac) {
      *error = "codec-unavailable";
      return false;
    }
    rate_ = track.sample_rate ? int(track.sample_rate) : 44100;
    ch_ = track.channels ? track.channels : 2;
    return true;
  }
  bool Decode(const DecoderInput& in, std::vector<AudioFrame>* out,
              std::string*) override {
    AudioFrame f;
    f.pts = in.pts;
    f.sample_rate = rate_;
    f.channels = ch_;
    const int n = 1024;
    f.pcm.resize(size_t(n) * ch_);
    for (int i = 0; i < n; ++i) {
      double t = double(Rescale(in.pts, rate_, kTicksPerSecond) + i) / rate_;
      float v = float(0.3 * std::sin(2 * 3.14159265358979 * 440 * t));
      for (int c = 0; c < ch_; ++c) f.pcm[size_t(i) * ch_ + c] = v;
    }
    out->push_back(std::move(f));
    return true;
  }
  void Flush() override {}
  bool Drain(std::vector<AudioFrame>*, std::string*) override { return true; }

 private:
  int rate_ = 44100, ch_ = 2;
};

std::unique_ptr<VideoDecoder> MakeVideo(CodecId c) {
  if (c != CodecId::kH264) return nullptr;
  return std::unique_ptr<VideoDecoder>(new FakeVideoDecoder());
}
std::unique_ptr<AudioDecoder> MakeAudio(CodecId c) {
  if (c != CodecId::kAac) return nullptr;
  return std::unique_ptr<AudioDecoder>(new FakeAudioDecoder());
}

}  // namespace

bool PlatformStartup(std::string*) { return true; }
void PlatformThreadInit() {}
void PlatformThreadExit() {}
void PlatformShutdown() {}
void PlatformSetGpuDecode(bool) {}
DecoderFactory PlatformDecoderFactory() {
  DecoderFactory f;
  f.video = &MakeVideo;
  f.audio = &MakeAudio;
  return f;
}
std::string PlatformProbeJson() {
  return "{\"h264\":true,\"aac\":true,\"hevc\":false,\"ac3\":false,\"eac3\":false}";
}

}  // namespace rooted_codec
