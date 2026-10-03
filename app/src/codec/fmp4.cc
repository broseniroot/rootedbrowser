// See fmp4.h. ISO/IEC 14496-12 (ISO BMFF), 14496-14 (MP4), 14496-15 (avcC,
// hvcC), 14496-1 (esds descriptors), 14496-3 (AudioSpecificConfig).
#include "codec/fmp4.h"

#include <cstring>
#include <limits>
#include <utility>

namespace rooted_codec {
namespace {

constexpr uint32_t Fourcc(const char (&s)[5]) {
  return (uint32_t(uint8_t(s[0])) << 24) | (uint32_t(uint8_t(s[1])) << 16) |
         (uint32_t(uint8_t(s[2])) << 8) | uint32_t(uint8_t(s[3]));
}

std::string FourccString(uint32_t v) {
  std::string out(4, ' ');
  for (int i = 0; i < 4; ++i) {
    char c = char((v >> (24 - 8 * i)) & 0xFF);
    out[size_t(i)] = (c >= 0x20 && c < 0x7F) ? c : '?';
  }
  return out;
}

// Bounds-checked big-endian reader. Every Read* returns false instead of
// reading past the end; callers propagate the failure.
class Reader {
 public:
  Reader(const uint8_t* data, size_t size) : data_(data), size_(size) {}
  size_t remaining() const { return size_ - pos_; }
  size_t pos() const { return pos_; }
  const uint8_t* cursor() const { return data_ + pos_; }
  bool Skip(size_t n) {
    if (n > remaining()) return false;
    pos_ += n;
    return true;
  }
  bool U8(uint8_t* v) {
    if (remaining() < 1) return false;
    *v = data_[pos_++];
    return true;
  }
  bool U16(uint16_t* v) {
    if (remaining() < 2) return false;
    *v = uint16_t((data_[pos_] << 8) | data_[pos_ + 1]);
    pos_ += 2;
    return true;
  }
  bool U24(uint32_t* v) {
    if (remaining() < 3) return false;
    *v = (uint32_t(data_[pos_]) << 16) | (uint32_t(data_[pos_ + 1]) << 8) |
         data_[pos_ + 2];
    pos_ += 3;
    return true;
  }
  bool U32(uint32_t* v) {
    if (remaining() < 4) return false;
    *v = (uint32_t(data_[pos_]) << 24) | (uint32_t(data_[pos_ + 1]) << 16) |
         (uint32_t(data_[pos_ + 2]) << 8) | data_[pos_ + 3];
    pos_ += 4;
    return true;
  }
  bool U64(uint64_t* v) {
    uint32_t hi = 0, lo = 0;
    if (!U32(&hi) || !U32(&lo)) return false;
    *v = (uint64_t(hi) << 32) | lo;
    return true;
  }
  bool FullBoxHeader(uint8_t* version, uint32_t* flags) {
    return U8(version) && U24(flags);
  }

 private:
  const uint8_t* data_;
  size_t size_;
  size_t pos_ = 0;
};

// Iterates the child boxes of a container body.
class BoxIterator {
 public:
  BoxIterator(const uint8_t* data, size_t size) : reader_(data, size) {}
  // Returns false at the end or on a malformed child (then ok() is false).
  bool Next(uint32_t* type, const uint8_t** body, size_t* body_size) {
    if (reader_.remaining() == 0) return false;
    uint32_t size32 = 0;
    if (!reader_.U32(&size32) || !reader_.U32(type)) return Bad();
    uint64_t size = size32;
    size_t header = 8;
    if (size32 == 1) {
      if (!reader_.U64(&size)) return Bad();
      header = 16;
    } else if (size32 == 0) {
      size = header + reader_.remaining();  // extends to the container end
    }
    if (size < header || size - header > reader_.remaining()) return Bad();
    *body = reader_.cursor();
    *body_size = size_t(size - header);
    reader_.Skip(*body_size);
    return true;
  }
  bool ok() const { return ok_; }

