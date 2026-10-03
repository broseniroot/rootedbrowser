// Offline checks for the portable codec core (app/src/codec): fMP4 demuxer,
// NAL helpers and WebM muxer. Built and driven by codec_core_offline.py.
//
//   codec_core selftest                    synthetic files, error paths, fuzz
//   codec_core demux <in.mp4> <max_chunk>  prints tracks and samples
//   codec_core annexb <in.mp4> <out.h264>  first video track as Annex B
//   codec_core remux <in.webm> <out.webm>  re-mux the first track via WebmMuxer
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "codec/fmp4.h"
#include "codec/nal.h"
#include "codec/webm_muxer.h"

using namespace rooted_codec;
using Bytes = std::vector<uint8_t>;

namespace {

int g_failures = 0;
#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      std::fprintf(stderr, "CHECK failed %s:%d: %s\n", __FILE__,      \
                   __LINE__, #cond);                                  \
      ++g_failures;                                                   \
    }                                                                 \
  } while (0)

uint32_t Crc32(const Bytes& data) {
  uint32_t crc = 0xFFFFFFFFu;
  for (uint8_t b : data) {
    crc ^= b;
    for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return crc ^ 0xFFFFFFFFu;
}

Bytes ReadFile(const char* path) {
  std::ifstream in(path, std::ios::binary);
  return Bytes(std::istreambuf_iterator<char>(in), {});
}

bool WriteFile(const char* path, const Bytes& data) {
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(data.data()), long(data.size()));
  return bool(out);
}

// Deterministic PRNG (xorshift32) so failures reproduce.
struct Rng {
  uint32_t state;
  uint32_t Next() {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
  }
};

// ---- Tiny ISO BMFF writer for synthetic streams ----------------------------
void U8(Bytes* b, uint8_t v) { b->push_back(v); }
void U16(Bytes* b, uint16_t v) { U8(b, uint8_t(v >> 8)); U8(b, uint8_t(v)); }
void U32(Bytes* b, uint32_t v) { U16(b, uint16_t(v >> 16)); U16(b, uint16_t(v)); }
void U64(Bytes* b, uint64_t v) { U32(b, uint32_t(v >> 32)); U32(b, uint32_t(v)); }
void Append(Bytes* b, const Bytes& more) { b->insert(b->end(), more.begin(), more.end()); }
Bytes Box(const char* type, const Bytes& body) {
  Bytes b;
  U32(&b, uint32_t(body.size() + 8));
  b.insert(b.end(), type, type + 4);
  Append(&b, body);
  return b;
}
Bytes FullBox(const char* type, uint8_t version, uint32_t flags, const Bytes& body) {
  Bytes b;
  U8(&b, version);
  U8(&b, uint8_t(flags >> 16)); U8(&b, uint8_t(flags >> 8)); U8(&b, uint8_t(flags));
  Append(&b, body);
  return Box(type, b);
}

const Bytes kSps = {0x67, 0x42, 0xC0, 0x1E, 0xDA, 0x02, 0x80};
const Bytes kPps = {0x68, 0xCE, 0x3C, 0x80};

Bytes AvcC() {
  Bytes b = {1, 0x42, 0xC0, 0x1E, 0xFF, 0xE1};
  U16(&b, uint16_t(kSps.size())); Append(&b, kSps);
  U8(&b, 1);
  U16(&b, uint16_t(kPps.size())); Append(&b, kPps);
  return b;
}

Bytes VideoTrak(uint32_t id) {
  Bytes tkhd; U32(&tkhd, 0); U32(&tkhd, 0); U32(&tkhd, id); tkhd.resize(80, 0);
  Bytes mdhd; U32(&mdhd, 0); U32(&mdhd, 0); U32(&mdhd, 90000); U32(&mdhd, 0); U32(&mdhd, 0);
  Bytes hdlr; U32(&hdlr, 0); hdlr.insert(hdlr.end(), {'v', 'i', 'd', 'e'}); hdlr.resize(21, 0);
  Bytes entry(78, 0);
  entry[7] = 1;                      // data_reference_index
  entry[24] = 0x01; entry[25] = 0x40;  // width 320
  entry[26] = 0x00; entry[27] = 0xF0;  // height 240
  Append(&entry, Box("avcC", AvcC()));
  Bytes stsd; U32(&stsd, 1); Append(&stsd, Box("avc1", entry));
  Bytes stbl = FullBox("stsd", 0, 0, stsd);
  Bytes minf = Box("stbl", stbl);
  Bytes mdia = FullBox("mdhd", 0, 0, mdhd);
  Append(&mdia, FullBox("hdlr", 0, 0, hdlr));
  Append(&mdia, Box("minf", minf));
  Bytes trak = FullBox("tkhd", 0, 3, tkhd);
  Append(&trak, Box("mdia", mdia));
  return Box("trak", trak);
}

