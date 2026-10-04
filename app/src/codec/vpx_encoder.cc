// VP9 / VP8 realtime encoder over libvpx (docs/MEDIA-CODECS-PLAN.md §9 step 3).
// Keyframes are placed only where the caller asks (input IDR), so
// low-latency chunks that do not start with an IDR stay cheap and seeking /
// quality switches still land on a keyframe. Portable C++17.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include <vpx/vp8cx.h>
#include <vpx/vpx_encoder.h>

#include "codec/media_types.h"

namespace rooted_codec {
namespace {

int Log2Floor(int v) {
  int r = 0;
  while (v > 1) {
    v >>= 1;
    ++r;
  }
  return r;
}

class VpxEncoder : public VideoEncoder {
 public:
  explicit VpxEncoder(VideoCodecChoice codec) : codec_(codec) {}
  ~VpxEncoder() override { Destroy(); }

  bool Configure(int width, int height, double fps, int bitrate_kbps,
                 std::string* error) override {
    Destroy();
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192) {
      *error = "bad-frame-size";
      return false;
    }
    vpx_codec_iface_t* iface =
        codec_ == VideoCodecChoice::kVp9 ? vpx_codec_vp9_cx() : vpx_codec_vp8_cx();
    if (vpx_codec_enc_config_default(iface, &cfg_, 0) != VPX_CODEC_OK) {
      *error = "vpx-config";
      return false;
    }
    width_ = width;
    height_ = height;
    fps_ = fps > 1 && fps < 241 ? fps : 30;
    cfg_.g_w = unsigned(width);
    cfg_.g_h = unsigned(height);
    // 100 ns ticks: the exact MP4 timestamps are kept by the pipeline, the
    // encoder only needs consistent spacing for rate control.
    cfg_.g_timebase.num = 1;
    cfg_.g_timebase.den = int(kTicksPerSecond);
    cfg_.rc_end_usage = VPX_CBR;
    cfg_.rc_target_bitrate = unsigned(std::max(200, bitrate_kbps));
    cfg_.rc_min_quantizer = 4;
    cfg_.rc_max_quantizer = 56;
    cfg_.rc_undershoot_pct = 50;
    cfg_.rc_overshoot_pct = 50;
    cfg_.rc_buf_sz = 1000;
    cfg_.rc_buf_initial_sz = 600;
    cfg_.rc_buf_optimal_sz = 600;
    cfg_.rc_dropframe_thresh = 0;  // every input frame must produce output
    cfg_.g_lag_in_frames = 0;
    cfg_.g_error_resilient = 0;
    cfg_.g_pass = VPX_RC_ONE_PASS;
    cfg_.kf_mode = VPX_KF_DISABLED;  // keyframes only where the input has IDR
    unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    cfg_.g_threads = std::min(8u, cores > 1 ? cores - 1 : 1u);
    if (vpx_codec_enc_init(&ctx_, iface, &cfg_, 0) != VPX_CODEC_OK) {
      *error = std::string("vpx-init: ") + vpx_codec_error(&ctx_);
      return false;
    }
    open_ = true;
    bool high_rate = fps_ > 40 && width * height > 1280 * 720;
    if (codec_ == VideoCodecChoice::kVp9) {
      vpx_codec_control(&ctx_, VP8E_SET_CPUUSED, high_rate ? 9 : 8);
      vpx_codec_control(&ctx_, VP9E_SET_ROW_MT, 1);
      vpx_codec_control(&ctx_, VP9E_SET_TILE_COLUMNS,
                        std::min(4, Log2Floor(std::max(1, width / 256))));
      vpx_codec_control(&ctx_, VP9E_SET_AQ_MODE, 3);
      vpx_codec_control(&ctx_, VP9E_SET_FRAME_PARALLEL_DECODING, 1);
      vpx_codec_control(&ctx_, VP8E_SET_STATIC_THRESHOLD, 1);
      vpx_codec_control(&ctx_, VP9E_SET_TUNE_CONTENT, VP9E_CONTENT_DEFAULT);
    } else {
      vpx_codec_control(&ctx_, VP8E_SET_CPUUSED, high_rate ? 12 : 8);
      vpx_codec_control(&ctx_, VP8E_SET_STATIC_THRESHOLD, 1);
      vpx_codec_control(&ctx_, VP8E_SET_TOKEN_PARTITIONS, 2);
    }
    i420_.assign(size_t(width) * height + 2 * ChromaSize(), 0);
    force_next_keyframe_ = true;
    return true;
  }

  bool SetBitrate(int bitrate_kbps) override {
    if (!open_) return false;
    unsigned target = unsigned(std::max(200, bitrate_kbps));
    if (target == cfg_.rc_target_bitrate) return true;
    cfg_.rc_target_bitrate = target;
    return vpx_codec_enc_config_set(&ctx_, &cfg_) == VPX_CODEC_OK;
  }

