// See mp4_file.h. ISO/IEC 14496-12 §8.6 / §8.7 sample tables.
#include "codec/mp4_file.h"

#include <algorithm>

namespace rooted_codec {
namespace {

constexpr uint32_t Fourcc(const char (&s)[5]) {
  return (uint32_t(uint8_t(s[0])) << 24) | (uint32_t(uint8_t(s[1])) << 16) |
         (uint32_t(uint8_t(s[2])) << 8) | uint32_t(uint8_t(s[3]));
}

uint32_t Be32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
         (uint32_t(p[2]) << 8) | p[3];
}
uint64_t Be64(const uint8_t* p) { return (uint64_t(Be32(p)) << 32) | Be32(p + 4); }

struct Span {
  const uint8_t* data = nullptr;
  size_t size = 0;
};

// Child box iterator over a container body.
bool NextBox(Span* rest, uint32_t* type, Span* body) {
  if (rest->size < 8) return false;
  uint64_t size = Be32(rest->data);
  *type = Be32(rest->data + 4);
  size_t header = 8;
  if (size == 1) {
    if (rest->size < 16) return false;
    size = Be64(rest->data + 8);
    header = 16;
  } else if (size == 0) {
    size = rest->size;
  }
  if (size < header || size > rest->size) return false;
  body->data = rest->data + header;
  body->size = size_t(size - header);
  rest->data += size;
  rest->size -= size_t(size);
  return true;
}

bool Find(Span container, uint32_t wanted, Span* body) {
  uint32_t type = 0;
  Span child;
  while (NextBox(&container, &type, &child)) {
    if (type == wanted) {
      *body = child;
      return true;
    }
  }
  return false;
}

struct Tables {
  uint32_t track_id = 0;
  uint32_t timescale = 0;
  bool audio_or_video = false;
  bool all_sync = true;  // no stss
  Span stts, ctts, stsc, stsz, stz2, stco, co64, stss;
};

bool ReadTrak(Span trak, Tables* t) {
  Span tkhd, mdia, mdhd, hdlr, minf, stbl;
  if (!Find(trak, Fourcc("tkhd"), &tkhd) || tkhd.size < 24) return false;
  uint8_t version = tkhd.data[0];
  size_t id_at = version == 1 ? 4 + 16 : 4 + 8;
  if (tkhd.size < id_at + 4) return false;
  t->track_id = Be32(tkhd.data + id_at);
  if (!Find(trak, Fourcc("mdia"), &mdia) || !Find(mdia, Fourcc("mdhd"), &mdhd)) {
    return false;
  }
  size_t ts_at = mdhd.data[0] == 1 ? 4 + 16 : 4 + 8;
  if (mdhd.size < ts_at + 4) return false;
  t->timescale = Be32(mdhd.data + ts_at);
  if (Find(mdia, Fourcc("hdlr"), &hdlr) && hdlr.size >= 12) {
    uint32_t handler = Be32(hdlr.data + 8);
    t->audio_or_video = handler == Fourcc("vide") || handler == Fourcc("soun");
  }
  if (!Find(mdia, Fourcc("minf"), &minf) || !Find(minf, Fourcc("stbl"), &stbl)) {
    return false;
  }
  Find(stbl, Fourcc("stts"), &t->stts);
  Find(stbl, Fourcc("ctts"), &t->ctts);
  Find(stbl, Fourcc("stsc"), &t->stsc);
  Find(stbl, Fourcc("stsz"), &t->stsz);
  Find(stbl, Fourcc("stz2"), &t->stz2);
  Find(stbl, Fourcc("stco"), &t->stco);
  Find(stbl, Fourcc("co64"), &t->co64);
  if (Find(stbl, Fourcc("stss"), &t->stss)) t->all_sync = false;
  return true;
}

// Full-box tables: version/flags (4) + entry count (4) + entries.
bool Entries(Span box, size_t entry_size, size_t extra_header, uint32_t* count,
             const uint8_t** first) {
  if (box.size < 8 + extra_header) return false;
  *count = Be32(box.data + 4 + extra_header);
  size_t start = 8 + extra_header;
  if (entry_size && *count > (box.size - start) / entry_size) return false;
  *first = box.data + start;
  return true;
}

bool BuildTrack(const Tables& t, std::vector<Mp4SampleRef>* out,
                std::string* error) {
  auto bad = [error](const char* what) {
    *error = std::string("mp4: bad ") + what;
    return false;
  };
  // Sample sizes.
  std::vector<uint32_t> sizes;
  if (t.stsz.data) {
    if (t.stsz.size < 12) return bad("stsz");
    uint32_t fixed = Be32(t.stsz.data + 4);
    uint32_t count = Be32(t.stsz.data + 8);
    if (count > Mp4File::kMaxSamples) return bad("stsz count");
    if (fixed) {
      sizes.assign(count, fixed);
    } else {
      if (count > (t.stsz.size - 12) / 4) return bad("stsz");
      sizes.resize(count);
      for (uint32_t i = 0; i < count; ++i) sizes[i] = Be32(t.stsz.data + 12 + 4 * i);
    }
  } else if (t.stz2.data) {
    if (t.stz2.size < 12) return bad("stz2");
    uint8_t field = t.stz2.data[7];
    uint32_t count = Be32(t.stz2.data + 8);
    if (count > Mp4File::kMaxSamples || (field != 4 && field != 8 && field != 16)) {
      return bad("stz2");
    }
    size_t bytes = (size_t(count) * field + 7) / 8;
    if (bytes > t.stz2.size - 12) return bad("stz2");
    sizes.resize(count);
    const uint8_t* p = t.stz2.data + 12;
    for (uint32_t i = 0; i < count; ++i) {
      if (field == 16) sizes[i] = uint32_t((p[2 * i] << 8) | p[2 * i + 1]);
      else if (field == 8) sizes[i] = p[i];
      else sizes[i] = (i & 1) ? (p[i / 2] & 0x0F) : (p[i / 2] >> 4);
    }
  } else {
    return bad("sample sizes (no stsz)");
  }
  const size_t n = sizes.size();
  if (n == 0) return true;
  // Chunk offsets.
  std::vector<uint64_t> chunks;
  uint32_t count = 0;
  const uint8_t* e = nullptr;
  if (t.stco.data) {
    if (!Entries(t.stco, 4, 0, &count, &e)) return bad("stco");
    chunks.resize(count);
    for (uint32_t i = 0; i < count; ++i) chunks[i] = Be32(e + 4 * i);
  } else if (t.co64.data) {
    if (!Entries(t.co64, 8, 0, &count, &e)) return bad("co64");
    chunks.resize(count);
    for (uint32_t i = 0; i < count; ++i) chunks[i] = Be64(e + 8 * i);
  } else {
    return bad("chunk offsets");
  }
  // Sample-to-chunk -> per-sample offset.
  if (!t.stsc.data || !Entries(t.stsc, 12, 0, &count, &e) || count == 0) {
    return bad("stsc");
  }
  std::vector<Mp4SampleRef> track(n);
  size_t sample = 0;
  for (uint32_t i = 0; i < count && sample < n; ++i) {
    uint32_t first_chunk = Be32(e + 12 * i);
    uint32_t per_chunk = Be32(e + 12 * i + 4);
    uint32_t next_first = i + 1 < count ? Be32(e + 12 * (i + 1))
                                        : uint32_t(chunks.size() + 1);
    if (first_chunk == 0 || next_first < first_chunk || per_chunk == 0 ||
        per_chunk > Mp4File::kMaxSamples) {
      return bad("stsc entry");
    }
    for (uint32_t c = first_chunk; c < next_first && sample < n; ++c) {
      if (c - 1 >= chunks.size()) return bad("stsc chunk index");
      uint64_t offset = chunks[c - 1];
      for (uint32_t k = 0; k < per_chunk && sample < n; ++k) {
        track[sample].offset = offset;
        track[sample].size = sizes[sample];
        offset += sizes[sample];
        ++sample;
      }
    }
  }
  if (sample != n) return bad("stsc does not cover all samples");
  // Decode times.
  if (!t.stts.data || !Entries(t.stts, 8, 0, &count, &e)) return bad("stts");
  int64_t dts = 0;
  sample = 0;
  for (uint32_t i = 0; i < count && sample < n; ++i) {
    uint32_t run = Be32(e + 8 * i), delta = Be32(e + 8 * i + 4);
    for (uint32_t k = 0; k < run && sample < n; ++k) {
      track[sample].dts = dts;
      track[sample].duration = delta;
      dts += delta;
      ++sample;
    }
  }
  for (; sample < n; ++sample) {  // short stts: repeat the last delta
    track[sample].dts = dts;
    track[sample].duration = sample ? track[sample - 1].duration : 0;
    dts += track[sample].duration;
  }
  // Composition offsets.
  for (size_t i = 0; i < n; ++i) track[i].pts = track[i].dts;
  if (t.ctts.data) {
    if (!Entries(t.ctts, 8, 0, &count, &e)) return bad("ctts");
    bool signed_offsets = t.ctts.data[0] == 1;
    sample = 0;
    for (uint32_t i = 0; i < count && sample < n; ++i) {
      uint32_t run = Be32(e + 8 * i), raw = Be32(e + 8 * i + 4);
      int64_t off = signed_offsets ? int64_t(int32_t(raw)) : int64_t(raw);
      for (uint32_t k = 0; k < run && sample < n; ++k) {
        track[sample++].pts += off;
      }
    }
  }
  // Sync samples.
  if (t.all_sync) {
    for (auto& s : track) s.keyframe = true;
  } else {
    if (!Entries(t.stss, 4, 0, &count, &e)) return bad("stss");
    for (uint32_t i = 0; i < count; ++i) {
      uint32_t index = Be32(e + 4 * i);
      if (index >= 1 && index <= n) track[index - 1].keyframe = true;
    }
  }
  for (auto& s : track) s.track_id = t.track_id;
  if (out->size() + n > Mp4File::kMaxSamples) return bad("too many samples");
  out->insert(out->end(), track.begin(), track.end());
  return true;
}

}  // namespace

