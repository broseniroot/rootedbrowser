#include "codec/selftest.h"

#include <chrono>
#include <cstdio>

#include "codec/session.h"

namespace rooted_codec {
namespace {
#include "codec/selftest_clip.inc"

std::string JsonEscape(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<unsigned char>(c) < 0x20) {
      out += ' ';
    } else {
      out += c;
    }
  }
  return out;
}
}  // namespace

std::string RunSelfTestJson(DecoderFactory factory) {
  const auto start = std::chrono::steady_clock::now();
  Session session(std::move(factory), SessionOptions());
  size_t video = 0, audio = 0, video_inits = 0;
  std::string error;
  auto collect = [&](const AppendResult& r) {
    for (const TrackOutput& t : r.tracks) {
      (t.video ? video : audio) += t.init.size() + t.media.size();
      if (t.video && !t.init.empty()) ++video_inits;
    }
  };
  // Feed in 1 KB pieces, like a player appending small CMAF chunks.
  const size_t total = sizeof(kSelfTestClip);
  for (size_t pos = 0; pos < total && error.empty(); pos += 1024) {
    AppendResult r;
    const size_t n = total - pos < 1024 ? total - pos : 1024;
    if (!session.Append(kSelfTestClip + pos, n, &r)) error = r.error.empty() ? session.error() : r.error;
    collect(r);
  }
  if (error.empty()) {
    AppendResult r;
    if (!session.EndOfStream(&r)) error = r.error.empty() ? session.error() : r.error;
    collect(r);
  }
  const bool ok = error.empty() && video > 0 && audio > 0 && video_inits == 1;
  if (error.empty() && !ok) error = "self-test produced no output";
  const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - start).count();
  char buf[160];
  std::snprintf(buf, sizeof(buf), "{\"ok\":%s,\"videoBytes\":%zu,\"audioBytes\":%zu,\"ms\":%lld,",
                ok ? "true" : "false", video, audio, ms);
  return std::string(buf) + "\"decoder\":\"" + (session.UsesGpu() ? "gpu" : "cpu") +
         "\",\"error\":\"" + JsonEscape(error) + "\"}";
}

}  // namespace rooted_codec
