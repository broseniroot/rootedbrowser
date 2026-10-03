// See webm_muxer.h. Matroska element IDs: RFC 9559.
#include "codec/webm_muxer.h"

#include <cmath>
#include <cstring>
#include <utility>

namespace rooted_codec {
namespace {

using Bytes = std::vector<uint8_t>;

constexpr uint32_t kEbml = 0x1A45DFA3;
constexpr uint32_t kEbmlVersion = 0x4286;
constexpr uint32_t kEbmlReadVersion = 0x42F7;
constexpr uint32_t kEbmlMaxIdLength = 0x42F2;
constexpr uint32_t kEbmlMaxSizeLength = 0x42F3;
constexpr uint32_t kDocType = 0x4282;
constexpr uint32_t kDocTypeVersion = 0x4287;
constexpr uint32_t kDocTypeReadVersion = 0x4285;
constexpr uint32_t kSegment = 0x18538067;
constexpr uint32_t kInfo = 0x1549A966;
constexpr uint32_t kTimecodeScale = 0x2AD7B1;
constexpr uint32_t kMuxingApp = 0x4D80;
constexpr uint32_t kWritingApp = 0x5741;
constexpr uint32_t kTracks = 0x1654AE6B;
constexpr uint32_t kTrackEntry = 0xAE;
constexpr uint32_t kTrackNumber = 0xD7;
constexpr uint32_t kTrackUid = 0x73C5;
constexpr uint32_t kTrackType = 0x83;
constexpr uint32_t kFlagLacing = 0x9C;
constexpr uint32_t kCodecId = 0x86;
constexpr uint32_t kCodecPrivate = 0x63A2;
constexpr uint32_t kCodecDelay = 0x56AA;
constexpr uint32_t kSeekPreRoll = 0x56BB;
constexpr uint32_t kVideo = 0xE0;
constexpr uint32_t kPixelWidth = 0xB0;
constexpr uint32_t kPixelHeight = 0xBA;
constexpr uint32_t kAudio = 0xE1;
constexpr uint32_t kSamplingFrequency = 0xB5;
constexpr uint32_t kChannels = 0x9F;
constexpr uint32_t kCluster = 0x1F43B675;
constexpr uint32_t kTimecode = 0xE7;
constexpr uint32_t kSimpleBlock = 0xA3;
constexpr uint32_t kBlockGroup = 0xA0;
constexpr uint32_t kBlock = 0xA1;
constexpr uint32_t kBlockDuration = 0x9B;
constexpr uint32_t kReferenceBlock = 0xFB;
constexpr uint32_t kDiscardPadding = 0x75A2;

void PutId(Bytes* out, uint32_t id) {
  int bytes = id > 0xFFFFFF ? 4 : id > 0xFFFF ? 3 : id > 0xFF ? 2 : 1;
  for (int i = bytes - 1; i >= 0; --i) out->push_back(uint8_t(id >> (8 * i)));
}

void PutSize(Bytes* out, uint64_t size) {
  int length = 1;
  while (length < 8 && size >= (uint64_t(1) << (7 * length)) - 1) ++length;
  uint64_t marked = size | (uint64_t(1) << (7 * length));
  for (int i = length - 1; i >= 0; --i) {
    out->push_back(uint8_t(marked >> (8 * i)));
  }
}

void PutElement(Bytes* out, uint32_t id, const Bytes& payload) {
  PutId(out, id);
  PutSize(out, payload.size());
  out->insert(out->end(), payload.begin(), payload.end());
}

void PutUint(Bytes* out, uint32_t id, uint64_t value) {
  Bytes payload;
  int bytes = 1;
  while (bytes < 8 && (value >> (8 * bytes)) != 0) ++bytes;
  for (int i = bytes - 1; i >= 0; --i) payload.push_back(uint8_t(value >> (8 * i)));
  PutElement(out, id, payload);
}

void PutInt(Bytes* out, uint32_t id, int64_t value) {
  Bytes payload;
  int bytes = 1;
  while (bytes < 8) {
    int64_t min = -(int64_t(1) << (8 * bytes - 1));
    int64_t max = (int64_t(1) << (8 * bytes - 1)) - 1;
    if (value >= min && value <= max) break;
    ++bytes;
  }
  for (int i = bytes - 1; i >= 0; --i) {
    payload.push_back(uint8_t(uint64_t(value) >> (8 * i)));
  }
  PutElement(out, id, payload);
}

void PutString(Bytes* out, uint32_t id, const std::string& value) {
  PutElement(out, id, Bytes(value.begin(), value.end()));
}

void PutFloat(Bytes* out, uint32_t id, double value) {
  uint64_t bits = 0;
  static_assert(sizeof(bits) == sizeof(value), "double must be 64-bit");
  std::memcpy(&bits, &value, sizeof(bits));
  Bytes payload;
  for (int i = 7; i >= 0; --i) payload.push_back(uint8_t(bits >> (8 * i)));
  PutElement(out, id, payload);
}

int64_t ToTicks(int64_t ns) {
  // Round to the nearest millisecond, also for negative values.
  int64_t scale = int64_t(WebmMuxer::kTimecodeScaleNs);
  return ns >= 0 ? (ns + scale / 2) / scale : -((-ns + scale / 2) / scale);
}

// Block header: track number (vint) + int16 relative timecode + flags.
Bytes BlockPayload(int16_t relative, uint8_t flags, const Bytes& data) {
  Bytes payload;
  payload.reserve(data.size() + 4);
  payload.push_back(0x81);  // track number 1
  payload.push_back(uint8_t(uint16_t(relative) >> 8));
  payload.push_back(uint8_t(uint16_t(relative) & 0xFF));
  payload.push_back(flags);
  payload.insert(payload.end(), data.begin(), data.end());
  return payload;
}

}  // namespace

WebmMuxer::WebmMuxer(WebmTrackConfig config) : config_(std::move(config)) {}

std::vector<uint8_t> WebmMuxer::InitSegment() const {
  Bytes out;
  Bytes header;
  PutUint(&header, kEbmlVersion, 1);
  PutUint(&header, kEbmlReadVersion, 1);
  PutUint(&header, kEbmlMaxIdLength, 4);
  PutUint(&header, kEbmlMaxSizeLength, 8);
  PutString(&header, kDocType, "webm");
  PutUint(&header, kDocTypeVersion, 4);
  PutUint(&header, kDocTypeReadVersion, 2);
  PutElement(&out, kEbml, header);

  PutId(&out, kSegment);
  const uint8_t unknown_size[8] = {0x01, 0xFF, 0xFF, 0xFF,
                                   0xFF, 0xFF, 0xFF, 0xFF};
  out.insert(out.end(), unknown_size, unknown_size + 8);

  Bytes info;
  PutUint(&info, kTimecodeScale, kTimecodeScaleNs);
  PutString(&info, kMuxingApp, "ROOTED codec host");
  PutString(&info, kWritingApp, "ROOTED codec host");
  PutElement(&out, kInfo, info);

  bool video = config_.type == WebmTrackConfig::Type::kVideo;
  Bytes entry;
  PutUint(&entry, kTrackNumber, 1);
  PutUint(&entry, kTrackUid, 1);
  PutUint(&entry, kTrackType, video ? 1 : 2);
  PutUint(&entry, kFlagLacing, 0);
  PutString(&entry, kCodecId, config_.codec_id);
  if (!config_.codec_private.empty()) {
    PutElement(&entry, kCodecPrivate, config_.codec_private);
  }
  if (config_.codec_delay_ns) PutUint(&entry, kCodecDelay, config_.codec_delay_ns);
  if (config_.seek_preroll_ns) {
    PutUint(&entry, kSeekPreRoll, config_.seek_preroll_ns);
  }
  if (video) {
    Bytes v;
    PutUint(&v, kPixelWidth, config_.width);
    PutUint(&v, kPixelHeight, config_.height);
    PutElement(&entry, kVideo, v);
  } else {
    Bytes a;
    PutFloat(&a, kSamplingFrequency, config_.sample_rate);
    PutUint(&a, kChannels, config_.channels);
    PutElement(&entry, kAudio, a);
  }
  Bytes tracks;
  PutElement(&tracks, kTrackEntry, entry);
  PutElement(&out, kTracks, tracks);
  return out;
}

bool WebmMuxer::MediaSegment(const std::vector<WebmFrame>& frames,
                             std::vector<uint8_t>* out) {
  int64_t previous = last_timestamp_ns_;
  for (const WebmFrame& frame : frames) {
    if (frame.timestamp_ns < 0 || frame.timestamp_ns < previous) return false;
    previous = frame.timestamp_ns;
  }
  bool video = config_.type == WebmTrackConfig::Type::kVideo;
  size_t i = 0;
  while (i < frames.size()) {
    int64_t cluster_ticks = ToTicks(frames[i].timestamp_ns);
    // Collect the frames of this cluster.
    size_t end = i + 1;
    while (end < frames.size()) {
      int64_t relative = ToTicks(frames[end].timestamp_ns) - cluster_ticks;
      if (relative > 32767) break;
      if (video && frames[end].keyframe) break;
      ++end;
    }
    Bytes cluster;
    PutUint(&cluster, kTimecode, uint64_t(cluster_ticks));
    for (size_t k = i; k < end; ++k) {
      const WebmFrame& frame = frames[k];
      int16_t relative = int16_t(ToTicks(frame.timestamp_ns) - cluster_ticks);
      bool keyframe = video ? frame.keyframe : true;
      if (k + 1 < end && frame.discard_padding_ns == 0) {
        PutElement(&cluster, kSimpleBlock,
                   BlockPayload(relative, keyframe ? 0x80 : 0x00, frame.data));
      } else {
        Bytes group;
        PutElement(&group, kBlock, BlockPayload(relative, 0x00, frame.data));
        uint64_t duration =
            (frame.duration_ns + kTimecodeScaleNs / 2) / kTimecodeScaleNs;
        if (k + 1 == end) PutUint(&group, kBlockDuration, duration);
        if (frame.discard_padding_ns) {
          PutInt(&group, kDiscardPadding, frame.discard_padding_ns);
        }
        if (!keyframe) {
          // Any non-zero value marks the block as non-key; point at the
          // previous frame like libwebm does.
          int64_t back = k > i ? ToTicks(frames[k - 1].timestamp_ns) -
                                     ToTicks(frame.timestamp_ns)
                               : -1;
          PutInt(&group, kReferenceBlock, back == 0 ? -1 : back);
        }
        PutElement(&cluster, kBlockGroup, group);
      }
    }
    PutElement(out, kCluster, cluster);
    i = end;
  }
  if (!frames.empty()) last_timestamp_ns_ = frames.back().timestamp_ns;
  return true;
}

std::vector<uint8_t> BuildOpusHead(uint8_t channels, uint16_t pre_skip,
                                   uint32_t input_sample_rate) {
  Bytes head = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, channels};
  head.push_back(uint8_t(pre_skip & 0xFF));
  head.push_back(uint8_t(pre_skip >> 8));
  for (int i = 0; i < 4; ++i) head.push_back(uint8_t(input_sample_rate >> (8 * i)));
  head.push_back(0);  // output gain
  head.push_back(0);
  head.push_back(0);  // channel mapping family 0 (mono / stereo)
  return head;
}

}  // namespace rooted_codec