Bytes AudioTrak(uint32_t id) {
  Bytes tkhd; U32(&tkhd, 0); U32(&tkhd, 0); U32(&tkhd, id); tkhd.resize(80, 0);
  Bytes mdhd; U32(&mdhd, 0); U32(&mdhd, 0); U32(&mdhd, 44100); U32(&mdhd, 0); U32(&mdhd, 0);
  Bytes hdlr; U32(&hdlr, 0); hdlr.insert(hdlr.end(), {'s', 'o', 'u', 'n'}); hdlr.resize(21, 0);
  Bytes entry(28, 0);
  entry[7] = 1;
  entry[17] = 2;                       // channels
  entry[19] = 16;                      // sample size
  entry[24] = 0xAC; entry[25] = 0x44;  // 44100 << 16
  // esds: ES_Descriptor(3) > DecoderConfig(4, AAC 0x40) > DecSpecificInfo(5)
  Bytes asc = {0x12, 0x10};  // AAC-LC, 44100 Hz, stereo
  Bytes dsi = {0x05, uint8_t(asc.size())}; Append(&dsi, asc);
  Bytes dcd = {0x40, 0x15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}; Append(&dcd, dsi);
  Bytes dcd_full = {0x04, 0x80, 0x80, 0x80, uint8_t(dcd.size())}; Append(&dcd_full, dcd);
  Bytes es = {0, 1, 0}; Append(&es, dcd_full);
  Bytes es_full = {0x03, uint8_t(es.size())}; Append(&es_full, es);
  Append(&entry, FullBox("esds", 0, 0, es_full));
  Bytes stsd; U32(&stsd, 1); Append(&stsd, Box("mp4a", entry));
  Bytes minf = Box("stbl", FullBox("stsd", 0, 0, stsd));
  Bytes mdia = FullBox("mdhd", 0, 0, mdhd);
  Append(&mdia, FullBox("hdlr", 0, 0, hdlr));
  Append(&mdia, Box("minf", minf));
  Bytes trak = FullBox("tkhd", 0, 3, tkhd);
  Append(&trak, Box("mdia", mdia));
  return Box("trak", trak);
}

Bytes InitSegmentBytes() {
  Bytes ftyp = {'i', 's', 'o', '6', 0, 0, 0, 0, 'i', 's', 'o', '6'};
  Bytes moov = VideoTrak(1);
  Append(&moov, AudioTrak(2));
  Bytes trex1; U32(&trex1, 1); U32(&trex1, 1); U32(&trex1, 3000); U32(&trex1, 0); U32(&trex1, 0x00010000);
  Bytes trex2; U32(&trex2, 2); U32(&trex2, 1); U32(&trex2, 1024); U32(&trex2, 0); U32(&trex2, 0);
  Bytes mvex = FullBox("trex", 0, 0, trex1);
  Append(&mvex, FullBox("trex", 0, 0, trex2));
  Append(&moov, Box("mvex", mvex));
  Bytes out = Box("ftyp", ftyp);
  Append(&out, Box("moov", moov));
  return out;
}

// One fragment: video track 1 (3 samples, first is IDR with cts 3000) and
// audio track 2 (2 samples). Sample payloads are length-prefixed NAL units.
struct Fragment {
  Bytes bytes;
  std::vector<Bytes> video;
  std::vector<Bytes> audio;
};

Bytes Nal(uint8_t header, size_t payload, uint8_t fill) {
  Bytes nal = {header};
  nal.resize(payload + 1, fill);
  Bytes sample;
  U32(&sample, uint32_t(nal.size()));
  Append(&sample, nal);
  return sample;
}

