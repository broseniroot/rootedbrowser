#include "device_auth.h"
#include <wincred.h>
#include <vector>
#include <utility>
#include "include/cef_task.h"
#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"
#if __has_include(<winrt/Windows.Security.Credentials.UI.h>) && __has_include(<UserConsentVerifierInterop.h>)
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Security.Credentials.UI.h>
#include <UserConsentVerifierInterop.h>
#define ROOTED_WINDOWS_HELLO 1
#endif
#pragma comment(lib, "credui.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "windowsapp.lib")

namespace {
bool SameWindowsUser(HANDLE verified) {
  HANDLE current = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &current)) return false;
  DWORD a = 0, b = 0;
  GetTokenInformation(current, TokenUser, nullptr, 0, &a);
  GetTokenInformation(verified, TokenUser, nullptr, 0, &b);
  std::vector<BYTE> one(a), two(b);
  const bool ok = a && b && GetTokenInformation(current, TokenUser, one.data(), a, &a) &&
      GetTokenInformation(verified, TokenUser, two.data(), b, &b) &&
      EqualSid(reinterpret_cast<TOKEN_USER*>(one.data())->User.Sid,
               reinterpret_cast<TOKEN_USER*>(two.data())->User.Sid);
  CloseHandle(current); return ok;
}
// Windows Hello unavailable: use the actual Windows credential provider on the
// secure desktop. A successful dialog is NOT authentication: validate the
// credential and require the SID of the current process, not another account.
bool VerifyPassword(HWND owner, std::string& error) {
  CREDUI_INFOW info{}; info.cbSize = sizeof(info); info.hwndParent = owner;
  info.pszCaptionText = L"ROOTED — просмотр сохранённых паролей";
  info.pszMessageText = L"Подтвердите свою учётную запись Windows. Используйте пароль учётной записи, а не PIN-код.";
  ULONG package = 0; void* buffer = nullptr; ULONG bytes = 0; BOOL save = FALSE;
  const DWORD status = CredUIPromptForWindowsCredentialsW(&info, 0, &package, nullptr, 0,
      &buffer, &bytes, &save, CREDUIWIN_ENUMERATE_CURRENT_USER | CREDUIWIN_SECURE_PROMPT);
  if (status != ERROR_SUCCESS) {
    if (buffer) { SecureZeroMemory(buffer, bytes); CoTaskMemFree(buffer); }
    error = status == ERROR_CANCELLED ? "cancelled" : "Windows verification is unavailable.";
    return false;
  }
  DWORD user_size = 0, domain_size = 0, password_size = 0;
  CredUnPackAuthenticationBufferW(CRED_PACK_PROTECTED_CREDENTIALS, buffer, bytes,
      nullptr, &user_size, nullptr, &domain_size, nullptr, &password_size);
  bool ok = false;
  if (user_size && user_size <= 32768 && domain_size <= 32768 && password_size && password_size <= 32768) {
    std::vector<wchar_t> user(user_size), domain(domain_size ? domain_size : 1), password(password_size);
    domain_size = static_cast<DWORD>(domain.size());
    if (CredUnPackAuthenticationBufferW(CRED_PACK_PROTECTED_CREDENTIALS, buffer, bytes,
        user.data(), &user_size, domain.data(), &domain_size, password.data(), &password_size)) {
      HANDLE token = nullptr;
      if (LogonUserW(user.data(), domain[0] ? domain.data() : nullptr, password.data(),
          LOGON32_LOGON_INTERACTIVE, LOGON32_PROVIDER_DEFAULT, &token)) {
        ok = SameWindowsUser(token); CloseHandle(token);
      }
    }
    SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
    SecureZeroMemory(user.data(), user.size() * sizeof(wchar_t));
    SecureZeroMemory(domain.data(), domain.size() * sizeof(wchar_t));
  }
  SecureZeroMemory(buffer, bytes); CoTaskMemFree(buffer);
  if (!ok) error = "Windows could not verify the current account. No passwords were unlocked.";
  return ok;
}
bool Verify(HWND owner, std::string& error) {
#ifdef ROOTED_WINDOWS_HELLO
  bool initialized = false;
  try {
    winrt::init_apartment(winrt::apartment_type::multi_threaded); initialized = true;
    using namespace winrt::Windows::Security::Credentials::UI;
    using Operation = winrt::Windows::Foundation::IAsyncOperation<UserConsentVerificationResult>;
    auto availability = UserConsentVerifier::CheckAvailabilityAsync().get();
    if (availability == UserConsentVerifierAvailability::Available) {
      auto interop = winrt::get_activation_factory<UserConsentVerifier, IUserConsentVerifierInterop>();
      Operation operation{nullptr};
      const winrt::hstring message{L"ROOTED: просмотр сохранённых паролей"};
      winrt::check_hresult(interop->RequestVerificationForWindowAsync(owner,
          reinterpret_cast<HSTRING>(winrt::get_abi(message)),
          winrt::guid_of<Operation>(), winrt::put_abi(operation)));
      const auto result = operation.get();
      winrt::uninit_apartment(); initialized = false;
      if (result == UserConsentVerificationResult::Verified) return true;
      error = result == UserConsentVerificationResult::Canceled ? "cancelled" : "Windows Hello did not verify you. Try again in Windows.";
      return false; // Never weaken a cancelled/failed Hello challenge.
    }
    winrt::uninit_apartment(); initialized = false;
    if (availability == UserConsentVerifierAvailability::DeviceBusy ||
        availability == UserConsentVerifierAvailability::DisabledByPolicy) {
      error = "Windows verification is busy or disabled by policy."; return false;
    }
  } catch (const winrt::hresult_error&) {
    if (initialized) winrt::uninit_apartment();
    error = "Windows verification failed. No passwords were unlocked."; return false;
  }
#endif
  return VerifyPassword(owner, error);
}
bool verifying = false; // UI-thread-only; no overlapping OS prompts.
using VerificationCompletion = std::function<void(bool, const std::string&)>;
void CompleteVerification(bool ok, std::string error, VerificationCompletion completion) {
  CEF_REQUIRE_UI_THREAD();
  verifying = false;
  completion(ok, error);
}
void VerifyOnWorker(HWND owner, VerificationCompletion completion) {
  std::string error;
  const bool ok = IsWindow(owner) && Verify(owner, error);
  // CEF's base::BindOnce rejects stateful/capturing lambdas. Bind owned arguments
  // to free functions instead; all manager state is still completed on the UI.
  CefPostTask(TID_UI, base::BindOnce(&CompleteVerification, ok, std::move(error), std::move(completion)));
}
}

void RootedVerifyDevice(HWND owner, std::function<void(bool, const std::string&)> completion) {
  CEF_REQUIRE_UI_THREAD();
  if (!completion) return;
  if (verifying || !owner || !IsWindow(owner)) { completion(false, "Windows verification is already open or the window closed."); return; }
  verifying = true;
  const auto failed = completion;
  if (!CefPostTask(TID_FILE_USER_BLOCKING, base::BindOnce(&VerifyOnWorker, owner, std::move(completion)))) {
    verifying = false; failed(false, "Windows verification worker is unavailable. Try again.");
  }
}
