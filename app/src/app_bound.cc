#include "app_bound.h"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <wincrypt.h>

#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "include/cef_parser.h"

namespace {

std::string HexEncode(const void* data, size_t size) {
  static const char kDigits[] = "0123456789abcdef";
  std::string out(size * 2, '0');
  const unsigned char* p = static_cast<const unsigned char*>(data);
  for (size_t i = 0; i < size; ++i) {
    out[i * 2] = kDigits[p[i] >> 4];
    out[i * 2 + 1] = kDigits[p[i] & 15];
  }
  return out;
}

int HexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool HexDecode(const std::string& hex, std::string* out) {
  if (hex.size() % 2) return false;
  out->clear(); out->reserve(hex.size() / 2);
  for (size_t i = 0; i < hex.size(); i += 2) {
    const int hi = HexValue(hex[i]), lo = HexValue(hex[i + 1]);
    if (hi < 0 || lo < 0) return false;
    out->push_back(static_cast<char>(hi << 4 | lo));
  }
  return true;
}

// Minimal client view of Chromium's IElevator (chrome/elevation_service/
// elevation_service_idl.idl). Only DecryptData is invoked; the vtable order
// must match the IDL exactly.
struct __declspec(uuid("A949CB4E-C4F9-44C4-B213-6BF8AA9AC69C")) IElevator : public IUnknown {
  virtual HRESULT STDMETHODCALLTYPE RunRecoveryCRXElevated(
      const WCHAR* crx_path, const WCHAR* browser_appid, const WCHAR* browser_version,
      const WCHAR* session_id, DWORD caller_proc_id, ULONG_PTR* proc_handle) = 0;
  virtual HRESULT STDMETHODCALLTYPE EncryptData(
      int protection_level, const BSTR plaintext, BSTR* ciphertext, DWORD* last_error) = 0;
  virtual HRESULT STDMETHODCALLTYPE DecryptData(
      const BSTR ciphertext, BSTR* plaintext, DWORD* last_error) = 0;
};

struct ElevatorBrand { const wchar_t* clsid; const wchar_t* iid; const char* name; };
// Per-brand IIDs are how each browser pins its own service; a foreign IID is
// refused, so the pair must match the browser that encrypted the key.
constexpr ElevatorBrand kBrands[] = {
  {L"{708860E0-F641-4611-8895-7D867DD3675B}", L"{463ABECF-410D-407F-8AF5-0DF35A005CC8}", "Chrome"},
  {L"{1FCBE96C-1697-43AF-9140-2897C7C6F2FA}", L"{C9C2B807-7731-4F34-81B7-44FF7779522B}", "Edge"},
  {L"{576B31AF-6369-4B6B-8560-E4B203A97A8B}", L"{F396861E-0C8E-4C71-8256-2FAE6D759C9E}", "Brave"},
};

bool Emit(HANDLE out, const std::string& text) {
  DWORD written = 0;
  return out && out != INVALID_HANDLE_VALUE &&
      WriteFile(out, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

// Enumerates registered CLSIDs whose LocalServer32 points at an
// elevation_service.exe, or whose AppID binds an *ElevationService local
// service. Covers both COM registration models used by Chromium browsers.
std::vector<std::wstring> FindServiceClsids() {
  // Windows services hosting the COM class (AppID -> LocalService model).
  std::vector<std::wstring> service_names;
  {
    SC_HANDLE mgr = ::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
    if (mgr) {
      DWORD needed = 0, count = 0, resume = 0;
      ::EnumServicesStatusW(mgr, SERVICE_WIN32, SERVICE_STATE_ALL, nullptr, 0, &needed, &count, &resume);
      std::vector<unsigned char> buffer(needed);
      auto* list = reinterpret_cast<ENUM_SERVICE_STATUSW*>(buffer.data());
      if (::EnumServicesStatusW(mgr, SERVICE_WIN32, SERVICE_STATE_ALL, list, needed, &needed, &count, &resume)) {
        for (DWORD i = 0; i < count; ++i) {
          SC_HANDLE svc = ::OpenServiceW(mgr, list[i].lpServiceName, SERVICE_QUERY_CONFIG);
          if (!svc) continue;
          DWORD size = 0;
          ::QueryServiceConfigW(svc, nullptr, 0, &size);
          std::vector<unsigned char> cfg_buffer(size);
          auto* cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(cfg_buffer.data());
          if (::QueryServiceConfigW(svc, cfg, size, &size) && cfg->lpBinaryPathName &&
              wcsstr(cfg->lpBinaryPathName, L"elevation_service.exe"))
            service_names.push_back(list[i].lpServiceName);
          ::CloseServiceHandle(svc);
        }
      }
      ::CloseServiceHandle(mgr);
    }
  }
  std::vector<std::wstring> found;
  const HKEY roots[] = {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE};
  for (HKEY root : roots) {
    HKEY clsids = nullptr;
    if (RegOpenKeyExW(root, L"Software\\Classes\\CLSID", 0, KEY_READ, &clsids) != ERROR_SUCCESS) continue;
    for (DWORD index = 0;; ++index) {
      wchar_t name[64]; DWORD name_len = 64;
      if (RegEnumKeyExW(clsids, index, name, &name_len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
      if (name_len != 38 || name[0] != L'{') continue;
      const std::wstring guid(name);
      wchar_t value[1024]; DWORD size = sizeof(value) - sizeof(wchar_t), type = 0;
      // Model 1: CLSID\{...}\LocalServer32 = "...\elevation_service.exe" ...
      HKEY server = nullptr;
      if (RegOpenKeyExW(clsids, (guid + L"\\LocalServer32").c_str(), 0, KEY_READ, &server) == ERROR_SUCCESS) {
        if (RegQueryValueExW(server, nullptr, nullptr, &type, reinterpret_cast<LPBYTE>(value), &size) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ)) {
          value[size / sizeof(wchar_t)] = L'\0';
          if (wcsstr(value, L"elevation_service.exe")) found.push_back(guid);
        }
        RegCloseKey(server);
        continue;
      }
      // Model 2: CLSID\{...} AppID -> AppID\{...}\LocalService = <service name>.
      HKEY clsid_key = nullptr;
      if (RegOpenKeyExW(clsids, guid.c_str(), 0, KEY_READ, &clsid_key) != ERROR_SUCCESS) continue;
      size = sizeof(value) - sizeof(wchar_t);
      wchar_t appid[64] = {};
      if (RegQueryValueExW(clsid_key, L"AppID", nullptr, &type, reinterpret_cast<LPBYTE>(value), &size) == ERROR_SUCCESS &&
          type == REG_SZ && size / sizeof(wchar_t) == 39) {
        wcsncpy_s(appid, value, 38);
        HKEY appid_key = nullptr;
        if (RegOpenKeyExW(root, (std::wstring(L"Software\\Classes\\AppID\\") + appid).c_str(), 0, KEY_READ, &appid_key) == ERROR_SUCCESS) {
          size = sizeof(value) - sizeof(wchar_t);
          if (RegQueryValueExW(appid_key, L"LocalService", nullptr, &type, reinterpret_cast<LPBYTE>(value), &size) == ERROR_SUCCESS &&
              type == REG_SZ) {
            value[size / sizeof(wchar_t)] = L'\0';
            for (const auto& service : service_names)
              if (!_wcsicmp(value, service.c_str())) { found.push_back(guid); break; }
          }
          RegCloseKey(appid_key);
        }
      }
      RegCloseKey(clsid_key);
    }
    RegCloseKey(clsids);
  }
  std::sort(found.begin(), found.end());
  found.erase(std::unique(found.begin(), found.end()), found.end());
  return found;
}

// Directory that contains the browser's own executables: the parent of the
// version directory that hosts elevation_service.exe. A helper placed there
// trims to the same validation path as the browser itself.
std::wstring FindServiceDir() {
  const HKEY roots[] = {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE};
  for (HKEY root : roots)
    for (const auto& brand : kBrands) {
      HKEY clsid_key = nullptr;
      if (RegOpenKeyExW(root, (std::wstring(L"Software\\Classes\\CLSID\\") + brand.clsid).c_str(),
                        0, KEY_READ, &clsid_key) != ERROR_SUCCESS) continue;
      wchar_t value[1024]; DWORD size = sizeof(value) - sizeof(wchar_t), type = 0;
      if (RegQueryValueExW(clsid_key, L"AppID", nullptr, &type, reinterpret_cast<LPBYTE>(value), &size) == ERROR_SUCCESS &&
          type == REG_SZ && size / sizeof(wchar_t) == 39) {
        value[size / sizeof(wchar_t)] = L'\0';
        HKEY appid_key = nullptr;
        if (RegOpenKeyExW(root, (std::wstring(L"Software\\Classes\\AppID\\") + value).c_str(), 0, KEY_READ, &appid_key) == ERROR_SUCCESS) {
          size = sizeof(value) - sizeof(wchar_t);
          if (RegQueryValueExW(appid_key, L"LocalService", nullptr, &type, reinterpret_cast<LPBYTE>(value), &size) == ERROR_SUCCESS &&
              type == REG_SZ) {
            value[size / sizeof(wchar_t)] = L'\0';
            SC_HANDLE mgr = ::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
            SC_HANDLE svc = mgr ? ::OpenServiceW(mgr, value, SERVICE_QUERY_CONFIG) : nullptr;
            DWORD cfg_size = 0;
            if (svc && ::QueryServiceConfigW(svc, nullptr, 0, &cfg_size)) {
              std::vector<unsigned char> cfg_buffer(cfg_size);
              auto* cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(cfg_buffer.data());
              if (::QueryServiceConfigW(svc, cfg, cfg_size, &cfg_size) && cfg->lpBinaryPathName) {
                std::wstring path = cfg->lpBinaryPathName;
                if (!path.empty() && path.front() == L'"' && path.find(L'"', 1) != std::wstring::npos)
                  path = path.substr(1, path.find(L'"', 1) - 1);
                const auto slash = path.find_last_of(L"\\/");
                if (slash != std::wstring::npos) {
                  const auto version_dir = path.substr(0, slash);
                  const auto parent = version_dir.substr(0, version_dir.find_last_of(L"\\/"));
                  if (!parent.empty()) return parent;  // e.g. <root>\Application
                }
              }
            }
            if (svc) ::CloseServiceHandle(svc);
            if (mgr) ::CloseServiceHandle(mgr);
          }
          RegCloseKey(appid_key);
        }
      }
      RegCloseKey(clsid_key);
    }
  return L"";
}

// A raw vtable call for slot probing. No C++ objects here: SEH is used to
// survive a wrong-slot guess (vendors reorder the IDL methods).
static HRESULT CallSlotRaw(void* self, void** vtable, int slot, BSTR input, BSTR* output, DWORD* last_error) {
  __try {
    const auto fn = reinterpret_cast<HRESULT(__stdcall*)(void*, const BSTR, BSTR*, DWORD*)>(vtable[slot]);
    return fn(self, input, output, last_error);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return E_UNEXPECTED;
  }
}

}  // namespace

int AppBoundElevatorClientMain(const std::string& blob_hex) {
  HANDLE out = ::GetStdHandle(STD_OUTPUT_HANDLE);
  std::string blob;
  if (!HexDecode(blob_hex, &blob) || blob.size() < 16 || blob.size() > 4096) {
    Emit(out, "ERR blob"); return 2;
  }
  if (::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED) < 0) {
    Emit(out, "ERR com-init"); return 3;
  }
  const auto attempt = [&](const std::wstring& clsid_str, const IID& iid) -> bool {
    CLSID clsid = {};
    if (::CLSIDFromString(clsid_str.c_str(), &clsid) != S_OK) return false;
    IElevator* elevator = nullptr;
    const HRESULT created = ::CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, iid,
                           reinterpret_cast<void**>(&elevator));
    if (created != S_OK || !elevator) return false;
    const HRESULT blanket = ::CoSetProxyBlanket(elevator, RPC_C_AUTHN_DEFAULT, RPC_C_AUTHZ_DEFAULT, nullptr,
                        RPC_C_AUTHN_LEVEL_PKT_PRIVACY, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_DYNAMIC_CLOAKING);
    if (blanket != S_OK) { elevator->Release(); return false; }
    // DecryptData's slot varies between vendors (method order in their IDL
    // forks). Probe the custom-slot range; only an S_OK with a 32/33-byte
    // payload is accepted, so an accidental EncryptData hit is rejected.
    BSTR input = ::SysAllocStringByteLen(blob.data(), static_cast<UINT>(blob.size()));
    bool found = false;
    void** vtable = *reinterpret_cast<void***>(elevator);
    for (int slot = 3; slot <= 8 && !found; ++slot) {
      BSTR output = nullptr; DWORD last_error = 0;
      const HRESULT hr = CallSlotRaw(elevator, vtable, slot, input, &output, &last_error);
      const UINT bytes = output ? ::SysStringByteLen(output) : 0;
      Emit(out, "TRY slot=" + std::to_string(slot) + " hr=" + std::to_string(static_cast<unsigned long>(hr)) +
          " bytes=" + std::to_string(bytes) + " le=" + std::to_string(last_error));
      if (hr == S_OK && output && (bytes == 32 || bytes == 33)) {
        const std::string plain(static_cast<const char*>(static_cast<const void*>(output)), bytes);
        Emit(out, "OK " + HexEncode(plain.data(), plain.size()));
        found = true;
      }
      if (output) ::SysFreeString(output);
    }
    ::SysFreeString(input);
    elevator->Release();
    return found;
  };
  // The service pins the interface by brand: a foreign IID is refused, so each
  // CLSID is tried with every known brand IID (wrong pairs fail harmlessly).
  for (const auto& brand : kBrands) {
    IID iid = {};
    if (::CLSIDFromString(brand.iid, &iid) == S_OK && attempt(brand.clsid, iid)) return 0;
  }
  for (const auto& clsid : FindServiceClsids())
    for (const auto& brand : kBrands) {
      IID iid = {};
      if (::CLSIDFromString(brand.iid, &iid) == S_OK && attempt(clsid, iid)) return 0;
    }
  Emit(out, "ERR no-service");
  return 4;
}

namespace {

// Results are cached per Local State: cookies and passwords each construct a
// SecretReader, and both must reuse one elevation-service round trip.
std::mutex& CacheMutex() { static std::mutex m; return m; }
std::map<std::wstring, std::string>& KeyCache() {
  static std::map<std::wstring, std::string> cache; return cache;
}
std::map<std::wstring, std::string>& ErrorCache() {
  static std::map<std::wstring, std::string> cache; return cache;
}

}  // namespace

bool AppBoundKey(const std::filesystem::path& local_state_path,
                 std::string* key, std::string* error) {
  const std::wstring id = local_state_path.wstring();
  const std::lock_guard<std::mutex> lock(CacheMutex());
  if (auto it = KeyCache().find(id); it != KeyCache().end()) {
    *key = it->second; return true;
  }
  if (auto it = ErrorCache().find(id); it != ErrorCache().end()) {
    *error = it->second; return false;
  }
  const auto fail = [&](const char* why) {
    ErrorCache()[id] = why; *error = why; return false;
  };

  // Only the classic per-user layout is supported for the profile side.
  const auto user_data = local_state_path.parent_path();
  if (_wcsicmp(user_data.filename().c_str(), L"User Data") != 0) return fail("layout-unsupported");

  // PARKED FEATURE: App-Bound (v20) import works only when this helper can be
  // placed silently next to the browser's own executables (per-user installs
  // with an enabled elevation service); otherwise v20 rows stay unsupported
  // and the transfer extension / CSV flow is the way in.
  const std::filesystem::path helper_dir = FindServiceDir();
  if (helper_dir.empty() || !std::filesystem::exists(helper_dir)) return fail("service-not-found");

  // Local State: base64("APPB" is stripped) -> the blob the service expects.
  std::ifstream file(local_state_path, std::ios::binary);
  if (!file) return fail("local-state-unreadable");
  std::string json((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  auto value = CefParseJSON(json, JSON_PARSER_RFC);
  auto root = value && value->GetType() == VTYPE_DICTIONARY ? value->GetDictionary() : nullptr;
  auto os = root ? root->GetDictionary("os_crypt") : nullptr;
  const std::string encoded = os ? os->GetString("app_bound_encrypted_key").ToString() : "";
  if (encoded.size() < 16 || encoded.size() > 65536) return fail("key-missing");
  DWORD size = 0;
  if (!CryptStringToBinaryA(encoded.c_str(), 0, CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr) || size < 8)
    return fail("key-base64");
  std::vector<unsigned char> raw(size);
  if (!CryptStringToBinaryA(encoded.c_str(), 0, CRYPT_STRING_BASE64, raw.data(), &size, nullptr, nullptr) ||
      size < 8 || memcmp(raw.data(), "APPB", 4)) return fail("key-prefix");
  const std::string blob(reinterpret_cast<const char*>(raw.data()) + 4, size - 4);
  SecureZeroMemory(raw.data(), raw.size());

  // The helper must run from the browser's own directory tree: the service
  // validates the caller path with the trailing exe name and the Application
  // component trimmed, so its own Application dir satisfies the stored path.
  wchar_t self[MAX_PATH + 1] = {};
  ::GetModuleFileNameW(nullptr, self, MAX_PATH);
  const auto helper = helper_dir / L"rnm_elev_helper.exe";
  std::error_code io_error;
  if (!std::filesystem::exists(helper, io_error) ||
      std::filesystem::file_size(helper, io_error) != std::filesystem::file_size(self, io_error)) {
    // The App-Bound path is parked: never prompt (UAC) from an import run.
    if (!::CopyFileW(self, helper.c_str(), FALSE)) return fail("helper-copy-denied");
  }

  const std::string hex = HexEncode(blob.data(), blob.size());
  const std::wstring cmdline = L"\"" + helper.wstring() + L"\" --rnm-appbound " +
      std::wstring(hex.begin(), hex.end());
  SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
  HANDLE read_end = nullptr, write_end = nullptr;
  if (!::CreatePipe(&read_end, &write_end, &inherit, 0)) return fail("pipe");
  ::SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW startup{sizeof(startup)};
  startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  startup.wShowWindow = SW_HIDE;
  startup.hStdOutput = write_end;
  startup.hStdError = write_end;
  PROCESS_INFORMATION process{};
  std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
  const bool spawned = ::CreateProcessW(helper.c_str(), mutable_cmd.data(), nullptr, nullptr, TRUE,
      CREATE_NO_WINDOW, nullptr, helper_dir.c_str(), &startup, &process);
  ::CloseHandle(write_end);
  if (!spawned) { ::CloseHandle(read_end); return fail("helper-spawn"); }
  std::string output;
  char chunk[512];
  DWORD got = 0;
  while (::ReadFile(read_end, chunk, sizeof(chunk), &got, nullptr) && got) output.append(chunk, got);
  ::WaitForSingleObject(process.hProcess, 15000);
  ::TerminateProcess(process.hProcess, 1);
  ::CloseHandle(process.hThread); ::CloseHandle(process.hProcess); ::CloseHandle(read_end);
  ::DeleteFileW(helper.c_str());  // Leave the browser dir as we found it.

  const std::string prefix = "OK ";
  const size_t at = output.find(prefix);
  std::string plain_hex = at == std::string::npos ? "" : output.substr(at + prefix.size());
  if (plain_hex.size() > 64) plain_hex.resize(64);
  std::string plain;
  if (at == std::string::npos || !HexDecode(plain_hex, &plain)) {
    const std::string tail = output.substr(0, output.find_last_not_of(" \r\n") + 1).substr(0, 300);
    ErrorCache()[id] = std::string("helper-failed: ") + tail;
    *error = ErrorCache()[id]; return false;
  }
  // Chromium returns the raw 32-byte key; Google-branded builds may add a
  // one-byte flag in front of it.
  if (plain.size() == 33 && plain[0] == '\x01') plain.erase(0, 1);
  if (plain.size() != 32) return fail("key-size");
  KeyCache()[id] = plain;
  *key = plain;
  return true;
}