Fragment MakeFragment(uint32_t sequence, uint64_t video_dts, uint64_t audio_dts, bool first_is_idr) {
  Fragment f;
  f.video = {Nal(first_is_idr ? 0x65 : 0x41, 40, 1), Nal(0x41, 12, 2), Nal(0x01, 7, 3)};
  f.audio = {Bytes(23, 0x21), Bytes(19, 0x22)};
  auto build = [&](uint32_t video_offset, uint32_t audio_offset) {
    Bytes mfhd; U32(&mfhd, sequence);
    // Video traf: default-base-is-moof, per-sample size + cts (v1, signed).
    Bytes tfhd_v; U32(&tfhd_v, 1);
    Bytes tfdt_v; U64(&tfdt_v, video_dts);
    Bytes trun_v; U32(&trun_v, 3); U32(&trun_v, video_offset);
    U32(&trun_v, first_is_idr ? 0x02000000 : 0x01010000);  // first_sample_flags
    int32_t cts[3] = {3000, 6000, -3000};
    for (int i = 0; i < 3; ++i) { U32(&trun_v, uint32_t(f.video[size_t(i)].size())); U32(&trun_v, uint32_t(cts[i])); }
    Bytes traf_v = FullBox("tfhd", 0, 0x020000, tfhd_v);
    Append(&traf_v, FullBox("tfdt", 1, 0, tfdt_v));
    Append(&traf_v, FullBox("trun", 1, 0x000001 | 0x000004 | 0x000200 | 0x000800, trun_v));
    // Audio traf: default duration from trex, per-sample sizes.
    Bytes tfhd_a; U32(&tfhd_a, 2);
    Bytes tfdt_a; U32(&tfdt_a, uint32_t(audio_dts));
    Bytes trun_a; U32(&trun_a, 2); U32(&trun_a, audio_offset);
    for (const Bytes& s : f.audio) U32(&trun_a, uint32_t(s.size()));
    Bytes traf_a = FullBox("tfhd", 0, 0x020000, tfhd_a);
    Append(&traf_a, FullBox("tfdt", 0, 0, tfdt_a));
    Append(&traf_a, FullBox("trun", 0, 0x000001 | 0x000200, trun_a));
    Bytes moof = FullBox("mfhd", 0, 0, mfhd);
    Append(&moof, Box("traf", traf_v));
    Append(&moof, Box("traf", traf_a));
    return Box("moof", moof);
  };
  Bytes probe = build(0, 0);
  uint32_t video_offset = uint32_t(probe.size() + 8);
  uint32_t video_bytes = 0;
  for (const Bytes& s : f.video) video_bytes += uint32_t(s.size());
  Bytes moof = build(video_offset, video_offset + video_bytes);
  Bytes mdat;
  for (const Bytes& s : f.video) Append(&mdat, s);
  for (const Bytes& s : f.audio) Append(&mdat, s);
  f.bytes = moof;
  Append(&f.bytes, Box("mdat", mdat));
  return f;
}

void FeedInChunks(Fmp4Demuxer* demuxer, const Bytes& data, Rng* rng, size_t max_chunk) {
  size_t pos = 0;
  while (pos < data.size()) {
    size_t n = max_chunk == 0 ? data.size() - pos : 1 + rng->Next() % max_chunk;
    if (n > data.size() - pos) n = data.size() - pos;
    if (!demuxer->Append(data.data() + pos, n)) return;
    pos += n;
  }
}

void TestSyntheticDemux() {
  Bytes init = InitSegmentBytes();
  Fragment f1 = MakeFragment(1, 900000, 441000, true);
  Fragment f2 = MakeFragment(2, 909000, 0, false);  // audio tfdt=0 restarts
  Bytes stream = init;
  Append(&stream, f1.bytes);
  Append(&stream, f2.bytes);
  for (size_t max_chunk : {size_t(0), size_t(1), size_t(3), size_t(17), size_t(4096)}) {
    Fmp4Demuxer d;
    Rng rng{12345};
    FeedInChunks(&d, stream, &rng, max_chunk);
    CHECK(!d.failed());
    if (d.failed()) std::fprintf(stderr, "error: %s\n", d.error().c_str());
    CHECK(d.has_init());
    CHECK(d.TakeInitChanged());
    CHECK(!d.TakeInitChanged());
    CHECK(d.buffered_bytes() == 0);
    const InitSegment& is = d.init();
    CHECK(is.tracks.size() == 2);
    const TrackInfo* v = is.FirstOfKind(TrackKind::kVideo);
    const TrackInfo* a = is.FirstOfKind(TrackKind::kAudio);
    CHECK(v && v->codec == CodecId::kH264 && v->width == 320 && v->height == 240);
    CHECK(v && v->timescale == 90000 && v->nal_length_size == 4 && v->default_sample_duration == 3000);
    CHECK(a && a->codec == CodecId::kAac && a->aac_object_type == 2);
    CHECK(a && a->sample_rate == 44100 && a->channels == 2 && a->timescale == 44100);
    std::vector<Sample> samples = d.TakeSamples();
    CHECK(samples.size() == 10);
    if (samples.size() != 10) continue;
    // Fragment 1, video.
    CHECK(samples[0].track_id == 1 && samples[0].dts == 900000 && samples[0].pts == 903000);
    CHECK(samples[0].keyframe && samples[0].data == f1.video[0]);
    CHECK(samples[1].dts == 903000 && samples[1].pts == 909000 && !samples[1].keyframe);
    CHECK(samples[2].pts == 903000 && samples[2].data == f1.video[2]);
    // Fragment 1, audio.
    CHECK(samples[3].track_id == 2 && samples[3].dts == 441000 && samples[3].duration == 1024);
    CHECK(samples[4].dts == 442024 && samples[4].keyframe && samples[4].data == f1.audio[1]);
    // Fragment 2: video continues from its tfdt, first sample not a keyframe.
    CHECK(samples[5].dts == 909000 && !samples[5].keyframe);
    CHECK(samples[8].track_id == 2 && samples[8].dts == 0);
    // NAL helpers on the demuxed samples.
    CHECK(H264SampleHasIdr(samples[0].data.data(), samples[0].data.size(), 4));
    CHECK(!H264SampleHasIdr(samples[5].data.data(), samples[5].data.size(), 4));
    Bytes annexb;
    CHECK(LengthPrefixedToAnnexB(samples[1].data.data(), samples[1].data.size(), 4, &annexb));
    CHECK(annexb.size() == samples[1].data.size() && annexb[3] == 1 && annexb[4] == 0x41);
  }
  // A new init segment mid-stream (quality switch) is reported again.
  Fmp4Demuxer d;
  CHECK(d.Append(stream.data(), stream.size()));
  CHECK(d.TakeInitChanged());
  CHECK(d.Append(init.data(), init.size()));
  CHECK(d.TakeInitChanged());
  // ResetParserState drops a half-received fragment but keeps the init.
  CHECK(d.Append(f1.bytes.data(), f1.bytes.size() / 2));
  CHECK(d.buffered_bytes() > 0);
  d.ResetParserState();
  CHECK(d.buffered_bytes() == 0 && d.has_init());
  d.TakeSamples();
  CHECK(d.Append(f2.bytes.data(), f2.bytes.size()));
  CHECK(d.TakeSamples().size() == 5);
}

