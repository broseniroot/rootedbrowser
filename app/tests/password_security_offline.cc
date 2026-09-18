// Executes the production cert-status helper, not a substitute Windows TLS test.
#include "password_security.h"
#include <iostream>
int main() {
  using rooted::PasswordCertificateAllowed;
  constexpr uint32_t info = (1u << 16) | (1u << 17);
  static_assert(PasswordCertificateAllowed(true, 0));
  static_assert(PasswordCertificateAllowed(true, info));
  static_assert(!PasswordCertificateAllowed(false, 0));
  for (unsigned bit = 0; bit < 32; ++bit) {
    const uint32_t flag = uint32_t(1) << bit;
    const bool informational = (flag & info) != 0;
    if (PasswordCertificateAllowed(true, flag) != informational ||
        PasswordCertificateAllowed(true, flag | info) != informational ||
        PasswordCertificateAllowed(false, flag)) return 1;
  }
  std::cout << "PASS production certificate policy: only EV/rev-check informational flags accepted; errors and unknown bits rejected\n";
}