  bool Encode(const VideoFrame& frame, bool force_keyframe,
              std::vector<EncodedFrame>* out, std::string* error) override {
    if (!open_) {
      *error = "encoder-not-configured";
      return false;
    }
    if (frame.width != width_ || frame.height != height_ ||
        frame.nv12.size() < size_t(width_) * height_ + 2 * ChromaSize()) {
      *error = "frame-size-mismatch";
      return false;
    }
    // NV12 -> I420: libvpx builds differ in NV12 input support, I420 always
    // works and the plane shuffle costs far less than the encode itself.
    const size_t luma = size_t(width_) * height_;
    std::memcpy(i420_.data(), frame.nv12.data(), luma);
    const int cw = (width_ + 1) / 2, ch = (height_ + 1) / 2;
    const uint8_t* uv = frame.nv12.data() + luma;
    uint8_t* u = i420_.data() + luma;
    uint8_t* v = u + ChromaSize();
    for (int y = 0; y < ch; ++y) {
      const uint8_t* row = uv + size_t(y) * size_t(cw) * 2;
      for (int x = 0; x < cw; ++x) {
        u[size_t(y) * cw + x] = row[2 * x];
        v[size_t(y) * cw + x] = row[2 * x + 1];
      }
    }
    vpx_image_t img;
    vpx_img_wrap(&img, VPX_IMG_FMT_I420, unsigned(width_), unsigned(height_), 1,
                 i420_.data());
    img.planes[VPX_PLANE_Y] = i420_.data();
    img.planes[VPX_PLANE_U] = u;
    img.planes[VPX_PLANE_V] = v;
    img.stride[VPX_PLANE_Y] = width_;
    img.stride[VPX_PLANE_U] = cw;
    img.stride[VPX_PLANE_V] = cw;

    int64_t duration = frame.duration > 0 ? frame.duration
                                          : int64_t(kTicksPerSecond / fps_);
    // libvpx wants strictly increasing pts; the pipeline guarantees this.
    int64_t pts = frame.pts;
    if (has_last_pts_ && pts <= last_pts_) pts = last_pts_ + 1;
    last_pts_ = pts;
    has_last_pts_ = true;
    vpx_enc_frame_flags_t flags = 0;
    if (force_keyframe || force_next_keyframe_) flags |= VPX_EFLAG_FORCE_KF;
    force_next_keyframe_ = false;
    pending_.push_back(Pending{frame.pts, duration});
    forced_.push_back((flags & VPX_EFLAG_FORCE_KF) != 0);
    if (vpx_codec_encode(&ctx_, &img, pts, (unsigned long)duration, flags,
                         VPX_DL_REALTIME) != VPX_CODEC_OK) {
      *error = std::string("vpx-encode: ") + vpx_codec_error(&ctx_);
      return false;
    }
    Collect(out);
    return true;
  }

  bool Flush(std::vector<EncodedFrame>* out, std::string* error) override {
    if (!open_) return true;
    if (vpx_codec_encode(&ctx_, nullptr, 0, 0, 0, VPX_DL_REALTIME) !=
        VPX_CODEC_OK) {
      *error = std::string("vpx-flush: ") + vpx_codec_error(&ctx_);
      return false;
    }
    Collect(out);
    pending_.clear();
    forced_.clear();
    force_next_keyframe_ = true;
    return true;
  }

  const char* WebmCodecId() const override {
    return codec_ == VideoCodecChoice::kVp9 ? "V_VP9" : "V_VP8";
  }
  const char* MimeCodec() const override {
    return codec_ == VideoCodecChoice::kVp9 ? "vp9" : "vp8";
  }

 private:
  struct Pending {
    int64_t pts;
    int64_t duration;
  };

  size_t ChromaSize() const {
    return size_t((width_ + 1) / 2) * size_t((height_ + 1) / 2);
  }

  void Collect(std::vector<EncodedFrame>* out) {
    vpx_codec_iter_t iter = nullptr;
    const vpx_codec_cx_pkt_t* pkt = nullptr;
    while ((pkt = vpx_codec_get_cx_data(&ctx_, &iter)) != nullptr) {
      if (pkt->kind != VPX_CODEC_CX_FRAME_PKT) continue;
      EncodedFrame f;
      // Lag 0 and no frame dropping: packets come out in input order.
      if (!pending_.empty()) {
        f.pts = pending_.front().pts;
        f.duration = pending_.front().duration;
        pending_.erase(pending_.begin());
      } else {
        f.pts = int64_t(pkt->data.frame.pts);
        f.duration = int64_t(pkt->data.frame.duration);
      }
      f.keyframe = (pkt->data.frame.flags & VPX_FRAME_IS_KEY) != 0;
      if (f.keyframe && !forced_.empty() && !forced_.front() && Debug()) {
        std::fprintf(stderr, "vpx: keyframe not requested at %.3f s\n",
                     double(f.pts) / kTicksPerSecond);
      }
      if (!forced_.empty()) forced_.erase(forced_.begin());
      const uint8_t* data = static_cast<const uint8_t*>(pkt->data.frame.buf);
      f.data.assign(data, data + pkt->data.frame.sz);
      out->push_back(std::move(f));
    }
  }

  void Destroy() {
    if (open_) vpx_codec_destroy(&ctx_);
    open_ = false;
    pending_.clear();
    forced_.clear();
    has_last_pts_ = false;
  }

  VideoCodecChoice codec_;
  vpx_codec_ctx_t ctx_{};
  vpx_codec_enc_cfg_t cfg_{};
  bool open_ = false;
  int width_ = 0, height_ = 0;
  double fps_ = 30;
  std::vector<uint8_t> i420_;
  std::vector<Pending> pending_;
  std::vector<bool> forced_;  // per pending frame: keyframe requested
  static bool Debug() {
    static const bool on = std::getenv("ROOTED_CODEC_DEBUG") != nullptr;
    return on;
  }
  bool force_next_keyframe_ = true;
  int64_t last_pts_ = 0;
  bool has_last_pts_ = false;
};

}  // namespace

std::unique_ptr<VideoEncoder> CreateVpxEncoder(VideoCodecChoice codec) {
  return std::unique_ptr<VideoEncoder>(new VpxEncoder(codec));
}

}  // namespace rooted_codec
