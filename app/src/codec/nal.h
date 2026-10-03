// H.264 / HEVC NAL unit helpers for the compatibility path
// (docs/MEDIA-CODECS-PLAN.md §3.3). MP4 stores NAL units with a length prefix
// (avcC / hvcC), while the Media Foundation decoders take Annex B byte streams
// with start codes and in-band parameter sets. Portable C++17.
#ifndef ROOTED_CODEC_NAL_H_
#define ROOTED_CODEC_NAL_H_

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rooted_codec {

// Appends the sample's NAL units to |out| as Annex B (00 00 00 01 + NAL).
// Returns false on a malformed or truncated length prefix.
bool LengthPrefixedToAnnexB(const uint8_t* data, size_t size,
                            uint8_t nal_length_size, std::vector<uint8_t>* out);

// Appends SPS / PPS (avcC) or VPS / SPS / PPS (hvcC) as Annex B.
bool AvcConfigToAnnexB(const std::vector<uint8_t>& avcc,
                       std::vector<uint8_t>* out);
bool HevcConfigToAnnexB(const std::vector<uint8_t>& hvcc,
                        std::vector<uint8_t>* out);

// True when the sample contains an IDR slice (H.264 type 5) or an IRAP picture
// (HEVC types 16-23). The encoder forces its own keyframes only there, so
// low-latency chunks that do not start with a keyframe stay cheap
// (MEDIA-CODECS-PLAN.md §7, correction 2).
bool H264SampleHasIdr(const uint8_t* data, size_t size,
                      uint8_t nal_length_size);
bool HevcSampleHasIrap(const uint8_t* data, size_t size,
                       uint8_t nal_length_size);

}  // namespace rooted_codec

#endif  // ROOTED_CODEC_NAL_H_
