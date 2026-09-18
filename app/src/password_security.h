#pragma once
#include <cstdint>

namespace rooted {
// cef_cert_status_t/Chromium: these two high bits are informational, not
// certificate failures. Unknown bits still fail closed. In particular, never
// treat a cert exception, weak certificate, date/authority/name error as safe.
inline constexpr bool PasswordCertificateAllowed(bool secure, uint32_t status) {
  constexpr uint32_t kInformation = (1u << 16) | (1u << 17); // IS_EV, REV_CHECKING_ENABLED
  return secure && (status & ~kInformation) == 0;
}
}  // namespace rooted
