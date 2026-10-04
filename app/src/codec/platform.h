// Platform hooks of rooted_codec_host (docs/MEDIA-CODECS-PLAN.md §9).
// Windows: mf_decoder.cc (Media Foundation). Linux offline tests:
// app/tests/codec_fake_decoders.cc (synthetic decoders, same interfaces).
#ifndef ROOTED_CODEC_PLATFORM_H_
#define ROOTED_CODEC_PLATFORM_H_

#include <string>

#include "codec/media_types.h"

namespace rooted_codec {

// Once per process (Media Foundation / COM start-up). False = no decoders.
bool PlatformStartup(std::string* error);
// Once per worker thread that touches decoders (COM apartment).
void PlatformThreadInit();
void PlatformThreadExit();
void PlatformShutdown();

DecoderFactory PlatformDecoderFactory();
// GPU (D3D11 / DXVA) video decoding; on by default, off with --no-gpu
// (Settings «Аппаратное декодирование»). Call before the first decoder.
void PlatformSetGpuDecode(bool enabled);
// {"h264":true,"aac":true,"hevc":false,"ac3":false,"eac3":false}
std::string PlatformProbeJson();

}  // namespace rooted_codec

#endif  // ROOTED_CODEC_PLATFORM_H_
