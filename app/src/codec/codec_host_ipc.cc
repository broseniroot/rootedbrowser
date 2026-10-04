// Host side of the browser <-> rooted_codec_host pipe
// (docs/MEDIA-CODECS-PLAN.md §9 step 6). Protocol: codec_host_ipc.h.
//
// The browser creates the pipe (DACL: current user only, no remote clients)
// and starts this process with a restricted, low-integrity token inside a
// Job Object; the host connects once. One reader thread parses requests and
// hands them to one worker thread per session, so the video and audio of a
// session are processed strictly in order while different tabs run in
// parallel. Replies are written under a lock; the handle is overlapped
// (pipe_io_win.h) so a pending read never blocks a reply. When the pipe breaks (browser
// gone or killed us) the process exits.
#include "codec/codec_host_ipc.h"

#ifndef _WIN32
#include <cstdio>
namespace rooted_codec {
int RunPipeServer(const char*) {
  std::fprintf(stderr, "--pipe is only available on Windows\n");
  return 2;
}
}  // namespace rooted_codec
#else

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "codec/pipe_io_win.h"
#include "codec/platform.h"
#include "codec/selftest.h"
#include "codec/session.h"

namespace rooted_codec {
namespace {

constexpr size_t kMaxQueuedPerSession = 4;

struct Request {
  MsgHeader header;
  std::vector<uint8_t> payload;
};

class Server;

class SessionWorker {
 public:
  SessionWorker(Server* server, uint32_t id, SessionOptions options)
      : server_(server), id_(id), options_(options) {
    thread_ = std::thread([this] { Run(); });
  }
  ~SessionWorker() {
    {
      std::lock_guard<std::mutex> lock(mu_);
      stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
  }
  // False when the queue is full (the browser sends at most two in flight).
  bool Post(Request r) {
    std::lock_guard<std::mutex> lock(mu_);
    if (queue_.size() >= kMaxQueuedPerSession) return false;
    queue_.push_back(std::move(r));
    cv_.notify_one();
    return true;
  }

 private:
  void Run();

  Server* server_;
  uint32_t id_;
  SessionOptions options_;
  std::mutex mu_;
  std::condition_variable cv_;
  std::deque<Request> queue_;
  bool stop_ = false;
  std::thread thread_;
};

class Server {
 public:
  explicit Server(HANDLE pipe) : pipe_(pipe) {}

  void Reply(const MsgHeader& req, MsgType type, const std::vector<uint8_t>& payload) {
    MsgHeader h;
    h.type = uint32_t(type);
    h.session = req.session;
    h.request_id = req.request_id;
    h.length = uint32_t(payload.size());
    uint8_t head[kMsgHeaderSize];
    EncodeHeader(h, head);
    std::lock_guard<std::mutex> lock(write_mu_);
    if (broken_) return;
    if (!WriteAll(head, kMsgHeaderSize) ||
        (!payload.empty() && !WriteAll(payload.data(), payload.size()))) {
      broken_ = true;
    }
  }
  void ReplyError(const MsgHeader& req, const std::string& message) {
    Reply(req, MsgType::kError, std::vector<uint8_t>(message.begin(), message.end()));
  }

  int Loop() {
    PlatformThreadInit();  // SELF_TEST / PROBE run on this thread
    for (;;) {
      uint8_t head[kMsgHeaderSize];
      if (!ReadAll(head, kMsgHeaderSize)) break;
      Request r;
      r.header = DecodeHeader(head);
      if (r.header.length > kMaxMsgPayload) break;  // protocol violation
      r.payload.resize(r.header.length);
      if (r.header.length && !ReadAll(r.payload.data(), r.payload.size())) break;
      Dispatch(std::move(r));
    }
    sessions_.clear();  // joins the workers
    PlatformThreadExit();
    return 0;
  }

