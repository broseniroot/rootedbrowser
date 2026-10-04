// See nal.h.
#include "codec/nal.h"

namespace rooted_codec {
namespace {

const uint8_t kStartCode[4] = {0, 0, 0, 1};

void PutStartCode(std::vector<uint8_t>* out) {
  out->insert(out->end(), kStartCode, kStartCode + 4);
}

// Calls fn(nal, nal_size) for every NAL unit; false on malformed input.
template <typename Fn>
bool ForEachNal(const uint8_t* data, size_t size, uint8_t length_size,
                Fn fn) {
  if (length_size != 1 && length_size != 2 && length_size != 4) return false;
  if (size > 0 && data == nullptr) return false;
  size_t pos = 0;
  while (pos < size) {
    if (size - pos < length_size) return false;
    uint32_t length = 0;
    for (uint8_t i = 0; i < length_size; ++i) {
      length = (length << 8) | data[pos + i];
    }
    pos += length_size;
    if (length == 0 || length > size - pos) return false;
    if (!fn(data + pos, size_t(length))) return true;  // fn asked to stop
    pos += length;
  }
  return true;
}

bool ReadU16(const std::vector<uint8_t>& v, size_t* pos, uint16_t* out) {
  if (v.size() < 2 || *pos > v.size() - 2) return false;
  *out = uint16_t((v[*pos] << 8) | v[*pos + 1]);
  *pos += 2;
  return true;
}

bool CopyNal(const std::vector<uint8_t>& v, size_t* pos, uint16_t length,
             std::vector<uint8_t>* out) {
  if (length == 0 || *pos > v.size() || length > v.size() - *pos) return false;
  PutStartCode(out);
  out->insert(out->end(), v.begin() + long(*pos),
              v.begin() + long(*pos + length));
  *pos += length;
  return true;
}

}  // namespace

bool LengthPrefixedToAnnexB(const uint8_t* data, size_t size,
                            uint8_t nal_length_size,
                            std::vector<uint8_t>* out) {
  size_t original = out->size();
  bool ok = ForEachNal(data, size, nal_length_size,
                       [out](const uint8_t* nal, size_t nal_size) {
                         PutStartCode(out);
                         out->insert(out->end(), nal, nal + nal_size);
                         return true;
                       });
  if (!ok) out->resize(original);
  return ok;
}

bool AvcConfigToAnnexB(const std::vector<uint8_t>& avcc,
                       std::vector<uint8_t>* out) {
  size_t original = out->size();
  auto fail = [&]() {
    out->resize(original);
    return false;
  };
  if (avcc.size() < 7 || avcc[0] != 1) return fail();
  size_t pos = 5;
  unsigned sps_count = avcc[pos++] & 0x1F;
  for (unsigned i = 0; i < sps_count; ++i) {
    uint16_t length = 0;
    if (!ReadU16(avcc, &pos, &length) || !CopyNal(avcc, &pos, length, out)) {
      return fail();
    }
  }
  if (pos >= avcc.size()) return fail();
  unsigned pps_count = avcc[pos++];
  for (unsigned i = 0; i < pps_count; ++i) {
    uint16_t length = 0;
    if (!ReadU16(avcc, &pos, &length) || !CopyNal(avcc, &pos, length, out)) {
      return fail();
    }
  }
  if (sps_count == 0 || pps_count == 0) return fail();
  return true;
}

bool HevcConfigToAnnexB(const std::vector<uint8_t>& hvcc,
                        std::vector<uint8_t>* out) {
  size_t original = out->size();
  auto fail = [&]() {
    out->resize(original);
    return false;
  };
  if (hvcc.size() < 23) return fail();
  size_t pos = 22;
  unsigned arrays = hvcc[pos++];
  for (unsigned a = 0; a < arrays; ++a) {
    if (pos >= hvcc.size()) return fail();
    ++pos;  // array_completeness, reserved, NAL_unit_type
    uint16_t count = 0;
    if (!ReadU16(hvcc, &pos, &count)) return fail();
    for (unsigned i = 0; i < count; ++i) {
      uint16_t length = 0;
      if (!ReadU16(hvcc, &pos, &length) || !CopyNal(hvcc, &pos, length, out)) {
        return fail();
      }
    }
  }
  return true;
}

bool H264SampleHasIdr(const uint8_t* data, size_t size,
                      uint8_t nal_length_size) {
  bool found = false;
  ForEachNal(data, size, nal_length_size,
             [&found](const uint8_t* nal, size_t) {
               if ((nal[0] & 0x1F) == 5) found = true;
               return !found;
             });
  return found;
}

bool HevcSampleHasIrap(const uint8_t* data, size_t size,
                       uint8_t nal_length_size) {
  bool found = false;
  ForEachNal(data, size, nal_length_size,
             [&found](const uint8_t* nal, size_t nal_size) {
               if (nal_size >= 2) {
                 unsigned type = (nal[0] >> 1) & 0x3F;
                 if (type >= 16 && type <= 23) found = true;
               }
               return !found;
             });
  return found;
}

}  // namespace rooted_codec