void TestDemuxErrors() {
  {
    Fmp4Demuxer d;  // moof before moov
    Fragment f = MakeFragment(1, 0, 0, true);
    CHECK(!d.Append(f.bytes.data(), f.bytes.size()));
    CHECK(d.failed());
    CHECK(!d.Append(f.bytes.data(), 1));  // stays failed until Reset
    d.Reset();
    CHECK(!d.failed() && !d.has_init());
  }
  {
    Fmp4Demuxer d;  // size smaller than header
    Bytes bad = {0, 0, 0, 4, 'f', 'r', 'e', 'e'};
    CHECK(!d.Append(bad.data(), bad.size()));
  }
  {
    Fmp4Demuxer d;  // size 0 at top level
    Bytes bad = {0, 0, 0, 0, 'm', 'd', 'a', 't'};
    CHECK(!d.Append(bad.data(), bad.size()));
  }
  {
    Fmp4Demuxer d;  // box larger than the cap
    Bytes bad = {0x7F, 0xFF, 0xFF, 0xFF, 'm', 'd', 'a', 't'};
    CHECK(!d.Append(bad.data(), bad.size()));
  }
  {
    Fmp4Demuxer d;  // sample offsets pointing past the mdat
    Bytes init = InitSegmentBytes();
    Fragment f = MakeFragment(1, 0, 0, true);
    Bytes cut = f.bytes;
    // Shrink the mdat by 4 bytes and fix its size field.
    size_t mdat_at = 0;
    for (size_t i = 0; i + 8 <= cut.size(); ++i) {
      if (cut[i + 4] == 'm' && cut[i + 5] == 'd' && cut[i + 6] == 'a' && cut[i + 7] == 't') { mdat_at = i; break; }
    }
    uint32_t mdat_size = (uint32_t(cut[mdat_at]) << 24) | (uint32_t(cut[mdat_at + 1]) << 16) |
                         (uint32_t(cut[mdat_at + 2]) << 8) | cut[mdat_at + 3];
    mdat_size -= 4;
    cut[mdat_at] = uint8_t(mdat_size >> 24); cut[mdat_at + 1] = uint8_t(mdat_size >> 16);
    cut[mdat_at + 2] = uint8_t(mdat_size >> 8); cut[mdat_at + 3] = uint8_t(mdat_size);
    cut.resize(cut.size() - 4);
    CHECK(d.Append(init.data(), init.size()));
    CHECK(!d.Append(cut.data(), cut.size()));
  }
  // NAL helpers reject malformed prefixes.
  Bytes out;
  Bytes truncated = {0, 0, 0, 9, 0x65, 1};
  CHECK(!LengthPrefixedToAnnexB(truncated.data(), truncated.size(), 4, &out) && out.empty());
  Bytes zero = {0, 0, 0, 0};
  CHECK(!LengthPrefixedToAnnexB(zero.data(), zero.size(), 4, &out));
  CHECK(!LengthPrefixedToAnnexB(zero.data(), zero.size(), 3, &out));
  CHECK(AvcConfigToAnnexB(AvcC(), &out) && out.size() == 8 + kSps.size() + kPps.size());
  Bytes bad_avcc = AvcC();
  bad_avcc.resize(bad_avcc.size() - 2);
  Bytes out2;
  CHECK(!AvcConfigToAnnexB(bad_avcc, &out2) && out2.empty());
}