 private:
  void Dispatch(Request r) {
    MsgType type = MsgType(r.header.type);
    if (type == MsgType::kProbe) {
      std::string json = PlatformProbeJson();
      Reply(r.header, MsgType::kOk, std::vector<uint8_t>(json.begin(), json.end()));
      return;
    }
    if (type == MsgType::kSelfTest) {
      // ~50 ms for the 1 s clip; the browser rate-limits it (codec_bridge.cc).
      std::string json = RunSelfTestJson(PlatformDecoderFactory());
      Reply(r.header, MsgType::kOk, std::vector<uint8_t>(json.begin(), json.end()));
      return;
    }
    uint32_t id = r.header.session;
    auto it = sessions_.find(id);
    if (type == MsgType::kOpen) {
      if (it != sessions_.end()) return ReplyError(r.header, "session exists");
      if (sessions_.size() >= kMaxSessionsPerHost) return ReplyError(r.header, "limit: sessions");
      SessionOptions options;
      if (!r.payload.empty() && (r.payload[0] & 1)) options.video_codec = VideoCodecChoice::kVp8;
      sessions_[id].reset(new SessionWorker(this, id, options));
      Reply(r.header, MsgType::kOk, {});
      return;
    }
    if (it == sessions_.end()) return ReplyError(r.header, "no such session");
    if (type == MsgType::kClose) {
      MsgHeader h = r.header;
      sessions_.erase(it);  // joins after the queued work
      Reply(h, MsgType::kOk, {});
      return;
    }
    if (type != MsgType::kAppend && type != MsgType::kReset &&
        type != MsgType::kEndOfStream) {
      return ReplyError(r.header, "bad request");
    }
    MsgHeader h = r.header;
    if (!it->second->Post(std::move(r))) ReplyError(h, "limit: queue");
  }

  bool ReadAll(uint8_t* p, size_t n) { return PipeReadAll(pipe_, p, n); }
  bool WriteAll(const uint8_t* p, size_t n) { return PipeWriteAll(pipe_, p, n); }

  HANDLE pipe_;
  std::mutex write_mu_;
  bool broken_ = false;
  std::map<uint32_t, std::unique_ptr<SessionWorker>> sessions_;
};

WireOutput ToWire(const AppendResult& r) {
  WireOutput o;
  o.slow = r.slow;
  o.gpu = r.gpu;
  for (const TrackOutput& t : r.tracks) {
    WireTrack w;
    w.video = t.video;
    w.track_id = t.track_id;
    w.mime = t.mime;
    w.init = t.init;
    w.media = t.media;
    o.tracks.push_back(std::move(w));
  }
  return o;
}

void SessionWorker::Run() {
  PlatformThreadInit();
  {
    Session session(PlatformDecoderFactory(), options_);
    for (;;) {
      Request r;
      {
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });
        if (queue_.empty()) break;  // stop requested and nothing left
        r = std::move(queue_.front());
        queue_.pop_front();
      }
      AppendResult result;
      bool ok = true;
      switch (MsgType(r.header.type)) {
        case MsgType::kAppend:
          ok = session.Append(r.payload.data(), r.payload.size(), &result);
          break;
        case MsgType::kEndOfStream:
          ok = session.EndOfStream(&result);
          break;
        case MsgType::kReset:
          session.Reset();
          break;
        default:
          ok = false;
          result.error = "bad request";
      }
      if (!ok) {
        server_->ReplyError(r.header, result.error.empty() ? session.error() : result.error);
        // A failed session stays failed until RESET; the shim reports the
        // error to the player, which usually reloads the stream.
        continue;
      }
      server_->Reply(r.header, MsgType::kOk, EncodeOutput(ToWire(result)));
    }
  }
  PlatformThreadExit();
  (void)id_;
}

}  // namespace

int RunPipeServer(const char* pipe_name) {
  std::string name = pipe_name ? pipe_name : "";
  if (name.rfind("\\\\.\\pipe\\rooted-codec-", 0) != 0) return 2;
  std::wstring wide(name.begin(), name.end());
  HANDLE pipe = CreateFileW(wide.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                            OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
  if (pipe == INVALID_HANDLE_VALUE) return 3;
  std::string error;
  if (!PlatformStartup(&error)) {
    // Still serve: every OPEN works, and the first APPEND reports
    // codec-unavailable; PROBE answers all false.
  }
  int rc = 0;
  {
    Server server(pipe);
    rc = server.Loop();
  }
  CloseHandle(pipe);
  PlatformShutdown();
  return rc;
}

}  // namespace rooted_codec

#endif  // _WIN32
