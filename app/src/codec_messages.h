// Renderer <-> browser process messages of the H.264/AAC compatibility path
// (docs/MEDIA-CODECS-PLAN.md §9 step 7). Shared by codec_renderer.cc and
// codec_bridge.cc.
//
// Every message carries [u32 op][u32 request_id][u32 session][payload]:
//  - payload <= 64 KB: a normal CefProcessMessage, arguments
//    (int op, int request_id, int session, binary payload);
//  - larger: CefSharedProcessMessageBuilder (one shared-memory copy instead
//    of serializing a CefBinaryValue through IPC), 12-byte header + payload.
// Requests use kCodecRequest, replies kCodecReply. Reply op is kOk / kError;
// OK payloads are the host's wire output (codec/codec_host_ipc.h
// EncodeOutput) for APPEND / END_OF_STREAM, JSON for SELF_TEST, empty
// otherwise. ERROR payload: UTF-8 reason ("host-crashed", "limit: ...").
#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

#include "include/cef_process_message.h"
#include "include/cef_shared_process_message_builder.h"
#include "include/cef_values.h"

namespace rooted_codec_ipc {

inline constexpr char kCodecRequest[] = "rooted-codec-request";
inline constexpr char kCodecReply[] = "rooted-codec-reply";
inline constexpr size_t kInlineLimit = 64 * 1024;
inline constexpr size_t kMaxAppendBytes = 16u << 20;  // = SessionOptions

// Same numbers as rooted_codec::MsgType (codec_host_ipc.h).
enum Op : uint32_t {
  kOpen = 1,
  kAppend = 2,
  kReset = 3,
  kEndOfStream = 4,
  kClose = 5,
  kSelfTest = 7,
  kOk = 0x81,
  kError = 0x82,
};

struct CodecMessage {
  uint32_t op = 0;
  uint32_t request_id = 0;
  uint32_t session = 0;
  const uint8_t* data = nullptr;
  size_t size = 0;
  // Keep-alive for `data`.
  CefRefPtr<CefSharedMemoryRegion> region;
  std::vector<uint8_t> copy;
};

inline CefRefPtr<CefProcessMessage> BuildCodecMessage(const char* name, uint32_t op,
                                                      uint32_t request_id, uint32_t session,
                                                      const void* data, size_t size) {
  if (size > kInlineLimit) {
    auto builder = CefSharedProcessMessageBuilder::Create(name, 12 + size);
    if (builder && builder->IsValid() && builder->Memory()) {
      auto* p = static_cast<uint8_t*>(builder->Memory());
      const uint32_t head[3] = {op, request_id, session};
      for (int k = 0; k < 3; ++k)
        for (int i = 0; i < 4; ++i) p[4 * k + i] = uint8_t(head[k] >> (8 * i));
      std::memcpy(p + 12, data, size);
      return builder->Build();
    }
    // Fall through: inline copy (slower, still correct).
  }
  auto message = CefProcessMessage::Create(name);
  auto args = message->GetArgumentList();
  args->SetInt(0, static_cast<int>(op));
  args->SetInt(1, static_cast<int>(request_id));
  args->SetInt(2, static_cast<int>(session));
  if (size) args->SetBinary(3, CefBinaryValue::Create(data, size));
  return message;
}

inline bool ParseCodecMessage(CefRefPtr<CefProcessMessage> message, CodecMessage* out) {
  if (!message) return false;
  if (auto region = message->GetSharedMemoryRegion()) {
    if (!region->IsValid() || region->Size() < 12 || !region->Memory()) return false;
    const auto* p = static_cast<const uint8_t*>(region->Memory());
    auto u32 = [p](size_t at) {
      return uint32_t(p[at]) | (uint32_t(p[at + 1]) << 8) | (uint32_t(p[at + 2]) << 16) |
             (uint32_t(p[at + 3]) << 24);
    };
    out->op = u32(0);
    out->request_id = u32(4);
    out->session = u32(8);
    out->data = p + 12;
    out->size = region->Size() - 12;
    out->region = region;
    return true;
  }
  auto args = message->GetArgumentList();
  if (!args || args->GetSize() < 3 || args->GetType(0) != VTYPE_INT ||
      args->GetType(1) != VTYPE_INT || args->GetType(2) != VTYPE_INT)
    return false;
  out->op = static_cast<uint32_t>(args->GetInt(0));
  out->request_id = static_cast<uint32_t>(args->GetInt(1));
  out->session = static_cast<uint32_t>(args->GetInt(2));
  if (args->GetSize() > 3 && args->GetType(3) == VTYPE_BINARY) {
    auto binary = args->GetBinary(3);
    const size_t n = binary ? binary->GetSize() : 0;
    if (n > kMaxAppendBytes + 1024) return false;
    out->copy.resize(n);
    if (n) binary->GetData(out->copy.data(), n, 0);
    out->data = out->copy.data();
    out->size = n;
  }
  return true;
}

}  // namespace rooted_codec_ipc