void TestFuzz() {
  Bytes stream = InitSegmentBytes();
  Append(&stream, MakeFragment(1, 0, 0, true).bytes);
  Append(&stream, MakeFragment(2, 9000, 2048, false).bytes);
  Rng rng{0xC0DEC};
  size_t parsed_ok = 0;
  for (int iteration = 0; iteration < 4000; ++iteration) {
    Bytes mutated = stream;
    int edits = 1 + int(rng.Next() % 8);
    for (int e = 0; e < edits; ++e) {
      size_t at = rng.Next() % mutated.size();
      switch (rng.Next() % 4) {
        case 0: mutated[at] = uint8_t(rng.Next()); break;
        case 1: mutated[at] ^= uint8_t(1u << (rng.Next() % 8)); break;
        case 2: mutated[at] = 0xFF; break;
        default: mutated.resize(at + 1); break;
      }
      if (mutated.empty()) break;
    }
    Fmp4Demuxer d;
    FeedInChunks(&d, mutated, &rng, 1 + rng.Next() % 64);
    for (const Sample& s : d.TakeSamples()) {
      CHECK(s.data.size() <= mutated.size());
      Bytes annexb;
      if (const TrackInfo* t = d.init().Find(s.track_id)) {
        if (t->nal_length_size) {
          LengthPrefixedToAnnexB(s.data.data(), s.data.size(), t->nal_length_size, &annexb);
          H264SampleHasIdr(s.data.data(), s.data.size(), t->nal_length_size);
          HevcSampleHasIrap(s.data.data(), s.data.size(), t->nal_length_size);
        }
      }
    }
    if (d.has_init()) {
      for (const TrackInfo& t : d.init().tracks) {
        Bytes cfg;
        AvcConfigToAnnexB(t.codec_config, &cfg);
        HevcConfigToAnnexB(t.codec_config, &cfg);
      }
    }
    if (!d.failed()) ++parsed_ok;
  }
  std::printf("fuzz: 4000 mutated streams, %zu parsed without error, no crash\n", parsed_ok);
}

// ---- Minimal EBML reader (test side only) ----------------------------------
struct EbmlReader {
  const Bytes& data;
  size_t pos;
  bool ReadVint(uint64_t* value, bool keep_marker, int* length_out) {
    if (pos >= data.size()) return false;
    uint8_t first = data[pos];
    int length = 1;
    while (length <= 8 && !(first & (0x80 >> (length - 1)))) ++length;
    if (length > 8 || pos + size_t(length) > data.size()) return false;
    uint64_t v = keep_marker ? first : (first & (0xFF >> length));
    for (int i = 1; i < length; ++i) v = (v << 8) | data[pos + size_t(i)];
    pos += size_t(length);
    *value = v;
    if (length_out) *length_out = length;
    return true;
  }
  bool Element(uint32_t* id, uint64_t* size, bool* unknown) {
    uint64_t raw_id = 0, raw_size = 0;
    int size_length = 0;
    if (!ReadVint(&raw_id, true, nullptr) || !ReadVint(&raw_size, false, &size_length)) return false;
    *id = uint32_t(raw_id);
    *unknown = raw_size == ((uint64_t(1) << (7 * size_length)) - 1);
    *size = *unknown ? data.size() - pos : raw_size;
    return pos + *size <= data.size();
  }
};

uint64_t ReadUintPayload(const Bytes& d, size_t at, uint64_t size) {
  uint64_t v = 0;
  for (uint64_t i = 0; i < size; ++i) v = (v << 8) | d[at + i];
  return v;
}

struct ParsedWebm {
  WebmTrackConfig config;
  std::vector<WebmFrame> frames;
  std::vector<int64_t> cluster_timecodes;
  size_t block_groups = 0;
  bool segment_unknown_size = false;
};

