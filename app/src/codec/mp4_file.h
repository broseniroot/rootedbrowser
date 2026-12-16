// Progressive (non-fragmented) MP4 reader: moov/trak/stbl sample tables ->
// samples (docs/MEDIA-CODECS-PLAN.md §9 step 5; reused by stage 5,
// "direct .mp4 URL"). The moov box itself is handed to Fmp4Demuxer, which
// already parses the sample descriptions (avcC, esds, ...), so a Session
// sees exactly the same TrackInfo as for fragmented input. Portable C++17,
// bounds-checked like fmp4.cc.
#ifndef ROOTED_CODEC_MP4_FILE_H_
#define ROOTED_CODEC_MP4_FILE_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "codec/fmp4.h"

namespace rooted_codec {

struct Mp4SampleRef {
  uint32_t track_id = 0;
  int64_t dts = 0;
  int64_t pts = 0;
  uint32_t duration = 0;
  bool keyframe = false;
  uint64_t offset = 0;  // absolute file offset
  uint32_t size = 0;
};

struct Mp4FileIndex {
  bool fragmented = false;           // has mvex / moof: use Fmp4Demuxer
  uint64_t moov_offset = 0, moov_size = 0;  // whole box incl. header
  std::vector<Mp4SampleRef> samples;  // all tracks, ordered by decode time
};

class Mp4File {
 public:
  static constexpr size_t kMaxSamples = 20000000;

  // |data| is the whole file. Returns false with |error| on malformed input.
  static bool Index(const uint8_t* data, size_t size, Mp4FileIndex* index,
                    std::string* error);
  // Same, but only needs the moov box (located with FindMoov); offsets in
  // the result point into the original file.
  static bool IndexMoov(const uint8_t* moov_box, size_t moov_size,
                        Mp4FileIndex* index, std::string* error);
  // Walks top-level box headers in the first |size| bytes. Sets
  // |moov_offset| / |moov_size| when found; |need| reports how many bytes
  // from the start are required to continue (Range requests in stage 5).
  static bool FindMoov(const uint8_t* data, size_t size, uint64_t file_size,
                       uint64_t* moov_offset, uint64_t* moov_size,
                       uint64_t* need);
};

}  // namespace rooted_codec

#endif  // ROOTED_CODEC_MP4_FILE_H_
