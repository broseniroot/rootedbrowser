// Built-in transcoding self-test: the embedded 1 s H.264/AAC clip
// (selftest_clip.inc) through a full Session. Used by
// `rooted_codec_host --selftest` and the SELF_TEST pipe request behind
// __rootedCodec.selfTest() (docs/MEDIA-CODECS-PLAN.md §9 step 7).
#ifndef ROOTED_CODEC_SELFTEST_H_
#define ROOTED_CODEC_SELFTEST_H_

#include <string>

#include "codec/media_types.h"

namespace rooted_codec {

// {"ok":true,"videoBytes":N,"audioBytes":N,"videoFrames":N,"ms":N,"error":""}
std::string RunSelfTestJson(DecoderFactory factory);

}  // namespace rooted_codec

#endif  // ROOTED_CODEC_SELFTEST_H_