// Walks EBML / Segment / Info / Tracks / Cluster and collects frames of
// track 1. Durations come from BlockDuration or from the next frame.
bool ParseWebm(const Bytes& d, ParsedWebm* out) {
  EbmlReader r{d, 0};
  uint32_t id = 0;
  uint64_t size = 0;
  bool unknown = false;
  if (!r.Element(&id, &size, &unknown) || id != 0x1A45DFA3) return false;
  r.pos += size_t(size);
  if (!r.Element(&id, &size, &unknown) || id != 0x18538067) return false;
  out->segment_unknown_size = unknown;
  size_t segment_end = r.pos + size_t(size);
  std::vector<int64_t> pending_durations;
  while (r.pos < segment_end) {
    if (!r.Element(&id, &size, &unknown)) return false;
    size_t body = r.pos, end = r.pos + size_t(size);
    if (id == 0x1654AE6B) {  // Tracks > TrackEntry
      EbmlReader t{d, body};
      while (t.pos < end) {
        uint32_t tid; uint64_t tsize; bool tu;
        if (!t.Element(&tid, &tsize, &tu)) return false;
        if (tid == 0xAE) {
          EbmlReader e{d, t.pos};
          size_t eend = t.pos + size_t(tsize);
          while (e.pos < eend) {
            uint32_t eid; uint64_t esize; bool eu;
            if (!e.Element(&eid, &esize, &eu)) return false;
            if (eid == 0x83) out->config.type = ReadUintPayload(d, e.pos, esize) == 1 ? WebmTrackConfig::Type::kVideo : WebmTrackConfig::Type::kAudio;
            if (eid == 0x86) out->config.codec_id.assign(d.begin() + long(e.pos), d.begin() + long(e.pos + esize));
            if (eid == 0x63A2) out->config.codec_private.assign(d.begin() + long(e.pos), d.begin() + long(e.pos + esize));
            if (eid == 0x56AA) out->config.codec_delay_ns = ReadUintPayload(d, e.pos, esize);
            if (eid == 0x56BB) out->config.seek_preroll_ns = ReadUintPayload(d, e.pos, esize);
            if (eid == 0xE0 || eid == 0xE1) {
              EbmlReader m{d, e.pos};
              size_t mend = e.pos + size_t(esize);
              while (m.pos < mend) {
                uint32_t mid; uint64_t msize; bool mu;
                if (!m.Element(&mid, &msize, &mu)) return false;
                if (mid == 0xB0) out->config.width = uint32_t(ReadUintPayload(d, m.pos, msize));
                if (mid == 0xBA) out->config.height = uint32_t(ReadUintPayload(d, m.pos, msize));
                if (mid == 0x9F) out->config.channels = uint32_t(ReadUintPayload(d, m.pos, msize));
                if (mid == 0xB5 && msize == 8) {
                  uint64_t bits = ReadUintPayload(d, m.pos, 8);
                  std::memcpy(&out->config.sample_rate, &bits, 8);
                } else if (mid == 0xB5 && msize == 4) {
                  uint32_t bits = uint32_t(ReadUintPayload(d, m.pos, 4));
                  float f; std::memcpy(&f, &bits, 4);
                  out->config.sample_rate = f;
                }
                m.pos += size_t(msize);
              }
            }
            e.pos += size_t(esize);
          }
          break;  // first track only
        }
        t.pos += size_t(tsize);
      }
    } else if (id == 0x1F43B675) {  // Cluster
      EbmlReader c{d, body};
      int64_t cluster_tc = 0;
      size_t cend = unknown ? segment_end : end;
      while (c.pos < cend) {
        uint32_t cid; uint64_t csize; bool cu;
        size_t element_start = c.pos;
        if (!c.Element(&cid, &csize, &cu)) return false;
        if (unknown && cid == 0x1F43B675) { c.pos = element_start; end = element_start; break; }
        auto add_block = [&](size_t at, uint64_t bsize, bool simple, int64_t duration) {
          EbmlReader b{d, at};
          uint64_t track = 0;
          if (!b.ReadVint(&track, false, nullptr) || b.pos + 3 > at + bsize) return;
          int16_t rel = int16_t((d[b.pos] << 8) | d[b.pos + 1]);
          uint8_t flags = d[b.pos + 2];
          WebmFrame f;
          f.timestamp_ns = (cluster_tc + rel) * 1000000;
          f.keyframe = simple ? (flags & 0x80) != 0 : true;
          f.data.assign(d.begin() + long(b.pos + 3), d.begin() + long(at + bsize));
          if (track == 1) {
            out->frames.push_back(f);
            pending_durations.push_back(duration);
          }
        };
        if (cid == 0xE7) {
          cluster_tc = int64_t(ReadUintPayload(d, c.pos, csize));
          out->cluster_timecodes.push_back(cluster_tc);
        } else if (cid == 0xA3) {
          add_block(c.pos, csize, true, -1);
        } else if (cid == 0xA0) {
          ++out->block_groups;
          EbmlReader g{d, c.pos};
          size_t gend = c.pos + size_t(csize);
          size_t block_at = 0; uint64_t block_size = 0; int64_t duration = -1; bool reference = false;
          int64_t discard = 0;
          while (g.pos < gend) {
            uint32_t gid; uint64_t gsize; bool gu;
            if (!g.Element(&gid, &gsize, &gu)) return false;
            if (gid == 0xA1) { block_at = g.pos; block_size = gsize; }
            if (gid == 0x9B) duration = int64_t(ReadUintPayload(d, g.pos, gsize)) * 1000000;
            if (gid == 0xFB) reference = true;
            if (gid == 0x75A2) {
              uint64_t raw = ReadUintPayload(d, g.pos, gsize);
              int shift = int(64 - 8 * gsize);
              discard = gsize ? int64_t(raw << shift) >> shift : 0;
            }
            g.pos += size_t(gsize);
          }
          if (block_at) {
            add_block(block_at, block_size, false, duration);
            out->frames.back().keyframe = !reference;
            out->frames.back().discard_padding_ns = discard;
          }
        }
        c.pos += size_t(csize);
      }
      if (unknown) { r.pos = c.pos; continue; }
    }
    r.pos = end;
  }
  for (size_t i = 0; i < out->frames.size(); ++i) {
    int64_t duration = pending_durations[i];
    if (duration < 0) {
      duration = i + 1 < out->frames.size()
                     ? out->frames[i + 1].timestamp_ns - out->frames[i].timestamp_ns
                     : (out->config.type == WebmTrackConfig::Type::kAudio ? 20000000 : 33000000);
    }
    out->frames[i].duration_ns = uint64_t(duration);
  }
  return true;
}