bool Mp4File::FindMoov(const uint8_t* data, size_t size, uint64_t file_size,
                       uint64_t* moov_offset, uint64_t* moov_size,
                       uint64_t* need) {
  uint64_t pos = 0;
  *need = 0;
  while (pos + 8 <= file_size) {
    if (pos + 16 > size) {
      *need = pos + 16;
      return false;
    }
    const uint8_t* p = data + pos;
    uint64_t box = Be32(p);
    uint32_t type = Be32(p + 4);
    if (box == 1) box = Be64(p + 8);
    else if (box == 0) box = file_size - pos;
    if (box < 8) return false;
    if (type == Fourcc("moov")) {
      *moov_offset = pos;
      *moov_size = box;
      *need = pos + box;
      return true;
    }
    pos += box;
  }
  return false;
}

bool Mp4File::IndexMoov(const uint8_t* moov_box, size_t moov_size,
                        Mp4FileIndex* index, std::string* error) {
  Span whole{moov_box, moov_size};
  uint32_t type = 0;
  Span moov;
  if (!NextBox(&whole, &type, &moov) || type != Fourcc("moov")) {
    *error = "mp4: no moov";
    return false;
  }
  Span mvex;
  index->fragmented = Find(moov, Fourcc("mvex"), &mvex);
  index->samples.clear();
  Span rest = moov;
  Span trak;
  while (NextBox(&rest, &type, &trak)) {
    if (type != Fourcc("trak")) continue;
    Tables t;
    if (!ReadTrak(trak, &t)) {
      *error = "mp4: bad trak";
      return false;
    }
    if (!t.audio_or_video || t.timescale == 0) continue;
    if (!BuildTrack(t, &index->samples, error)) return false;
  }
  // Interleave by decode time in seconds (stable per track).
  std::vector<uint32_t> scales;
  rest = moov;
  std::vector<std::pair<uint32_t, uint32_t>> ts;  // track id, timescale
  while (NextBox(&rest, &type, &trak)) {
    Tables t;
    if (type == Fourcc("trak") && ReadTrak(trak, &t)) ts.push_back({t.track_id, t.timescale});
  }
  auto scale_of = [&ts](uint32_t id) -> double {
    for (auto& p : ts) if (p.first == id) return p.second ? double(p.second) : 1.0;
    return 1.0;
  };
  std::stable_sort(index->samples.begin(), index->samples.end(),
                   [&](const Mp4SampleRef& a, const Mp4SampleRef& b) {
                     return double(a.dts) / scale_of(a.track_id) <
                            double(b.dts) / scale_of(b.track_id);
                   });
  return true;
}

bool Mp4File::Index(const uint8_t* data, size_t size, Mp4FileIndex* index,
                    std::string* error) {
  uint64_t off = 0, box = 0, need = 0;
  if (!FindMoov(data, size, size, &off, &box, &need) || off + box > size) {
    *error = "mp4: moov not found";
    return false;
  }
  index->moov_offset = off;
  index->moov_size = box;
  if (!IndexMoov(data + off, size_t(box), index, error)) return false;
  for (const auto& s : index->samples) {
    if (s.offset > size || s.size > size - s.offset) {
      *error = "mp4: sample outside the file";
      return false;
    }
  }
  return true;
}

}  // namespace rooted_codec
