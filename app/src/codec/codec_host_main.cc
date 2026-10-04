// rooted_codec_host.exe entry point (docs/MEDIA-CODECS-PLAN.md §9 steps 5-6).
//
//   rooted_codec_host --probe
//       prints which source codecs this Windows can decode (JSON).
//   rooted_codec_host --file in.mp4 out [--chunk N] [--vp8] [--bitrate KBPS]
//       transcodes a file the way the browser would: out.video.webm and
//       out.audio.webm (one track each, like the real SourceBuffers).
//       Fragmented input is fed in --chunk byte pieces (default 65536);
//       progressive MP4 goes through the stbl reader (mp4_file.cc).
//   rooted_codec_host --selftest
//       transcodes the embedded 1 s H.264/AAC clip (selftest.cc), prints JSON.
//   rooted_codec_host --pipe NAME
//   (any mode) --no-gpu: no D3D11 / DXVA video decoding
//       browser mode (codec_host_ipc.cc): serves sessions over a named pipe.
//
// The host never loads libcef.dll and has no window.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "codec/codec_host_ipc.h"
#include "codec/mp4_file.h"
#include "codec/platform.h"
#include "codec/selftest.h"
#include "codec/session.h"

namespace rooted_codec {
namespace {

int Usage() {
  std::fprintf(stderr,
               "usage: rooted_codec_host --probe\n"
               "       rooted_codec_host --file in.mp4 out [--chunk N] [--vp8] "
               "[--bitrate KBPS] [--trace FILE]\n"
               "       rooted_codec_host --selftest\n"
               "       rooted_codec_host --pipe NAME\n");
  return 2;
}

bool ReadFile(const std::string& path, std::vector<uint8_t>* out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  out->assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return true;
}

struct Outputs {
  std::ofstream video, audio;
  size_t video_bytes = 0, audio_bytes = 0;
  bool slow = false;
  void Write(const AppendResult& r) {
    for (const TrackOutput& t : r.tracks) {
      std::ofstream& f = t.video ? video : audio;
      f.write(reinterpret_cast<const char*>(t.init.data()), std::streamsize(t.init.size()));
      f.write(reinterpret_cast<const char*>(t.media.data()), std::streamsize(t.media.size()));
      (t.video ? video_bytes : audio_bytes) += t.init.size() + t.media.size();
    }
    slow = slow || r.slow;
  }
};

int RunFile(int argc, char** argv) {
  if (argc < 4) return Usage();
  std::string in_path = argv[2], out_base = argv[3];
  size_t chunk = 65536;
  std::string trace_path;
  SessionOptions options;
  for (int i = 4; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--chunk" && i + 1 < argc) {
      chunk = size_t(std::strtoul(argv[++i], nullptr, 10));
      if (chunk == 0) chunk = 1;
    } else if (a == "--vp8") {
      options.video_codec = VideoCodecChoice::kVp8;
    } else if (a == "--bitrate" && i + 1 < argc) {
      options.video_bitrate_kbps = std::atoi(argv[++i]);
    } else if (a == "--trace" && i + 1 < argc) {
      trace_path = argv[++i];
    } else {
      return Usage();
    }
  }
  std::vector<uint8_t> file;
  if (!ReadFile(in_path, &file)) {
    std::fprintf(stderr, "cannot read %s\n", in_path.c_str());
    return 1;
  }
  std::string error;
  if (!PlatformStartup(&error)) {
    std::fprintf(stderr, "codec-unavailable: %s\n", error.c_str());
    return 3;
  }
  PlatformThreadInit();
  int rc = 0;
  {
    Session session(PlatformDecoderFactory(), options);
    Outputs out;
    // --trace FILE (tests): per append [u32 offset][u32 length][u32 n]
    // [n bytes EncodeOutput()], end of stream as length 0. Lets the shim
    // tests replay real host output (app/tests/codec_shim_browser.mjs).
    std::ofstream trace;
    if (!trace_path.empty()) trace.open(trace_path, std::ios::binary);
    auto record = [&](size_t offset, size_t length, const AppendResult& res) {
      if (!trace.is_open()) return;
      WireOutput wire;
      wire.slow = res.slow;
      for (const TrackOutput& t : res.tracks)
        wire.tracks.push_back({t.video, t.track_id, t.mime, t.init, t.media});
      std::vector<uint8_t> rec;
      PutU32(&rec, uint32_t(offset));
      PutU32(&rec, uint32_t(length));
      std::vector<uint8_t> body = EncodeOutput(wire);
      PutU32(&rec, uint32_t(body.size()));
      rec.insert(rec.end(), body.begin(), body.end());
      trace.write(reinterpret_cast<const char*>(rec.data()), std::streamsize(rec.size()));
    };
    out.video.open(out_base + ".video.webm", std::ios::binary);
    out.audio.open(out_base + ".audio.webm", std::ios::binary);
    auto start = std::chrono::steady_clock::now();
    Mp4FileIndex index;
    std::string index_error;
    bool progressive = Mp4File::Index(file.data(), file.size(), &index, &index_error) &&
                       !index.fragmented;
    AppendResult r;
    bool ok = true;
    if (progressive) {
      ok = session.Append(file.data() + index.moov_offset, size_t(index.moov_size), &r);
      out.Write(r);
      for (size_t i = 0; ok && i < index.samples.size();) {
        std::vector<Sample> batch;
        for (size_t k = 0; k < 32 && i < index.samples.size(); ++k, ++i) {
          const Mp4SampleRef& ref = index.samples[i];
          Sample s;
          s.track_id = ref.track_id;
          s.dts = ref.dts;
          s.pts = ref.pts;
          s.duration = ref.duration;
          s.keyframe = ref.keyframe;
          s.data.assign(file.begin() + long(ref.offset),
                        file.begin() + long(ref.offset + ref.size));
          batch.push_back(std::move(s));
        }
        r = AppendResult();
        ok = session.PushSamples(std::move(batch), &r);
        out.Write(r);
      }
    } else {
      for (size_t pos = 0; ok && pos < file.size(); pos += chunk) {
        size_t n = std::min(chunk, file.size() - pos);
        r = AppendResult();
        ok = session.Append(file.data() + pos, n, &r);
        out.Write(r);
        record(pos, n, r);
      }
    }
    if (ok) {
      r = AppendResult();
      ok = session.EndOfStream(&r);
      out.Write(r);
      record(file.size(), 0, r);
    }
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (!ok) {
      std::fprintf(stderr, "error: %s\n", r.error.c_str());
      rc = 1;
    }
    std::printf("{\"ok\":%s,\"progressive\":%s,\"videoBytes\":%zu,\"audioBytes\":%zu,"
                "\"seconds\":%.3f,\"slow\":%s,\"error\":\"%s\"}\n",
                ok ? "true" : "false", progressive ? "true" : "false", out.video_bytes,
                out.audio_bytes, seconds, out.slow ? "true" : "false",
                ok ? "" : r.error.c_str());
  }
  PlatformThreadExit();
  PlatformShutdown();
  return rc;
}

int RunProbe() {
  std::string error;
  if (!PlatformStartup(&error)) {
    std::printf("{\"h264\":false,\"aac\":false,\"hevc\":false,\"ac3\":false,\"eac3\":false}\n");
    return 0;
  }
  PlatformThreadInit();
  std::printf("%s\n", PlatformProbeJson().c_str());
  PlatformThreadExit();
  PlatformShutdown();
  return 0;
}

int RunSelfTest() {
  std::string error;
  const bool platform = PlatformStartup(&error);
  PlatformThreadInit();
  const std::string json = RunSelfTestJson(PlatformDecoderFactory());
  std::printf("%s\n", json.c_str());
  PlatformThreadExit();
  if (platform) PlatformShutdown();
  return json.rfind("{\"ok\":true", 0) == 0 ? 0 : 1;
}

}  // namespace
}  // namespace rooted_codec

int main(int argc, char** argv) {
  // --no-gpu anywhere: CPU video decoding only (Settings «Аппаратное
  // декодирование» off). Removed before the mode parsers see argv.
  int kept = 0;
  for (int i = 0; i < argc; ++i) {
    if (i > 0 && std::string(argv[i]) == "--no-gpu") {
      rooted_codec::PlatformSetGpuDecode(false);
      continue;
    }
    argv[kept++] = argv[i];
  }
  argc = kept;
  if (argc < 2) return rooted_codec::Usage();
  std::string mode = argv[1];
  if (mode == "--probe") return rooted_codec::RunProbe();
  if (mode == "--file") return rooted_codec::RunFile(argc, argv);
  if (mode == "--selftest") return rooted_codec::RunSelfTest();
  if (mode == "--pipe" && argc >= 3) return rooted_codec::RunPipeServer(argv[2]);
  return rooted_codec::Usage();
}