void TestWebmMuxer() {
  WebmTrackConfig video;
  video.type = WebmTrackConfig::Type::kVideo;
  video.codec_id = "V_VP8";
  video.width = 1280;
  video.height = 720;
  WebmMuxer muxer(video);
  Bytes init = muxer.InitSegment();
  std::vector<WebmFrame> frames;
  for (int i = 0; i < 70; ++i) {
    WebmFrame f;
    f.timestamp_ns = 1000000000LL + int64_t(i) * 16666667;  // 60 fps from 1 s
    f.duration_ns = 16666667;
    f.keyframe = i % 30 == 0;
    f.data = Bytes(size_t(10 + i), uint8_t(i));
    frames.push_back(f);
  }
  Bytes media;
  CHECK(muxer.MediaSegment(frames, &media));
  Bytes all = init;
  Append(&all, media);
  ParsedWebm parsed;
  CHECK(ParseWebm(all, &parsed));
  CHECK(parsed.segment_unknown_size);
  CHECK(parsed.config.codec_id == "V_VP8" && parsed.config.width == 1280 && parsed.config.height == 720);
  CHECK(parsed.frames.size() == frames.size());
  CHECK(parsed.cluster_timecodes.size() == 3);  // a cluster per keyframe
  CHECK(parsed.block_groups == 3);              // last frame of each cluster
  for (size_t i = 0; i < parsed.frames.size() && i < frames.size(); ++i) {
    CHECK(parsed.frames[i].data == frames[i].data);
    CHECK(parsed.frames[i].keyframe == frames[i].keyframe);
    int64_t expected_ms = (frames[i].timestamp_ns + 500000) / 1000000;
    CHECK(parsed.frames[i].timestamp_ns == expected_ms * 1000000);
  }
  CHECK(parsed.frames.back().duration_ns == 17000000);
  // Backwards or negative timestamps are rejected without output.
  Bytes rejected;
  std::vector<WebmFrame> back = {frames[0]};
  CHECK(!muxer.MediaSegment(back, &rejected) && rejected.empty());
  WebmMuxer fresh(video);
  std::vector<WebmFrame> negative = {frames[0]};
  negative[0].timestamp_ns = -5;
  CHECK(!fresh.MediaSegment(negative, &rejected) && rejected.empty());
  // Long gap: relative timecode would overflow int16 -> new cluster.
  WebmMuxer audio_muxer([] {
    WebmTrackConfig a;
    a.type = WebmTrackConfig::Type::kAudio;
    a.codec_id = "A_OPUS";
    a.codec_private = BuildOpusHead(2, 312, 44100);
    a.codec_delay_ns = 6500000;
    a.seek_preroll_ns = 80000000;
    return a;
  }());
  std::vector<WebmFrame> audio(2);
  audio[0].timestamp_ns = 0; audio[0].duration_ns = 20000000; audio[0].data = {1};
  audio[1].timestamp_ns = 40000000000LL; audio[1].duration_ns = 20000000; audio[1].data = {2};
  Bytes audio_all = audio_muxer.InitSegment();
  CHECK(audio_muxer.MediaSegment(audio, &audio_all));
  ParsedWebm parsed_audio;
  CHECK(ParseWebm(audio_all, &parsed_audio));
  CHECK(parsed_audio.cluster_timecodes.size() == 2);
  CHECK(parsed_audio.config.codec_delay_ns == 6500000 && parsed_audio.config.seek_preroll_ns == 80000000);
  CHECK(parsed_audio.config.sample_rate == 48000.0 && parsed_audio.config.channels == 2);
  Bytes head = BuildOpusHead(2, 312, 44100);
  CHECK(head.size() == 19 && head[9] == 2 && head[10] == 0x38 && head[11] == 0x01);
  CHECK(parsed_audio.config.codec_private == head);
}

