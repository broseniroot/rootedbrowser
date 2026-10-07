// Linux test stand-in for rooted_codec_host --pipe: the same wire protocol
// (codec_host_ipc.h) over stdin/stdout, one thread, real Session + libvpx /
// libopus, synthetic decoders (codec_fake_decoders.cc). Used by
// app/tests/codec_twitch_live.mjs to run the shim against a real site.
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "codec/codec_host_ipc.h"
#include "codec/platform.h"
#include "codec/session.h"

using namespace rooted_codec;

static bool ReadExact(uint8_t* p, size_t n) {
  while (n) {
    size_t k = std::fread(p, 1, n, stdin);
    if (!k) return false;
    p += k;
    n -= k;
  }
  return true;
}

static void Reply(uint32_t type, uint32_t session, uint32_t request,
                  const std::vector<uint8_t>& payload) {
  MsgHeader h;
  h.type = type;
  h.session = session;
  h.request_id = request;
  h.length = uint32_t(payload.size());
  uint8_t head[kMsgHeaderSize];
  EncodeHeader(h, head);
  std::fwrite(head, 1, sizeof(head), stdout);
  if (!payload.empty()) std::fwrite(payload.data(), 1, payload.size(), stdout);
  std::fflush(stdout);
}

static std::vector<uint8_t> Text(const std::string& s) { return {s.begin(), s.end()}; }

static std::vector<uint8_t> Output(const AppendResult& r) {
  WireOutput w;
  w.slow = r.slow;
  for (const TrackOutput& t : r.tracks) w.tracks.push_back({t.video, t.track_id, t.mime, t.init, t.media});
  return EncodeOutput(w);
}

int main() {
  std::string error;
  if (!PlatformStartup(&error)) return 3;
  PlatformThreadInit();
  std::map<uint32_t, std::unique_ptr<Session>> sessions;
  uint8_t head[kMsgHeaderSize];
  while (ReadExact(head, sizeof(head))) {
    MsgHeader h = DecodeHeader(head);
    if (h.length > kMaxMsgPayload) return 4;
    std::vector<uint8_t> payload(h.length);
    if (h.length && !ReadExact(payload.data(), h.length)) return 5;
    const uint32_t ok = uint32_t(MsgType::kOk), err = uint32_t(MsgType::kError);
    switch (MsgType(h.type)) {
      case MsgType::kOpen: {
        SessionOptions options;
        if (!payload.empty() && (payload[0] & 1)) options.video_codec = VideoCodecChoice::kVp8;
        sessions[h.session].reset(new Session(PlatformDecoderFactory(), options));
        Reply(ok, h.session, h.request_id, {});
        break;
      }
      case MsgType::kAppend:
      case MsgType::kEndOfStream: {
        auto it = sessions.find(h.session);
        if (it == sessions.end()) { Reply(err, h.session, h.request_id, Text("no-session")); break; }
        AppendResult r;
        bool good = MsgType(h.type) == MsgType::kAppend
                        ? it->second->Append(payload.data(), payload.size(), &r)
                        : it->second->EndOfStream(&r);
        if (good) Reply(ok, h.session, h.request_id, Output(r));
        else Reply(err, h.session, h.request_id, Text(r.error.empty() ? "decode-failed" : r.error));
        break;
      }
      case MsgType::kReset: {
        auto it = sessions.find(h.session);
        if (it != sessions.end()) it->second->Reset();
        Reply(ok, h.session, h.request_id, {});
        break;
      }
      case MsgType::kClose:
        sessions.erase(h.session);
        Reply(ok, h.session, h.request_id, {});
        break;
      case MsgType::kProbe:
        Reply(ok, 0, h.request_id, Text("{\"h264\":true,\"aac\":true}"));
        break;
      default:
        Reply(err, h.session, h.request_id, Text("unsupported"));
    }
  }
  PlatformShutdown();
  return 0;
}
