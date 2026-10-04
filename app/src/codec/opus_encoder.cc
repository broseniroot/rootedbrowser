// See opus_encoder.h.
#include "codec/opus_encoder.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include <opus/opus.h>

#include "codec/webm_muxer.h"

namespace rooted_codec {
namespace {
constexpr int64_t kPacketTicks = kTicksPerSecond / 50;  // 20 ms
constexpr int64_t kDiscontinuity = kTicksPerSecond / 5;  // 200 ms
}  // namespace

OpusStreamEncoder::OpusStreamEncoder() = default;

OpusStreamEncoder::~OpusStreamEncoder() {
  if (enc_) opus_encoder_destroy(enc_);
}

bool OpusStreamEncoder::Configure(int input_rate, int input_channels,
                                  int bitrate_bps, std::string* error) {
  if (enc_) opus_encoder_destroy(enc_);
  enc_ = nullptr;
  if (input_rate < 4000 || input_rate > 384000 || input_channels < 1 ||
      input_channels > 8) {
    *error = "bad-audio-format";
    return false;
  }
  in_rate_ = input_rate;
  in_channels_ = input_channels;
  out_channels_ = input_channels == 1 ? 1 : 2;
  int err = 0;
  enc_ = opus_encoder_create(kRate, out_channels_, OPUS_APPLICATION_AUDIO, &err);
  if (!enc_ || err != OPUS_OK) {
    *error = std::string("opus-init: ") + opus_strerror(err);
    enc_ = nullptr;
    return false;
  }
  if (bitrate_bps <= 0) bitrate_bps = out_channels_ == 1 ? 96000 : 160000;
  opus_encoder_ctl(enc_, OPUS_SET_BITRATE(bitrate_bps));
  opus_encoder_ctl(enc_, OPUS_SET_COMPLEXITY(8));
  opus_encoder_ctl(enc_, OPUS_SET_SIGNAL(OPUS_SIGNAL_MUSIC));
  opus_encoder_ctl(enc_, OPUS_SET_VBR(1));
  opus_int32 lookahead = 0;
  opus_encoder_ctl(enc_, OPUS_GET_LOOKAHEAD(&lookahead));
  pre_skip_ = int(lookahead);
  resampler_.reset(new Resampler(in_rate_, kRate, out_channels_));
  Reset();
  return true;
}

std::vector<uint8_t> OpusStreamEncoder::OpusHead() const {
  return BuildOpusHead(uint8_t(out_channels_), uint16_t(pre_skip_),
                       uint32_t(in_rate_));
}

uint64_t OpusStreamEncoder::codec_delay_ns() const {
  return uint64_t(pre_skip_) * 1000000000ull / kRate;
}

void OpusStreamEncoder::Reset() {
  if (enc_) opus_encoder_ctl(enc_, OPUS_RESET_STATE);
  if (resampler_) resampler_->Reset();
  fifo_.clear();
  anchored_ = false;
  anchor_ = 0;
  packets_ = 0;
  input_frames_ = 0;
}

int64_t OpusStreamEncoder::InputClock() const {
  return anchor_ + Rescale(input_frames_, kTicksPerSecond, in_rate_);
}

void OpusStreamEncoder::Downmix(const AudioFrame& frame,
                                std::vector<float>* out) const {
  const size_t frames = frame.frames();
  const int ch = frame.channels;
  out->resize(frames * size_t(out_channels_));
  const float* in = frame.pcm.data();
  if (ch == out_channels_) {
    std::copy(in, in + frames * size_t(ch), out->begin());
    return;
  }
  // ITU-R BS.775 style fold-down; LFE dropped. Normalized so a full-scale
  // centre + surround signal does not clip.
  const float c = 0.7071f;
  const float norm = 1.f / (1.f + 2 * c);
  for (size_t i = 0; i < frames; ++i) {
    const float* s = in + i * size_t(ch);
    float l = s[0], r = ch > 1 ? s[1] : s[0];
    float center = ch > 2 ? s[2] : 0.f;
    float bl = ch > 4 ? s[4] : 0.f;
    float br = ch > 5 ? s[5] : bl;
    float sl = ch > 6 ? s[6] : 0.f;
    float sr = ch > 7 ? s[7] : sl;
    (*out)[2 * i] = (l + c * center + c * (bl + sl)) * norm;
    (*out)[2 * i + 1] = (r + c * center + c * (br + sr)) * norm;
  }
}

bool OpusStreamEncoder::Encode(const AudioFrame& frame,
                               std::vector<EncodedFrame>* out,
                               std::string* error) {
  if (!enc_) {
    *error = "encoder-not-configured";
    return false;
  }
  if (frame.frames() == 0) return true;
  if (frame.sample_rate != in_rate_ || frame.channels != in_channels_) {
    // HE-AAC can report its real output format only once decoding starts:
    // restart cleanly on the new format.
    std::vector<EncodedFrame> tail;
    if (anchored_ && !Drain(&tail, error)) return false;
    out->insert(out->end(), tail.begin(), tail.end());
    if (!Configure(frame.sample_rate, frame.channels, 0, error)) return false;
  }
  if (anchored_ && frame.pts >= 0) {
    int64_t drift = frame.pts - InputClock();
    if (drift > kDiscontinuity || drift < -kDiscontinuity) {
      std::vector<EncodedFrame> tail;
      if (!Drain(&tail, error)) return false;
      out->insert(out->end(), tail.begin(), tail.end());
    }
  }
  if (!anchored_) {
    anchored_ = true;
    anchor_ = frame.pts >= 0 ? frame.pts : 0;
    packets_ = 0;
    input_frames_ = 0;
  }
  Downmix(frame, &scratch_);
  resampler_->Process(scratch_.data(), frame.frames(), &fifo_);
  input_frames_ += int64_t(frame.frames());
  return EncodeReady(out, error);
}

bool OpusStreamEncoder::EncodeReady(std::vector<EncodedFrame>* out,
                                    std::string* error) {
  const size_t need = size_t(kFrame) * size_t(out_channels_);
  size_t offset = 0;
  unsigned char packet[4000];
  while (fifo_.size() - offset >= need) {
    opus_int32 bytes =
        opus_encode_float(enc_, fifo_.data() + offset, kFrame, packet,
                          opus_int32(sizeof(packet)));
    if (bytes < 0) {
      *error = std::string("opus-encode: ") + opus_strerror(bytes);
      return false;
    }
    EncodedFrame f;
    // Packet k covers output samples [k*960, (k+1)*960) after the decoder
    // has dropped pre_skip samples (WebM CodecDelay).
    f.pts = anchor_ + packets_ * kPacketTicks;
    f.duration = kPacketTicks;
    f.keyframe = true;
    f.data.assign(packet, packet + bytes);
    out->push_back(std::move(f));
    ++packets_;
    offset += need;
  }
  fifo_.erase(fifo_.begin(), fifo_.begin() + long(offset));
  return true;
}

bool OpusStreamEncoder::Drain(std::vector<EncodedFrame>* out,
                              std::string* error) {
  if (!enc_ || !anchored_) {
    Reset();
    return true;
  }
  resampler_->Drain(&fifo_);
  const size_t ch = size_t(out_channels_);
  size_t real = fifo_.size() / ch;
  // Push the encoder look-ahead out, then pad to a whole packet.
  size_t total = real + size_t(pre_skip_);
  size_t padded = (total + kFrame - 1) / kFrame * kFrame;
  fifo_.resize(padded * ch, 0.f);
  size_t first = out->size();
  if (!EncodeReady(out, error)) return false;
  if (out->size() > first) {
    int64_t pad_samples = int64_t(padded - total);
    out->back().discard_padding = Rescale(pad_samples, kTicksPerSecond, kRate);
  }
  Reset();
  return true;
}

}  // namespace rooted_codec