int SelfTest() {
  TestSyntheticDemux();
  TestDemuxErrors();
  TestWebmMuxer();
  TestFuzz();
  if (g_failures) {
    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("selftest OK\n");
  return 0;
}

int Demux(const char* path, size_t max_chunk) {
  Bytes data = ReadFile(path);
  Fmp4Demuxer d;
  Rng rng{777};
  FeedInChunks(&d, data, &rng, max_chunk);
  if (d.failed()) {
    std::fprintf(stderr, "demux error: %s\n", d.error().c_str());
    return 1;
  }
  for (const TrackInfo& t : d.init().tracks) {
    std::printf("T %u %s %s %s %u %u %u %u %u %u %u\n", t.track_id,
                t.kind == TrackKind::kVideo ? "video" : t.kind == TrackKind::kAudio ? "audio" : "other",
                CodecName(t.codec), t.fourcc.c_str(), t.timescale, t.width, t.height,
                t.channels, t.sample_rate, t.nal_length_size, t.aac_object_type);
  }
  for (const Sample& s : d.TakeSamples()) {
    std::printf("S %u %lld %lld %u %d %zu %08x\n", s.track_id, (long long)s.dts,
                (long long)s.pts, s.duration, s.keyframe ? 1 : 0, s.data.size(), Crc32(s.data));
  }
  return 0;
}

int ToAnnexB(const char* in, const char* out_path) {
  Bytes data = ReadFile(in);
  Fmp4Demuxer d;
  if (!d.Append(data.data(), data.size())) return 1;
  const TrackInfo* video = d.init().FirstOfKind(TrackKind::kVideo);
  if (!video || video->codec != CodecId::kH264) return 1;
  Bytes out;
  if (!AvcConfigToAnnexB(video->codec_config, &out)) return 1;
  size_t idr_mismatch = 0, samples = 0;
  for (const Sample& s : d.TakeSamples()) {
    if (s.track_id != video->track_id) continue;
    ++samples;
    if (H264SampleHasIdr(s.data.data(), s.data.size(), video->nal_length_size) != s.keyframe) ++idr_mismatch;
    if (!LengthPrefixedToAnnexB(s.data.data(), s.data.size(), video->nal_length_size, &out)) return 1;
  }
  std::printf("annexb samples=%zu idr_mismatch=%zu\n", samples, idr_mismatch);
  return WriteFile(out_path, out) && idr_mismatch == 0 ? 0 : 1;
}

int Remux(const char* in, const char* out_path) {
  ParsedWebm parsed;
  if (!ParseWebm(ReadFile(in), &parsed) || parsed.frames.empty()) return 1;
  WebmMuxer muxer(parsed.config);
  Bytes out = muxer.InitSegment();
  // Feed in several media segments, like successive appends.
  for (size_t i = 0; i < parsed.frames.size(); i += 7) {
    std::vector<WebmFrame> part(parsed.frames.begin() + long(i),
                                parsed.frames.begin() + long(std::min(parsed.frames.size(), i + 7)));
    if (!muxer.MediaSegment(part, &out)) return 1;
  }
  std::printf("remux frames=%zu codec=%s\n", parsed.frames.size(), parsed.config.codec_id.c_str());
  return WriteFile(out_path, out) ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 2 && std::strcmp(argv[1], "selftest") == 0) return SelfTest();
  if (argc == 4 && std::strcmp(argv[1], "demux") == 0) return Demux(argv[2], size_t(std::strtoul(argv[3], nullptr, 10)));
  if (argc == 4 && std::strcmp(argv[1], "annexb") == 0) return ToAnnexB(argv[2], argv[3]);
  if (argc == 4 && std::strcmp(argv[1], "remux") == 0) return Remux(argv[2], argv[3]);
  std::fprintf(stderr, "usage: codec_core selftest | demux <mp4> <max_chunk> | annexb <mp4> <out> | remux <webm> <out>\n");
  return 2;
}
