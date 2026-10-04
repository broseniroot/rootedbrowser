// Wire protocol between rooted.exe (codec_bridge.cc) and
// rooted_codec_host.exe (codec_host_ipc.cc) — docs/MEDIA-CODECS-PLAN.md §9
// step 6. One named pipe per host, byte mode, little endian:
//
//   [u32 type][u32 session][u32 request_id][u32 length][payload]
//
// Requests: OPEN (payload: u8 flags, bit0 = VP8), APPEND (bytes), RESET,
// END_OF_STREAM, CLOSE, PROBE, SELF_TEST. Every request gets exactly one reply with the
// same session / request_id: OK or ERROR (payload: UTF-8 message).
// OK for APPEND / END_OF_STREAM carries the session output:
//   [u8 flags: bit0 slow, bit1 gpu][u8 tracks] then per track
//   [u8 video][u32 track_id][u16 mime_len][mime][u32 init_len][init]
//   [u32 media_len][media]
// OK for PROBE carries the probe JSON. Portable header (no Windows types).
#ifndef ROOTED_CODEC_CODEC_HOST_IPC_H_
#define ROOTED_CODEC_CODEC_HOST_IPC_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rooted_codec {

enum class MsgType : uint32_t {
  kOpen = 1,
  kAppend = 2,
  kReset = 3,
  kEndOfStream = 4,
  kClose = 5,
  kProbe = 6,
  kSelfTest = 7,  // reply OK: selftest.cc JSON
  kOk = 0x81,
  kError = 0x82,
};

struct MsgHeader {
  uint32_t type = 0;
  uint32_t session = 0;
  uint32_t request_id = 0;
  uint32_t length = 0;
};

constexpr size_t kMsgHeaderSize = 16;
constexpr uint32_t kMaxMsgPayload = 32u << 20;  // > 16 MB append + output
constexpr uint32_t kMaxSessionsPerHost = 32;

inline void PutU32(std::vector<uint8_t>* out, uint32_t v) {
  for (int i = 0; i < 4; ++i) out->push_back(uint8_t(v >> (8 * i)));
}
inline void PutU16(std::vector<uint8_t>* out, uint16_t v) {
  out->push_back(uint8_t(v));
  out->push_back(uint8_t(v >> 8));
}
inline uint32_t GetU32(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) |
         (uint32_t(p[3]) << 24);
}
inline void EncodeHeader(const MsgHeader& h, uint8_t out[kMsgHeaderSize]) {
  const uint32_t v[4] = {h.type, h.session, h.request_id, h.length};
  for (int k = 0; k < 4; ++k)
    for (int i = 0; i < 4; ++i) out[4 * k + i] = uint8_t(v[k] >> (8 * i));
}
inline MsgHeader DecodeHeader(const uint8_t in[kMsgHeaderSize]) {
  MsgHeader h;
  h.type = GetU32(in);
  h.session = GetU32(in + 4);
  h.request_id = GetU32(in + 8);
  h.length = GetU32(in + 12);
  return h;
}

struct WireTrack {
  bool video = false;
  uint32_t track_id = 0;
  std::string mime;
  std::vector<uint8_t> init;
  std::vector<uint8_t> media;
};

struct WireOutput {
  bool slow = false;
  bool gpu = false;
  std::vector<WireTrack> tracks;
};

inline std::vector<uint8_t> EncodeOutput(const WireOutput& o) {
  std::vector<uint8_t> out;
  out.push_back(uint8_t((o.slow ? 1 : 0) | (o.gpu ? 2 : 0)));
  out.push_back(uint8_t(o.tracks.size()));
  for (const WireTrack& t : o.tracks) {
    out.push_back(t.video ? 1 : 0);
    PutU32(&out, t.track_id);
    PutU16(&out, uint16_t(t.mime.size()));
    out.insert(out.end(), t.mime.begin(), t.mime.end());
    PutU32(&out, uint32_t(t.init.size()));
    out.insert(out.end(), t.init.begin(), t.init.end());
    PutU32(&out, uint32_t(t.media.size()));
    out.insert(out.end(), t.media.begin(), t.media.end());
  }
  return out;
}

inline bool DecodeOutput(const uint8_t* p, size_t n, WireOutput* o) {
  size_t pos = 0;
  auto need = [&](size_t k) { return k <= n - pos; };
  if (!need(2)) return false;
  o->slow = (p[0] & 1) != 0;
  o->gpu = (p[0] & 2) != 0;
  size_t count = p[1];
  pos = 2;
  o->tracks.clear();
  for (size_t i = 0; i < count; ++i) {
    WireTrack t;
    if (!need(7)) return false;
    t.video = p[pos] != 0;
    t.track_id = GetU32(p + pos + 1);
    size_t mime = size_t(p[pos + 5]) | (size_t(p[pos + 6]) << 8);
    pos += 7;
    if (!need(mime + 4)) return false;
    t.mime.assign(reinterpret_cast<const char*>(p + pos), mime);
    pos += mime;
    size_t init = GetU32(p + pos);
    pos += 4;
    if (!need(init) || !need(init + 4)) return false;
    t.init.assign(p + pos, p + pos + init);
    pos += init;
    size_t media = GetU32(p + pos);
    pos += 4;
    if (!need(media)) return false;
    t.media.assign(p + pos, p + pos + media);
    pos += media;
    o->tracks.push_back(std::move(t));
  }
  return pos == n;
}

// Host side: connects to the pipe the browser created and serves requests
// until the pipe closes. Returns the process exit code.
int RunPipeServer(const char* pipe_name);

}  // namespace rooted_codec

#endif  // ROOTED_CODEC_CODEC_HOST_IPC_H_