 private:
  bool Bad() {
    ok_ = false;
    return false;
  }
  Reader reader_;
  bool ok_ = true;
};

bool FindChild(const uint8_t* data, size_t size, uint32_t wanted,
               const uint8_t** body, size_t* body_size) {
  BoxIterator it(data, size);
  uint32_t type = 0;
  while (it.Next(&type, body, body_size)) {
    if (type == wanted) return true;
  }
  return false;
}

class BitReader {
 public:
  BitReader(const uint8_t* data, size_t size) : data_(data), size_(size) {}
  bool Read(int bits, uint32_t* out) {
    uint32_t v = 0;
    for (int i = 0; i < bits; ++i) {
      if (bit_ >= size_ * 8) return false;
      v = (v << 1) | ((data_[bit_ / 8] >> (7 - bit_ % 8)) & 1u);
      ++bit_;
    }
    *out = v;
    return true;
  }

 private:
  const uint8_t* data_;
  size_t size_;
  size_t bit_ = 0;
};

constexpr uint32_t kAacRates[13] = {96000, 88200, 64000, 48000, 44100,
                                    32000, 24000, 22050, 16000, 12000,
                                    11025, 8000,  7350};

bool ReadAacRate(BitReader* bits, uint32_t* rate) {
  uint32_t index = 0;
  if (!bits->Read(4, &index)) return false;
  if (index == 15) return bits->Read(24, rate);
  if (index >= 13) return false;
  *rate = kAacRates[index];
  return true;
}

bool ReadAacObjectType(BitReader* bits, uint32_t* aot) {
  if (!bits->Read(5, aot)) return false;
  if (*aot == 31) {
    uint32_t ext = 0;
    if (!bits->Read(6, &ext)) return false;
    *aot = 32 + ext;
  }
  return true;
}

// AudioSpecificConfig (14496-3 §1.6.2.1), only the fields we need.
bool ParseAudioSpecificConfig(const uint8_t* data, size_t size,
                              TrackInfo* track) {
  BitReader bits(data, size);
  uint32_t aot = 0, rate = 0, channel_config = 0;
  if (!ReadAacObjectType(&bits, &aot) || !ReadAacRate(&bits, &rate) ||
      !bits.Read(4, &channel_config)) {
    return false;
  }
  track->aac_object_type = uint8_t(aot > 255 ? 255 : aot);
  if (aot == 5 || aot == 29) {  // explicit SBR / PS: output rate follows
    uint32_t ext_rate = 0;
    if (ReadAacRate(&bits, &ext_rate)) rate = ext_rate;
  }
  if (rate) track->sample_rate = rate;
  static const uint16_t kChannels[8] = {0, 1, 2, 3, 4, 5, 6, 8};
  if (channel_config > 0 && channel_config < 8) {
    track->channels = kChannels[channel_config];
  }
  return true;
}

bool ReadDescriptorHeader(Reader* r, uint8_t* tag, uint32_t* length) {
  if (!r->U8(tag)) return false;
  *length = 0;
  for (int i = 0; i < 4; ++i) {
    uint8_t b = 0;
    if (!r->U8(&b)) return false;
    *length = (*length << 7) | (b & 0x7F);
    if (!(b & 0x80)) break;
  }
  return *length <= r->remaining();
}

// esds: ES_Descriptor > DecoderConfigDescriptor > DecoderSpecificInfo.
bool ParseEsds(const uint8_t* body, size_t size, TrackInfo* track) {
  Reader r(body, size);
  uint8_t version = 0, tag = 0;
  uint32_t flags = 0, length = 0;
  if (!r.FullBoxHeader(&version, &flags)) return false;
  if (!ReadDescriptorHeader(&r, &tag, &length) || tag != 0x03) return false;
  Reader es(r.cursor(), length);
  uint16_t es_id = 0;
  uint8_t es_flags = 0;
  if (!es.U16(&es_id) || !es.U8(&es_flags)) return false;
  if ((es_flags & 0x80) && !es.Skip(2)) return false;
  if (es_flags & 0x40) {
    uint8_t url_length = 0;
    if (!es.U8(&url_length) || !es.Skip(url_length)) return false;
  }
  if ((es_flags & 0x20) && !es.Skip(2)) return false;
  while (es.remaining() > 0) {
    if (!ReadDescriptorHeader(&es, &tag, &length)) return false;
    Reader child(es.cursor(), length);
    es.Skip(length);
    if (tag != 0x04) continue;
    uint8_t object_type = 0;
    if (!child.U8(&object_type) || !child.Skip(12)) return false;
    track->esds_object_type = object_type;
    while (child.remaining() > 0) {
      uint8_t inner_tag = 0;
      uint32_t inner_length = 0;
      if (!ReadDescriptorHeader(&child, &inner_tag, &inner_length)) {
        return false;
      }
      if (inner_tag == 0x05) {
        track->codec_config.assign(child.cursor(),
                                   child.cursor() + inner_length);
      }
      child.Skip(inner_length);
    }
    return true;
  }
  return false;
}

bool IsVideoEntry(uint32_t t) {
  return t == Fourcc("avc1") || t == Fourcc("avc3") || t == Fourcc("hvc1") ||
         t == Fourcc("hev1") || t == Fourcc("vp09") || t == Fourcc("av01") ||
         t == Fourcc("encv");
}

bool IsAudioEntry(uint32_t t) {
  return t == Fourcc("mp4a") || t == Fourcc("ac-3") || t == Fourcc("ec-3") ||
         t == Fourcc("Opus") || t == Fourcc("fLaC") || t == Fourcc("enca");
}

CodecId CodecFromFourcc(uint32_t t) {
  if (t == Fourcc("avc1") || t == Fourcc("avc3")) return CodecId::kH264;
  if (t == Fourcc("hvc1") || t == Fourcc("hev1")) return CodecId::kHevc;
  if (t == Fourcc("vp09")) return CodecId::kVp9;
  if (t == Fourcc("av01")) return CodecId::kAv1;
  if (t == Fourcc("ac-3")) return CodecId::kAc3;
  if (t == Fourcc("ec-3")) return CodecId::kEac3;
  if (t == Fourcc("Opus")) return CodecId::kOpus;
  if (t == Fourcc("fLaC")) return CodecId::kFlac;
  return CodecId::kUnknown;  // mp4a is resolved through esds
}

// Child boxes of a sample entry (avcC, esds, sinf, ...).
bool ParseSampleEntryChildren(const uint8_t* data, size_t size,
                              uint32_t format, TrackInfo* track) {
  BoxIterator it(data, size);
  uint32_t type = 0;
  const uint8_t* body = nullptr;
  size_t body_size = 0;
  while (it.Next(&type, &body, &body_size)) {
    if (type == Fourcc("avcC") && format == Fourcc("avc1")) {
      if (body_size < 7 || body[0] != 1) return false;
      track->nal_length_size = uint8_t((body[4] & 3) + 1);
      track->codec_config.assign(body, body + body_size);
    } else if (type == Fourcc("hvcC")) {
      if (body_size < 23) return false;
      track->nal_length_size = uint8_t((body[21] & 3) + 1);
      track->codec_config.assign(body, body + body_size);
    } else if (type == Fourcc("esds")) {
      if (!ParseEsds(body, body_size, track)) return false;
    } else if (type == Fourcc("dac3") || type == Fourcc("dec3") ||
               type == Fourcc("dOps") || type == Fourcc("dfLa") ||
               type == Fourcc("vpcC") || type == Fourcc("av1C")) {
      track->codec_config.assign(body, body + body_size);
    }
  }
  if (track->nal_length_size == 3) return false;  // not allowed by 14496-15
  return it.ok();
}

// First sample entry of stsd. For encv / enca the real format comes from
// sinf/frma; such tracks are reported but never decoded (EME is out of scope).
bool ParseStsd(const uint8_t* body, size_t size, TrackInfo* track) {
  Reader r(body, size);
  uint8_t version = 0;
  uint32_t flags = 0, count = 0;
  if (!r.FullBoxHeader(&version, &flags) || !r.U32(&count) || count == 0) {
    return false;
  }
  BoxIterator it(r.cursor(), r.remaining());
  uint32_t entry_type = 0;
  const uint8_t* entry = nullptr;
  size_t entry_size = 0;
  if (!it.Next(&entry_type, &entry, &entry_size)) return false;
  uint32_t format = entry_type;
  track->fourcc = FourccString(entry_type);
  size_t children = 0;
  if (IsVideoEntry(entry_type)) {
    track->kind = TrackKind::kVideo;
    if (entry_size < 78) return false;
    track->width = uint16_t((entry[24] << 8) | entry[25]);
    track->height = uint16_t((entry[26] << 8) | entry[27]);
    children = 78;
  } else if (IsAudioEntry(entry_type)) {
    track->kind = TrackKind::kAudio;
    if (entry_size < 28) return false;
    uint16_t qt_version = uint16_t((entry[8] << 8) | entry[9]);
    track->channels = uint16_t((entry[16] << 8) | entry[17]);
    track->sample_rate = (uint32_t(entry[24]) << 8) | entry[25];
    children = 28;
    if (qt_version == 1) children += 16;
    if (qt_version == 2) children += 36;
    if (children > entry_size) return false;
  } else {
    return true;  // text, metadata, ...: kept as kUnknown and ignored
  }
  if (entry_type == Fourcc("encv") || entry_type == Fourcc("enca")) {
    track->encrypted = true;
    const uint8_t* sinf = nullptr;
    const uint8_t* frma = nullptr;
    size_t sinf_size = 0, frma_size = 0;
    if (FindChild(entry + children, entry_size - children, Fourcc("sinf"),
                  &sinf, &sinf_size) &&
        FindChild(sinf, sinf_size, Fourcc("frma"), &frma, &frma_size) &&
        frma_size >= 4) {
      format = (uint32_t(frma[0]) << 24) | (uint32_t(frma[1]) << 16) |
               (uint32_t(frma[2]) << 8) | frma[3];
    }
  }
  track->codec = CodecFromFourcc(format);
  if (!ParseSampleEntryChildren(entry + children, entry_size - children,
                                format == Fourcc("avc3") ? Fourcc("avc1")
                                                         : format,
                                track)) {
    return false;
  }
  if (format == Fourcc("mp4a")) {
    uint8_t ot = track->esds_object_type;
    if (ot == 0x40 || ot == 0x66 || ot == 0x67 || ot == 0x68) {
      track->codec = CodecId::kAac;
      if (track->codec_config.empty() ||
          !ParseAudioSpecificConfig(track->codec_config.data(),
                                    track->codec_config.size(), track)) {
        return false;
      }
    } else if (ot == 0x69 || ot == 0x6B) {
      track->codec = CodecId::kMp3;
    }
  }
  if ((track->codec == CodecId::kH264 || track->codec == CodecId::kHevc) &&
      track->nal_length_size == 0 && format != Fourcc("avc3") &&
      format != Fourcc("hev1")) {
    return false;  // avc1 / hvc1 need their configuration box
  }
  if (format == Fourcc("avc3") && track->nal_length_size == 0) {
    track->nal_length_size = 4;  // in-band parameter sets, 4-byte lengths
  }
  return true;
}

bool ParseTrak(const uint8_t* data, size_t size, TrackInfo* track) {
  BoxIterator it(data, size);
  uint32_t type = 0;
  const uint8_t* body = nullptr;
  size_t body_size = 0;
  bool have_tkhd = false, have_mdhd = false, have_stsd = false;
  while (it.Next(&type, &body, &body_size)) {
    if (type == Fourcc("tkhd")) {
      Reader r(body, body_size);
      uint8_t version = 0;
      uint32_t flags = 0;
      if (!r.FullBoxHeader(&version, &flags) ||
          !r.Skip(version == 1 ? 16 : 8) || !r.U32(&track->track_id)) {
        return false;
      }
      have_tkhd = true;
    } else if (type == Fourcc("edts")) {
      const uint8_t* elst = nullptr;
      size_t elst_size = 0;
      if (FindChild(body, body_size, Fourcc("elst"), &elst, &elst_size)) {
        Reader r(elst, elst_size);
        uint8_t version = 0;
        uint32_t flags = 0, count = 0;
        if (r.FullBoxHeader(&version, &flags) && r.U32(&count) && count > 0) {
          if (version == 1) {
            uint64_t duration = 0, media_time = 0;
            if (r.U64(&duration) && r.U64(&media_time)) {
              track->edit_media_time = int64_t(media_time);
            }
          } else {
            uint32_t duration = 0, media_time = 0;
            if (r.U32(&duration) && r.U32(&media_time)) {
              track->edit_media_time = int64_t(int32_t(media_time));
            }
          }
        }
      }
    } else if (type == Fourcc("mdia")) {
      BoxIterator mdia(body, body_size);
      uint32_t child = 0;
      const uint8_t* cbody = nullptr;
      size_t csize = 0;
      while (mdia.Next(&child, &cbody, &csize)) {
        if (child == Fourcc("mdhd")) {
          Reader r(cbody, csize);
          uint8_t version = 0;
          uint32_t flags = 0;
          if (!r.FullBoxHeader(&version, &flags) ||
              !r.Skip(version == 1 ? 16 : 8) || !r.U32(&track->timescale) ||
              track->timescale == 0) {
            return false;
          }
          have_mdhd = true;
        } else if (child == Fourcc("minf")) {
          const uint8_t* stbl = nullptr;
          const uint8_t* stsd = nullptr;
          size_t stbl_size = 0, stsd_size = 0;
          if (FindChild(cbody, csize, Fourcc("stbl"), &stbl, &stbl_size) &&
              FindChild(stbl, stbl_size, Fourcc("stsd"), &stsd, &stsd_size)) {
            if (!ParseStsd(stsd, stsd_size, track)) return false;
            have_stsd = true;
          }
        }
      }
      if (!mdia.ok()) return false;
    }
  }
  return it.ok() && have_tkhd && have_mdhd && have_stsd &&
         track->track_id != 0;
}

}  // namespace

const char* CodecName(CodecId codec) {
  switch (codec) {
    case CodecId::kH264: return "h264";
    case CodecId::kHevc: return "hevc";
    case CodecId::kAac: return "aac";
    case CodecId::kMp3: return "mp3";
    case CodecId::kAc3: return "ac3";
    case CodecId::kEac3: return "eac3";
    case CodecId::kOpus: return "opus";
    case CodecId::kFlac: return "flac";
    case CodecId::kVp9: return "vp9";
    case CodecId::kAv1: return "av1";
    case CodecId::kUnknown: break;
  }
  return "unknown";
}

const TrackInfo* InitSegment::Find(uint32_t track_id) const {
  for (const TrackInfo& track : tracks) {
    if (track.track_id == track_id) return &track;
  }
  return nullptr;
}

const TrackInfo* InitSegment::FirstOfKind(TrackKind kind) const {
  for (const TrackInfo& track : tracks) {
    if (track.kind == kind) return &track;
  }
  return nullptr;
}

bool Fmp4Demuxer::Fail(const std::string& message) {
  if (error_.empty()) error_ = message;
  pending_.clear();
  run_samples_.clear();
  moof_open_ = false;
  return false;
}

void Fmp4Demuxer::ResetParserState() {
  pending_.clear();
  run_samples_.clear();
  moof_open_ = false;
  bytes_since_moof_ = 0;
}

void Fmp4Demuxer::Reset() {
  *this = Fmp4Demuxer();
}

bool Fmp4Demuxer::TakeInitChanged() {
  bool changed = init_changed_;
  init_changed_ = false;
  return changed;
}

std::vector<Sample> Fmp4Demuxer::TakeSamples() {
  std::vector<Sample> out;
  out.swap(ready_);
  return out;
}

int64_t* Fmp4Demuxer::NextDts(uint32_t track_id) {
  for (TrackTimeline& timeline : timelines_) {
    if (timeline.track_id == track_id) return &timeline.next_dts;
  }
  return nullptr;
}

bool Fmp4Demuxer::Append(const uint8_t* data, size_t size) {
  if (failed()) return false;
  if (size == 0) return true;
  if (data == nullptr) return Fail("null input");
  pending_.insert(pending_.end(), data, data + size);
  size_t offset = 0;
  while (pending_.size() - offset >= 8) {
    const uint8_t* box = pending_.data() + offset;
    size_t available = pending_.size() - offset;
    uint64_t box_size = (uint64_t(box[0]) << 24) | (uint64_t(box[1]) << 16) |
                        (uint64_t(box[2]) << 8) | box[3];
    uint32_t type = (uint32_t(box[4]) << 24) | (uint32_t(box[5]) << 16) |
                    (uint32_t(box[6]) << 8) | box[7];
    size_t header = 8;
    if (box_size == 1) {
      if (available < 16) break;
      box_size = 0;
      for (int i = 8; i < 16; ++i) box_size = (box_size << 8) | box[i];
      header = 16;
    } else if (box_size == 0) {
      return Fail("top-level box with size 0 is not allowed in a stream");
    }
    if (box_size < header) return Fail("box smaller than its header");
    if (box_size > kMaxBoxSize) return Fail("box too large");
    if (available < box_size) break;
    if (!ParseTopLevelBox(box, size_t(box_size), type, header)) {
      return false;
    }
    offset += size_t(box_size);
  }
  pending_.erase(pending_.begin(), pending_.begin() + long(offset));
  return true;
}

bool Fmp4Demuxer::ParseTopLevelBox(const uint8_t* box, size_t size,
                                   uint32_t type, size_t header_size) {
  if (type == Fourcc("moov")) {
    if (moof_open_) return Fail("moof without mdat before moov");
    if (!ParseMoov(box + header_size, size - header_size)) {
      return Fail("malformed moov");
    }
    return true;
  }
  if (type == Fourcc("moof")) {
    if (!has_init_) return Fail("moof before init segment");
    if (moof_open_) return Fail("moof without mdat");
    return ParseMoof(box, size, header_size);
  }
  if (type == Fourcc("mdat")) {
    if (!moof_open_) return true;  // stray mdat (e.g. progressive file)
    return ResolveMdat(size, box, header_size);
  }
  // ftyp, styp, sidx, emsg, prft, free, skip, uuid, ...
  if (moof_open_) bytes_since_moof_ += size;
  return true;
}

bool Fmp4Demuxer::ParseMoov(const uint8_t* body, size_t size) {
  InitSegment init;
  struct Trex {
    uint32_t track_id, duration, size, flags;
  };
  std::vector<Trex> trex;
  BoxIterator it(body, size);
  uint32_t type = 0;
  const uint8_t* child = nullptr;
  size_t child_size = 0;
  while (it.Next(&type, &child, &child_size)) {
    if (type == Fourcc("trak")) {
      if (init.tracks.size() >= kMaxTracks) return false;
      TrackInfo track;
      if (!ParseTrak(child, child_size, &track)) return false;
      if (init.Find(track.track_id)) return false;  // duplicate id
      init.tracks.push_back(std::move(track));
    } else if (type == Fourcc("mvex")) {
      BoxIterator mvex(child, child_size);
      uint32_t mtype = 0;
      const uint8_t* mbody = nullptr;
      size_t msize = 0;
      while (mvex.Next(&mtype, &mbody, &msize)) {
        if (mtype != Fourcc("trex")) continue;
        Reader r(mbody, msize);
        uint8_t version = 0;
        uint32_t flags = 0, sdi = 0;
        Trex t{};
        if (!r.FullBoxHeader(&version, &flags) || !r.U32(&t.track_id) ||
            !r.U32(&sdi) || !r.U32(&t.duration) || !r.U32(&t.size) ||
            !r.U32(&t.flags)) {
          return false;
        }
        if (trex.size() < kMaxTracks) trex.push_back(t);
      }
      if (!mvex.ok()) return false;
    }
  }
  if (!it.ok() || init.tracks.empty()) return false;
  for (TrackInfo& track : init.tracks) {
    for (const Trex& t : trex) {
      if (t.track_id != track.track_id) continue;
      track.default_sample_duration = t.duration;
      track.default_sample_size = t.size;
      track.default_sample_flags = t.flags;
    }
    if (!NextDts(track.track_id)) {
      timelines_.push_back(TrackTimeline{track.track_id, 0});
    }
  }
  init_ = std::move(init);
  has_init_ = true;
  init_changed_ = true;
  return true;
}

bool Fmp4Demuxer::ParseMoof(const uint8_t* box, size_t size,
                            size_t header_size) {
  run_samples_.clear();
  BoxIterator it(box + header_size, size - header_size);
  uint32_t type = 0;
  const uint8_t* traf = nullptr;
  size_t traf_size = 0;
  uint64_t previous_traf_end = 0;
  bool first_traf = true;
  while (it.Next(&type, &traf, &traf_size)) {
    if (type != Fourcc("traf")) continue;
    const uint8_t* tfhd = nullptr;
    size_t tfhd_size = 0;
    if (!FindChild(traf, traf_size, Fourcc("tfhd"), &tfhd, &tfhd_size)) {
      return Fail("traf without tfhd");
    }
    Reader h(tfhd, tfhd_size);
    uint8_t version = 0;
    uint32_t flags = 0, track_id = 0;
    if (!h.FullBoxHeader(&version, &flags) || !h.U32(&track_id)) {
      return Fail("malformed tfhd");
    }
    const TrackInfo* track = init_.Find(track_id);
    if (!track) return Fail("traf for a track missing from moov");
    if (flags & 0x000001) return Fail("base-data-offset is not supported");
    uint32_t default_duration = track->default_sample_duration;
    uint32_t default_size = track->default_sample_size;
    uint32_t default_flags = track->default_sample_flags;
    if ((flags & 0x000002) && !h.Skip(4)) return Fail("malformed tfhd");
    if ((flags & 0x000008) && !h.U32(&default_duration)) {
      return Fail("malformed tfhd");
    }
    if ((flags & 0x000010) && !h.U32(&default_size)) {
      return Fail("malformed tfhd");
    }
    if ((flags & 0x000020) && !h.U32(&default_flags)) {
      return Fail("malformed tfhd");
    }
    // 14496-12 §8.8.7: without default-base-is-moof only the first traf is
    // based on the moof; later ones continue after the previous traf data.
    uint64_t base = ((flags & 0x020000) || first_traf) ? 0 : previous_traf_end;
    first_traf = false;

    int64_t* next_dts = NextDts(track_id);
    if (!next_dts) return Fail("no timeline for track");
    const uint8_t* tfdt = nullptr;
    size_t tfdt_size = 0;
    if (FindChild(traf, traf_size, Fourcc("tfdt"), &tfdt, &tfdt_size)) {
      Reader t(tfdt, tfdt_size);
      uint8_t tv = 0;
      uint32_t tflags = 0;
      if (!t.FullBoxHeader(&tv, &tflags)) return Fail("malformed tfdt");
      if (tv == 1) {
        uint64_t v = 0;
        if (!t.U64(&v) || v > uint64_t(std::numeric_limits<int64_t>::max() / 2)) {
          return Fail("malformed tfdt");
        }
        *next_dts = int64_t(v);
      } else {
        uint32_t v = 0;
        if (!t.U32(&v)) return Fail("malformed tfdt");
        *next_dts = v;
      }
    }

    uint64_t data_cursor = base;
    BoxIterator runs(traf, traf_size);
    uint32_t rtype = 0;
    const uint8_t* trun = nullptr;
    size_t trun_size = 0;
    while (runs.Next(&rtype, &trun, &trun_size)) {
      if (rtype != Fourcc("trun")) continue;
      Reader r(trun, trun_size);
      uint8_t rv = 0;
      uint32_t rflags = 0, count = 0;
      if (!r.FullBoxHeader(&rv, &rflags) || !r.U32(&count)) {
        return Fail("malformed trun");
      }
      if (count > kMaxSamplesPerFragment ||
          run_samples_.size() + count > kMaxSamplesPerFragment) {
        return Fail("too many samples in fragment");
      }
      if (rflags & 0x000001) {
        uint32_t raw = 0;
        if (!r.U32(&raw)) return Fail("malformed trun");
        int64_t offset = int64_t(base) + int64_t(int32_t(raw));
        if (offset < 0) return Fail("negative data offset");
        data_cursor = uint64_t(offset);
      }
      uint32_t first_flags = 0;
      bool has_first_flags = (rflags & 0x000004) != 0;
      if (has_first_flags && !r.U32(&first_flags)) {
        return Fail("malformed trun");
      }
      size_t per_sample = ((rflags & 0x100) ? 4 : 0) +
                          ((rflags & 0x200) ? 4 : 0) +
                          ((rflags & 0x400) ? 4 : 0) +
                          ((rflags & 0x800) ? 4 : 0);
      if (per_sample && count > r.remaining() / per_sample) {
        return Fail("truncated trun");
      }
      for (uint32_t i = 0; i < count; ++i) {
        uint32_t duration = default_duration, sample_size = default_size;
        uint32_t sample_flags = default_flags, cts_raw = 0;
        if ((rflags & 0x100) && !r.U32(&duration)) return Fail("bad trun");
        if ((rflags & 0x200) && !r.U32(&sample_size)) return Fail("bad trun");
        if ((rflags & 0x400) && !r.U32(&sample_flags)) return Fail("bad trun");
        if ((rflags & 0x800) && !r.U32(&cts_raw)) return Fail("bad trun");
        if (i == 0 && has_first_flags) sample_flags = first_flags;
        int64_t cts = rv == 0 ? int64_t(cts_raw) : int64_t(int32_t(cts_raw));
        if (sample_size > kMaxBoxSize) return Fail("sample too large");
        RunSample sample;
        sample.track_id = track_id;
        sample.dts = *next_dts;
        sample.pts = *next_dts + cts;
        sample.duration = duration;
        sample.keyframe = track->kind == TrackKind::kAudio ||
                          (sample_flags & 0x00010000) == 0;
        sample.offset = data_cursor;
        sample.size = sample_size;
        run_samples_.push_back(sample);
        data_cursor += sample_size;
        *next_dts += duration;
      }
    }
    if (!runs.ok()) return Fail("malformed traf");
    previous_traf_end = data_cursor;
  }
  if (!it.ok()) return Fail("malformed moof");
  moof_open_ = true;
  bytes_since_moof_ = size;
  return true;
}

bool Fmp4Demuxer::ResolveMdat(size_t size, const uint8_t* box,
                              size_t header_size) {
  uint64_t payload_start = bytes_since_moof_ + header_size;
  uint64_t payload_end = bytes_since_moof_ + size;
  const uint8_t* payload = box + header_size;
  for (const RunSample& run : run_samples_) {
    if (run.offset < payload_start || run.offset > payload_end ||
        run.size > payload_end - run.offset) {
      return Fail("sample data outside the mdat that follows its moof");
    }
    Sample sample;
    sample.track_id = run.track_id;
    sample.dts = run.dts;
    sample.pts = run.pts;
    sample.duration = run.duration;
    sample.keyframe = run.keyframe;
    const uint8_t* begin = payload + (run.offset - payload_start);
    sample.data.assign(begin, begin + run.size);
    ready_.push_back(std::move(sample));
  }
  run_samples_.clear();
  moof_open_ = false;
  bytes_since_moof_ = 0;
  return true;
}

}  // namespace rooted_codec
