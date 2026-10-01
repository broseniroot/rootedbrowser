#include "import_wizard.h"
#include "app_bound.h"
#include "bookmark_html.h"
#include "password_csv.h"
#include <cmath>
#include "storage.h"
#include <shlobj.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <wincodec.h>
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "gdi32.lib")
#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <map>
#include <mutex>
#include <cwctype>
#include <stdexcept>
#include <utility>
#include <vector>
#include "include/cef_cookie.h"
#include "include/cef_parser.h"
#include "include/cef_task.h"
#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include "include/wrapper/cef_closure_task.h"

namespace {
struct sqlite3;
struct sqlite3_stmt;
struct sqlite3_backup;
constexpr int SQLITE_OK = 0, SQLITE_ROW = 100, SQLITE_DONE = 101;
constexpr int SQLITE_OPEN_READONLY = 1, SQLITE_OPEN_READWRITE = 2, SQLITE_OPEN_CREATE = 4;
constexpr int SQLITE_INTEGER = 1, SQLITE_TEXT = 3, SQLITE_BLOB = 4;
constexpr long long kEpochMicros = 11644473600000000LL;

struct DbError : std::runtime_error { using std::runtime_error::runtime_error; };
struct SqliteApi {
  HMODULE dll = nullptr;
  int (__cdecl *open)(const char*, sqlite3**, int, const char*) = nullptr;
  int (__cdecl *close)(sqlite3*) = nullptr;
  int (__cdecl *prepare)(sqlite3*, const char*, int, sqlite3_stmt**, const char**) = nullptr;
  int (__cdecl *step)(sqlite3_stmt*) = nullptr;
  int (__cdecl *finalize)(sqlite3_stmt*) = nullptr;
  const unsigned char* (__cdecl *text)(sqlite3_stmt*, int) = nullptr;
  const void* (__cdecl *blob)(sqlite3_stmt*, int) = nullptr;
  int (__cdecl *bytes)(sqlite3_stmt*, int) = nullptr;
  long long (__cdecl *i64)(sqlite3_stmt*, int) = nullptr;
  int (__cdecl *type)(sqlite3_stmt*, int) = nullptr;
  sqlite3_backup* (__cdecl *backup_init)(sqlite3*, const char*, sqlite3*, const char*) = nullptr;
  int (__cdecl *backup_step)(sqlite3_backup*, int) = nullptr;
  int (__cdecl *backup_finish)(sqlite3_backup*) = nullptr;
  bool Load() {
    if (dll) return true;
    dll = LoadLibraryW(L"winsqlite3.dll");
    if (!dll) return false;
#define FN(member, name) member = reinterpret_cast<decltype(member)>(GetProcAddress(dll, name)); if (!member) { FreeLibrary(dll); dll = nullptr; return false; }
    FN(open, "sqlite3_open_v2"); FN(close, "sqlite3_close");
    FN(prepare, "sqlite3_prepare_v2"); FN(step, "sqlite3_step");
    FN(finalize, "sqlite3_finalize"); FN(text, "sqlite3_column_text");
    FN(blob, "sqlite3_column_blob"); FN(bytes, "sqlite3_column_bytes");
    FN(i64, "sqlite3_column_int64"); FN(type, "sqlite3_column_type");
    FN(backup_init, "sqlite3_backup_init"); FN(backup_step, "sqlite3_backup_step");
    FN(backup_finish, "sqlite3_backup_finish");
#undef FN
    return true;
  }
  ~SqliteApi() { if (dll) FreeLibrary(dll); }
};
SqliteApi& DB() { thread_local SqliteApi api; return api; }
struct Connection {
  sqlite3* ptr = nullptr;
  ~Connection() { if (ptr) DB().close(ptr); }
};
// SQLite's online backup, not an independent copy of DB/WAL/SHM. The readonly
// connection sees committed WAL frames under SQLite's locks; SHM is never copied.
// BUSY/LOCKED, missing/corrupt WAL, open and backup failures are errors, not zero.
// The destination is memory-only: no plaintext temporary databases remain on disk.
struct Snapshot {
  Connection source, copy;
  explicit Snapshot(const std::filesystem::path& path) {
    if (!DB().Load()) throw DbError("sqlite_unavailable");
    auto utf = CefString(path.wstring()).ToString();
    if (DB().open(utf.c_str(), &source.ptr, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
      throw DbError("database_open_failed");
    if (DB().open(":memory:", &copy.ptr, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK)
      throw DbError("snapshot_open_failed");
    auto backup = DB().backup_init(copy.ptr, "main", source.ptr, "main");
    if (!backup) throw DbError("wal_snapshot_init_failed");
    const int step = DB().backup_step(backup, -1);
    const int finish = DB().backup_finish(backup);
    if (step != SQLITE_DONE || finish != SQLITE_OK) throw DbError("wal_snapshot_failed_close_source_browser");
  }
};
struct Statement {
  sqlite3_stmt* ptr = nullptr;
  Statement(sqlite3* db, const std::string& sql) {
    if (DB().prepare(db, sql.c_str(), -1, &ptr, nullptr) != SQLITE_OK) {
      if (ptr) DB().finalize(ptr);
      ptr = nullptr;
      throw DbError("database_prepare_failed");
    }
  }
  ~Statement() { if (ptr) DB().finalize(ptr); }
  bool Next() {
    const int result = DB().step(ptr);
    if (result == SQLITE_ROW) return true;
    if (result != SQLITE_DONE) throw DbError("database_step_failed");
    return false;
  }
  std::string Text(int column) const {
    if (DB().type(ptr, column) != SQLITE_TEXT) throw DbError("invalid_text_column");
    const auto* text = DB().text(ptr, column);
    const int length = DB().bytes(ptr, column);
    if (!text && length) throw DbError("database_text_failed");
    return length ? std::string(reinterpret_cast<const char*>(text), length) : std::string();
  }
  long long Int(int column) const {
    if (DB().type(ptr, column) != SQLITE_INTEGER) throw DbError("invalid_integer_column");
    return DB().i64(ptr, column);
  }
};
std::set<std::string> Columns(sqlite3* db, const char* table) {
  Statement query(db, std::string("PRAGMA table_info(") + table + ")");
  std::set<std::string> columns;
  while (query.Next()) columns.insert(query.Text(1));
  if (columns.empty()) throw DbError("missing_cookie_table");
  return columns;
}
std::string Column(const std::set<std::string>& columns, const char* name, const char* fallback) {
  return columns.count(name) ? std::string("\"") + name + "\"" : fallback;
}
void Require(const std::set<std::string>& columns, std::initializer_list<const char*> names) {
  for (auto name : names) if (!columns.count(name)) throw DbError("unsupported_cookie_schema");
}
std::string Json(CefRefPtr<CefDictionaryValue> dictionary) {
  auto value = CefValue::Create(); value->SetDictionary(dictionary);
  return CefWriteJSON(value, JSON_WRITER_DEFAULT);
}
CefRefPtr<CefValue> ReadJson(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return nullptr;
  std::string text((std::istreambuf_iterator<char>(file)), {});
  return file.bad() ? nullptr : CefParseJSON(text, JSON_PARSER_RFC);
}
void Wipe(std::string& text) { SecureZeroMemory(text.data(), text.size()); text.clear(); }
struct Profile { std::string id, name, kind; std::filesystem::path path, local_state; };
// Accessed only on TID_UI. Worker tasks own copies, never references to this cache.
std::vector<Profile> profiles;
unsigned long long scan_generation = 0;
std::weak_ptr<RootedImportOperation> active_import;
std::filesystem::path Env(const wchar_t* name) {
  wchar_t* buffer = nullptr; size_t size = 0;
  _wdupenv_s(&buffer, &size, name);
  std::filesystem::path result = buffer ? buffer : L""; free(buffer); return result;
}
void AddChromium(std::vector<Profile>& found, const std::string& name, const std::filesystem::path& base) {
  if (!std::filesystem::exists(base)) return;
  for (const auto& entry : std::filesystem::directory_iterator(base)) {
    if (!entry.is_directory()) continue;
    auto leaf = entry.path().filename().wstring();
    if (leaf != L"Default" && leaf.rfind(L"Profile ", 0) != 0) continue;
    found.push_back({"", name + (leaf == L"Default" ? "" : " / " + CefString(leaf).ToString()),
                     "chromium", entry.path(), base / L"Local State"});
  }
}
std::vector<Profile> ScanProfiles() {
  std::vector<Profile> found;
  auto local = Env(L"LOCALAPPDATA"), roam = Env(L"APPDATA");
  if (!local.empty()) {
    AddChromium(found, "Chrome", local / L"Google/Chrome/User Data");
    AddChromium(found, "Microsoft Edge", local / L"Microsoft/Edge/User Data");
    AddChromium(found, "Brave", local / L"BraveSoftware/Brave-Browser/User Data");
    AddChromium(found, "Vivaldi", local / L"Vivaldi/User Data");
  }
  if (!roam.empty()) {
    auto opera = roam / L"Opera Software/Opera Stable";
    if (std::filesystem::exists(opera)) found.push_back({"", "Opera", "chromium", opera, opera / L"Local State"});
    auto firefox = roam / L"Mozilla/Firefox/Profiles";
    if (std::filesystem::exists(firefox))
      for (const auto& entry : std::filesystem::directory_iterator(firefox))
        if (entry.is_directory()) found.push_back({"", "Firefox / " + CefString(entry.path().filename().wstring()).ToString(), "firefox", entry.path(), {}});
  }
  return found;
}
std::filesystem::path CookiePath(const Profile& profile) {
  if (profile.kind == "firefox") return profile.path / L"cookies.sqlite";
  auto path = profile.path / L"Network/Cookies";
  return std::filesystem::exists(path) ? path : profile.path / L"Cookies";
}
std::filesystem::path SourcePath(const Profile& profile, const std::string& type) {
  if (type == "cookies") return CookiePath(profile);
  if (profile.kind == "firefox") return profile.path / (type == "passwords" ? L"logins.json" : L"places.sqlite");
  return profile.path / (type == "bookmarks" ? L"Bookmarks" : type == "history" ? L"History" : L"Login Data");
}
bool SourceMissing(const Profile& profile, const std::string& type) {
  std::error_code error;
  const bool exists = std::filesystem::exists(SourcePath(profile, type), error);
  if (error) throw DbError("source_access_failed"); // Never turn denied access into a zero count.
  return !exists;
}
std::string ProfileVersion(const Profile& profile) {
  if (profile.kind != "chromium") return {};
  std::ifstream file(profile.local_state.parent_path() / L"Last Version", std::ios::binary);
  std::string version; char c;
  while (version.size() < 64 && file.get(c) && c != '\r' && c != '\n') version += c;
  if (version.empty() || version.size() >= 64 || version.front() == '.' || version.back() == '.' ||
      version.find_first_not_of("0123456789.") != std::string::npos ||
      version.find("..") != std::string::npos || std::count(version.begin(), version.end(), '.') != 3) return {};
  return version;
}
// Authentic browser icon: read the installed executable's own icon and encode
// it as a PNG data URI so the import cards show the real brand mark. Cached
// per exe path; a missing or unreadable binary simply yields no icon (the UI
// falls back to the letter mark).
std::wstring BrowserExePath(const Profile& profile) {
  const auto starts = [&](const char* p) { return profile.name.rfind(p, 0) == 0; };
  const wchar_t* leaf =
      profile.kind == "firefox" ? L"firefox.exe" :
      starts("Chrome") ? L"chrome.exe" :
      starts("Microsoft Edge") ? L"msedge.exe" :
      starts("Brave") ? L"brave.exe" :
      starts("Vivaldi") ? L"vivaldi.exe" :
      starts("Opera") ? L"opera.exe" : nullptr;
  if (!leaf) return {};
  // HKLM/HKCU "App Paths" is the canonical install location for both machine-
  // and per-user installs; the profile dir under LocalAppData does not imply
  // the executable lives next to it.
  const HKEY roots[] = {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER};
  const wchar_t* bases[] = {
    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\",
    L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\App Paths\\"};
  for (HKEY root : roots) for (const wchar_t* base : bases) {
    HKEY key = nullptr;
    if (::RegOpenKeyExW(root, (std::wstring(base) + leaf).c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) continue;
    wchar_t value[1024]; DWORD size = sizeof(value) - sizeof(wchar_t), type = 0;
    std::wstring path;
    if (::RegQueryValueExW(key, nullptr, nullptr, &type, reinterpret_cast<LPBYTE>(value), &size) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ)) {
      value[size / sizeof(wchar_t)] = L'\0';
      path = value;
      if (!path.empty() && path.front() == L'"') {
        const auto close = path.find(L'"', 1);
        if (close != std::wstring::npos) path = path.substr(1, close - 1);
      }
    }
    ::RegCloseKey(key);
    std::error_code ec;
    if (!path.empty() && std::filesystem::exists(path, ec)) return path;
  }
  // Firefox often ships without an App Paths entry; try its standard locations.
  if (profile.kind == "firefox")
    for (const wchar_t* base : {L"C:\\Program Files\\Mozilla Firefox", L"C:\\Program Files (x86)\\Mozilla Firefox"}) {
      std::error_code ec; auto p = std::filesystem::path(base) / L"firefox.exe";
      if (std::filesystem::exists(p, ec)) return p.wstring();
    }
  return {};
}
std::string IconPngDataUri(HICON icon) {
  IWICImagingFactory* factory = nullptr; IWICBitmap* bitmap = nullptr;
  IStream* stream = nullptr; IWICBitmapEncoder* encoder = nullptr; IWICBitmapFrameEncode* frame = nullptr;
  std::string result;
  if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return {};
  if (SUCCEEDED(factory->CreateBitmapFromHICON(icon, &bitmap)) && bitmap) {
    if (SUCCEEDED(::CreateStreamOnHGlobal(nullptr, TRUE, &stream)) && stream &&
        SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && encoder &&
        SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && frame) {
      WICPixelFormatGUID pixel_format = GUID_WICPixelFormat32bppBGRA;
      if (SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(32, 32)) &&
          SUCCEEDED(frame->SetPixelFormat(&pixel_format)) &&
          SUCCEEDED(frame->WriteSource(bitmap, nullptr)) && SUCCEEDED(frame->Commit())) {
        encoder->Commit();
        HGLOBAL handle = nullptr;
        if (SUCCEEDED(::GetHGlobalFromStream(stream, &handle)) && handle) {
          const SIZE_T size = ::GlobalSize(handle);
          void* memory = ::GlobalLock(handle);
          if (memory && size) {
            DWORD chars = 0;
            ::CryptBinaryToStringA(static_cast<const BYTE*>(memory), static_cast<DWORD>(size),
                CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &chars);
            std::string b64(chars ? chars - 1 : 0, '\0');
            if (chars && ::CryptBinaryToStringA(static_cast<const BYTE*>(memory), static_cast<DWORD>(size),
                    CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, b64.data(), &chars))
              result = "data:image/png;base64," + b64;
            ::GlobalUnlock(handle);
          }
        }
      }
    }
    if (frame) frame->Release();
    if (encoder) encoder->Release();
    if (stream) stream->Release();
    bitmap->Release();
  }
  factory->Release();
  return result;
}
std::string BrowserIcon(const Profile& profile) {
  static std::mutex cache_mutex; static std::map<std::wstring, std::string> cache;
  const auto exe = BrowserExePath(profile);
  if (exe.empty()) return {};
  { std::lock_guard<std::mutex> lock(cache_mutex); auto it = cache.find(exe); if (it != cache.end()) return it->second; }
  std::string uri;
  const HRESULT coinited = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  HICON icon = nullptr;
  // ExtractAssociatedIconW always yields a 32x32 icon regardless of which sizes
  // the binary embeds; SHDefExtractIconW's small variant is missing for some
  // installers, so it is only a fallback.
  {
    std::wstring buffer = exe;
    WORD index = 0;
    icon = ::ExtractAssociatedIconW(::GetModuleHandleW(nullptr), buffer.data(), &index);
  }
  if (!icon) {
    HICON big = nullptr, little = nullptr;
    if (SUCCEEDED(::SHDefExtractIconW(exe.c_str(), 0, 0, &big, &little, 32))) {
      icon = little ? little : big;
      if (little && little != icon) ::DestroyIcon(little);
      if (big && big != icon) ::DestroyIcon(big);
    }
  }
  if (icon) {
    uri = IconPngDataUri(icon);
    ::DestroyIcon(icon);
  }
  if (SUCCEEDED(coinited)) ::CoUninitialize();
  std::lock_guard<std::mutex> lock(cache_mutex);
  cache[exe] = uri; return uri;
}
struct Issue { std::string profile, type, code; };
struct Counts {
  int bookmarks = 0, history = 0, cookies = 0, passwords = 0;
  int dbErrors = 0, readErrors = 0, unsupportedCookies = 0, unsupportedPasswords = 0;
  int decryptErrorsCookies = 0, decryptErrorsPasswords = 0, hostDigestErrors = 0;
  int skippedIsolationCookies = 0, invalidCookies = 0, expiredCookies = 0;
  int rejectedCookies = 0, passwordStoreErrors = 0, rejectedPasswords = 0, unsupportedSources = 0;
  int cookiesQueued = 0, cookiesPending = 0;
};
struct Visit { std::string url, title; int count; long long epoch; };
struct Bookmark { std::string url, title; };
struct ImportedCookie {
  ImportedCookie() = default;
  ImportedCookie(ImportedCookie&&) = default;
  ImportedCookie& operator=(ImportedCookie&&) = default;
  ~ImportedCookie() { Wipe(value); }
  std::string domain, name, value, path;
  bool secure = false, httpOnly = false, persistent = false;
  int sameSite = -1, sourceScheme = 0;
  long long expires = 0;
};
struct PasswordBatch { std::string json; int count = 0; };
struct Prepared {
  Counts counts;
  std::vector<Issue> issues;
  std::vector<Bookmark> bookmarks;
  std::vector<Visit> history;
  std::vector<ImportedCookie> cookies;
  std::vector<PasswordBatch> passwords;
  ~Prepared() {
    for (auto& cookie : cookies) Wipe(cookie.value);
    for (auto& batch : passwords) Wipe(batch.json);
  }
};
}

struct RootedImportOperation {
  std::atomic<bool> cancelled{false};
  // All fields other than cancelled are confined to TID_UI.
  RootedImportCompletion completion;
  Counts counts;
  std::vector<Issue> issues;
  std::shared_ptr<Prepared> prepared;
  CefRefPtr<CefCookieManager> manager;
  CefRefPtr<CefDictionaryValue> scan;
  size_t bookmarkIndex = 0, historyIndex = 0, passwordIndex = 0, cookieIndex = 0;
  bool completed = false, cancelledAtCompletion = false;
  bool flushStarted = false, cookiesFlushed = false, flushFailed = false;
  std::string phase = "reading";
};

namespace {
bool Dpapi(const void* data, int size, std::string* out) {
  if (!data || size <= 0) return false;
  DATA_BLOB input{static_cast<DWORD>(size), (BYTE*)data}, plain{};
  if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain)) return false;
  out->assign(reinterpret_cast<char*>(plain.pbData), plain.cbData);
  SecureZeroMemory(plain.pbData, plain.cbData); LocalFree(plain.pbData); return true;
}
bool ChromiumKey(const Profile& profile, std::vector<unsigned char>* key) {
  auto value = ReadJson(profile.local_state);
  auto root = value && value->GetType() == VTYPE_DICTIONARY ? value->GetDictionary() : nullptr;
  auto os = root ? root->GetDictionary("os_crypt") : nullptr;
  std::string encoded = os ? os->GetString("encrypted_key").ToString() : "";
  DWORD size = 0;
  if (encoded.empty() || !CryptStringToBinaryA(encoded.c_str(), 0, CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr) || size <= 5) return false;
  std::vector<unsigned char> raw(size);
  if (!CryptStringToBinaryA(encoded.c_str(), 0, CRYPT_STRING_BASE64, raw.data(), &size, nullptr, nullptr) || size <= 5 || memcmp(raw.data(), "DPAPI", 5)) return false;
  std::string plain;
  if (!Dpapi(raw.data() + 5, static_cast<int>(size - 5), &plain)) return false;
  key->assign(plain.begin(), plain.end()); Wipe(plain); return key->size() == 32;
}
bool AesGcm(const std::vector<unsigned char>& key, const void* data, int size, std::string* out) {
  if (key.size() != 32 || !data || size < 3 + 12 + 16) return false;
  const auto* raw = static_cast<const unsigned char*>(data);
  const ULONG cipherSize = static_cast<ULONG>(size - 3 - 12 - 16);
  BCRYPT_ALG_HANDLE alg = nullptr; BCRYPT_KEY_HANDLE handle = nullptr;
  DWORD objectSize = 0, done = 0;
  // A non-null output buffer authenticates even a zero-length GCM plaintext.
  std::vector<unsigned char> object, plain((std::max)(cipherSize, 1UL));
  bool ok = false;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) >= 0 &&
      BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) >= 0 &&
      BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objectSize, sizeof(objectSize), &done, 0) >= 0) {
    object.resize(objectSize);
    if (BCryptGenerateSymmetricKey(alg, &handle, object.data(), objectSize, (PUCHAR)key.data(), static_cast<ULONG>(key.size()), 0) >= 0) {
      BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info; BCRYPT_INIT_AUTH_MODE_INFO(info);
      info.pbNonce = (PUCHAR)(raw + 3); info.cbNonce = 12;
      info.pbTag = (PUCHAR)(raw + size - 16); info.cbTag = 16;
      ULONG got = 0;
      if (BCryptDecrypt(handle, (PUCHAR)(raw + 15), cipherSize, &info, nullptr, 0,
                        plain.data(), static_cast<ULONG>(plain.size()), &got, 0) >= 0 && got == cipherSize) {
        // Exact plaintext for every caller. Cookie framing belongs ONLY below.
        out->assign(reinterpret_cast<const char*>(plain.data()), got);
        ok = true;
      }
    }
  }
  if (handle) BCryptDestroyKey(handle);
  if (alg) BCryptCloseAlgorithmProvider(alg, 0);
  SecureZeroMemory(plain.data(), plain.size());
  if (!object.empty()) SecureZeroMemory(object.data(), object.size());
  return ok;
}
enum class SecretResult { Ok, UnsupportedV20, DecryptError };
struct SecretReader {
  const Profile& profile;
  std::vector<unsigned char> key;
  std::vector<unsigned char> app_bound;
  bool attempted = false, keyReady = false, appTried = false, appReady = false;
  std::string appBoundError;
  explicit SecretReader(const Profile& source) : profile(source) {}
  ~SecretReader() {
    if (!key.empty()) SecureZeroMemory(key.data(), key.size());
    if (!app_bound.empty()) SecureZeroMemory(app_bound.data(), app_bound.size());
  }
  SecretResult Read(const void* data, int size, std::string* out) {
    if (size >= 3 && data && !memcmp(data, "v20", 3)) {
      // App-Bound records use the same framing as v10/v11 (3-byte prefix,
      // 12-byte nonce, 16-byte tag); only the key comes from the browser's
      // own elevation service instead of Local State DPAPI.
      if (!appTried) {
        appTried = true;
        std::string raw, why;
        appReady = AppBoundKey(profile.local_state, &raw, &why);
        if (appReady) { app_bound.assign(raw.begin(), raw.end()); Wipe(raw); }
        else appBoundError = why;
      }
      return appReady && AesGcm(app_bound, data, size, out) ? SecretResult::Ok : SecretResult::UnsupportedV20;
    }
    if (size >= 3 && data && (!memcmp(data, "v10", 3) || !memcmp(data, "v11", 3))) {
      if (!attempted) { attempted = true; keyReady = ChromiumKey(profile, &key); }
      return keyReady && AesGcm(key, data, size, out) ? SecretResult::Ok : SecretResult::DecryptError;
    }
    if (size == 0) { out->clear(); return SecretResult::Ok; }
    return Dpapi(data, size, out) ? SecretResult::Ok : SecretResult::DecryptError;
  }
};
bool CookieHostDigest(const std::string& host, std::string* value) {
  if (value->size() < 32 || host.size() > ULONG_MAX) return false;
  BCRYPT_ALG_HANDLE alg = nullptr; BCRYPT_HASH_HANDLE hash = nullptr;
  DWORD objectSize = 0, done = 0;
  std::vector<unsigned char> object;
  std::array<unsigned char, 32> digest{};
  bool ok = false;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
      BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objectSize, sizeof(objectSize), &done, 0) >= 0) {
    object.resize(objectSize);
    if (BCryptCreateHash(alg, &hash, object.data(), objectSize, nullptr, 0, 0) >= 0 &&
        BCryptHashData(hash, (PUCHAR)host.data(), static_cast<ULONG>(host.size()), 0) >= 0 &&
        BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0) {
      unsigned char difference = 0;
      for (size_t i = 0; i < digest.size(); ++i) difference |= digest[i] ^ static_cast<unsigned char>((*value)[i]);
      ok = difference == 0;
    }
  }
  if (hash) BCryptDestroyHash(hash);
  if (alg) BCryptCloseAlgorithmProvider(alg, 0);
  if (ok) value->erase(0, 32);
  return ok;
}
int CookieVersion(sqlite3* db) {
  Statement query(db, "SELECT value FROM meta WHERE key='version'");
  if (!query.Next()) throw DbError("cookie_version_missing");
  std::string raw;
  if (DB().type(query.ptr, 0) == SQLITE_INTEGER) raw = std::to_string(query.Int(0));
  else raw = query.Text(0);
  if (raw.empty() || raw.size() > 9 || raw.find_first_not_of("0123456789") != std::string::npos) throw DbError("cookie_version_invalid");
  const int version = std::stoi(raw);
  if (version < 1 || query.Next()) throw DbError("cookie_version_invalid");
  return version;
}
long long NowMicros() {
  FILETIME time; GetSystemTimeAsFileTime(&time);
  ULARGE_INTEGER value; value.LowPart = time.dwLowDateTime; value.HighPart = time.dwHighDateTime;
  return static_cast<long long>(value.QuadPart / 10);
}
bool RepresentableHost(const std::string& domain) {
  const auto host = domain.size() && domain[0] == '.' ? domain.substr(1) : domain;
  if (host.empty() || host[0] == '.' || host.back() == '.') return false;
  // Avoid allowing a stored host to inject a port, URL credentials, path or query.
  // IPv6 literals are accepted only as a bracketed hexadecimal address.
  if (host.front() == '[' && host.back() == ']')
    return host.size() > 2 && host.substr(1, host.size() - 2).find_first_not_of("0123456789abcdefABCDEF:.") == std::string::npos;
  return host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._") == std::string::npos;
}
void ReadCookies(const Profile& profile, const RootedImportHandle& run, Prepared& result) {
  Snapshot snapshot(CookiePath(profile)); auto db = snapshot.copy.ptr;
  const bool firefox = profile.kind == "firefox";
  const auto columns = Columns(db, firefox ? "moz_cookies" : "cookies");
  const int version = firefox ? 0 : CookieVersion(db);
  std::string query;
  if (firefox) {
    Require(columns, {"host", "name", "value", "path", "isSecure", "isHttpOnly", "expiry"});
    query = "SELECT host,name,value,path,isSecure,isHttpOnly,expiry,X''," +
      Column(columns, "isSession", "(expiry=0)") + "," +
      Column(columns, "rawSameSite", Column(columns, "sameSite", "-1").c_str()) + "," +
      Column(columns, "originAttributes", "''") + "," + Column(columns, "partitionKey", "''") + "," +
      "(" + Column(columns, "isPartitioned", "0") + " OR " + Column(columns, "isPartitionedAttributeSet", "0") + ")," +
      Column(columns, "inBrowserElement", "0") + "," + Column(columns, "appId", "0") + ",0,-1 FROM moz_cookies";
  } else {
    Require(columns, {"host_key", "name", "value", "path", "is_secure", "is_httponly", "expires_utc", "encrypted_value"});
    query = "SELECT host_key,name,value,path,is_secure,is_httponly,expires_utc,encrypted_value," +
      Column(columns, "is_persistent", Column(columns, "has_expires", "(expires_utc<>0)").c_str()) + "," +
      Column(columns, "samesite", "-1") + "," + Column(columns, "top_frame_site_key", "''") + "," +
      Column(columns, "partition_key", "''") + "," + Column(columns, "is_partitioned", "0") + "," +
      Column(columns, "has_cross_site_ancestor", "0") + "," + Column(columns, "is_same_party", "0") + "," +
      Column(columns, "source_scheme", "0") + "," + Column(columns, "has_expires", "-1") + " FROM cookies";
  }
  Statement rows(db, query); SecretReader secrets(profile);
  std::vector<ImportedCookie> cookies;
  while (!run->cancelled.load() && rows.Next()) {
    // Never flatten a partition/container/private-browsing scope into global cookies.
    if (!rows.Text(10).empty() || !rows.Text(11).empty() || rows.Int(12) || rows.Int(13) || rows.Int(14)) {
      ++result.counts.skippedIsolationCookies; continue;
    }
    ImportedCookie cookie;
    cookie.domain = rows.Text(0); cookie.name = rows.Text(1); cookie.value = rows.Text(2); cookie.path = rows.Text(3);
    cookie.secure = rows.Int(4) != 0; cookie.httpOnly = rows.Int(5) != 0;
    const auto expiry = rows.Int(6), sessionFlag = rows.Int(8), sameSite = rows.Int(9);
    cookie.persistent = firefox ? !sessionFlag : sessionFlag != 0;
    const auto scheme = rows.Int(15), hasExpires = rows.Int(16);
    cookie.sourceScheme = static_cast<int>(scheme);
    if ((!firefox && hasExpires != -1 && hasExpires != sessionFlag) || scheme < 0 || scheme > 2 ||
        !RepresentableHost(cookie.domain) || cookie.path.empty() || cookie.path[0] != '/' ||
        cookie.path.find_first_of("\r\n\0", 0, 3) != std::string::npos || sameSite < -1 || sameSite > 2 ||
        sessionFlag < 0 || sessionFlag > 1) { ++result.counts.invalidCookies; Wipe(cookie.value); continue; }
    cookie.sameSite = static_cast<int>(sameSite);
    if (cookie.persistent) {
      if (expiry <= 0 || (firefox && expiry > (LLONG_MAX - kEpochMicros) / 1000000)) {
        ++result.counts.invalidCookies; Wipe(cookie.value); continue;
      }
      cookie.expires = firefox ? expiry * 1000000 + kEpochMicros : expiry;
      if (cookie.expires <= NowMicros()) { ++result.counts.expiredCookies; Wipe(cookie.value); continue; }
    }
    if (!firefox) {
      if (DB().type(rows.ptr, 7) != SQLITE_BLOB) throw DbError("invalid_encrypted_cookie_column");
      const int size = DB().bytes(rows.ptr, 7);
      if (size > 0) {
        const auto status = secrets.Read(DB().blob(rows.ptr, 7), size, &cookie.value);
        if (status != SecretResult::Ok) {
          if (status == SecretResult::UnsupportedV20) ++result.counts.unsupportedCookies;
          else ++result.counts.decryptErrorsCookies;
          Wipe(cookie.value); continue;
        }
        // DB v24 framing applies to encrypted cookies, never plaintext or passwords.
        if (version >= 24 && !CookieHostDigest(cookie.domain, &cookie.value)) {
          ++result.counts.decryptErrorsCookies; ++result.counts.hostDigestErrors;
          Wipe(cookie.value); continue;
        }
      }
    }
    // Empty values (including an authenticated digest-only v24 payload) are valid.
    cookies.push_back(std::move(cookie));
  }
  if (secrets.appTried && !secrets.appReady)
    result.issues.push_back({profile.id, "cookies", "v20_key_unavailable:" + secrets.appBoundError});
  // Only publish rows after reaching SQLITE_DONE, never on a mid-query DB failure.
  result.cookies.insert(result.cookies.end(), std::make_move_iterator(cookies.begin()), std::make_move_iterator(cookies.end()));
}
void CollectBookmarks(CefRefPtr<CefValue> value, std::vector<Bookmark>& bookmarks, const RootedImportHandle& run) {
  if (!value || run->cancelled.load()) return;
  if (value->GetType() == VTYPE_DICTIONARY) {
    auto dictionary = value->GetDictionary();
    if (dictionary->GetString("type") == "url") bookmarks.push_back({dictionary->GetString("url"), dictionary->GetString("name")});
    CefDictionaryValue::KeyList keys; dictionary->GetKeys(keys);
    for (const auto& key : keys) CollectBookmarks(dictionary->GetValue(key), bookmarks, run);
  } else if (value->GetType() == VTYPE_LIST) {
    auto list = value->GetList();
    for (size_t i = 0; i < list->GetSize(); ++i) CollectBookmarks(list->GetValue(i), bookmarks, run);
  }
}
void ReadBookmarks(const Profile& profile, const RootedImportHandle& run, Prepared& result) {
  if (profile.kind == "firefox") {
    Snapshot snapshot(profile.path / L"places.sqlite");
    Statement rows(snapshot.copy.ptr, "SELECT p.url,COALESCE(b.title,'') FROM moz_bookmarks b JOIN moz_places p ON p.id=b.fk WHERE b.type=1");
    std::vector<Bookmark> bookmarks;
    while (!run->cancelled.load() && rows.Next()) bookmarks.push_back({rows.Text(0), rows.Text(1)});
    result.bookmarks.insert(result.bookmarks.end(), bookmarks.begin(), bookmarks.end());
  } else {
    auto value = ReadJson(profile.path / L"Bookmarks");
    if (!value || value->GetType() != VTYPE_DICTIONARY) {
      ++result.counts.readErrors; result.issues.push_back({profile.id, "bookmarks", "bookmarks_read_failed"}); return;
    }
    CollectBookmarks(value, result.bookmarks, run);
  }
}
void ReadHistory(const Profile& profile, const RootedImportHandle& run, Prepared& result) {
  const bool firefox = profile.kind == "firefox";
  Snapshot snapshot(profile.path / (firefox ? L"places.sqlite" : L"History"));
  Statement rows(snapshot.copy.ptr, firefox ?
    "SELECT p.url,COALESCE(p.title,''),COALESCE(p.visit_count,1),COALESCE(MAX(v.visit_date),0) FROM moz_places p JOIN moz_historyvisits v ON v.place_id=p.id GROUP BY p.id" :
    "SELECT url,COALESCE(title,''),MAX(visit_count,1),last_visit_time FROM urls WHERE url LIKE 'http%'");
  std::vector<Visit> visits;
  while (!run->cancelled.load() && rows.Next()) {
    const auto raw = rows.Int(3), count = rows.Int(2);
    visits.push_back({rows.Text(0), rows.Text(1), static_cast<int>((std::min)(static_cast<long long>(INT_MAX), (std::max)(1LL, count))), raw / 1000000 - (firefox ? 0 : 11644473600LL)});
  }
  result.history.insert(result.history.end(), visits.begin(), visits.end());
}
void ReadPasswords(const Profile& profile, const RootedImportHandle& run, Prepared& result) {
  if (profile.kind != "chromium") {
    ++result.counts.unsupportedSources; result.issues.push_back({profile.id, "passwords", "firefox_nss_unsupported"}); return;
  }
  Snapshot snapshot(profile.path / L"Login Data");
  const auto columns = Columns(snapshot.copy.ptr, "logins");
  Require(columns, {"origin_url", "username_value", "password_value"});
  Statement rows(snapshot.copy.ptr, "SELECT origin_url,username_value,password_value," +
      Column(columns, "blacklisted_by_user", "0") + " FROM logins");
  SecretReader secrets(profile);
  Prepared staged; PasswordBatch batch; batch.json = "{\"passwords\":[";
  struct ClearBatch { PasswordBatch& batch; ~ClearBatch() { Wipe(batch.json); } } clear{batch};
  const auto flush = [&]() {
    if (!batch.count) return;
    batch.json += "]}"; staged.passwords.push_back(std::move(batch));
    batch = PasswordBatch{}; batch.json = "{\"passwords\":[";
  };
  while (!run->cancelled.load() && rows.Next()) {
    // Chromium also stores 'never save here' and federated/no-password rows.
    // They must not appear as empty credentials in the ROOTED vault.
    if (rows.Int(3)) continue;
    if (DB().type(rows.ptr, 2) != SQLITE_BLOB) {++result.counts.rejectedPasswords;continue;}
    std::string password;
    struct ClearSecret { std::string& value; ~ClearSecret() { Wipe(value); } } clear_secret{password};
    const auto status = secrets.Read(DB().blob(rows.ptr, 2), DB().bytes(rows.ptr, 2), &password);
    if (status != SecretResult::Ok) {
      if (status == SecretResult::UnsupportedV20) ++result.counts.unsupportedPasswords;
      else ++result.counts.decryptErrorsPasswords;
      Wipe(password); continue;
    }
    const std::string url = rows.Text(0), username = rows.Text(1);
    CefURLParts parts;
    if (password.empty() || password.size()>16384 || username.size()>4096 || url.size()>16384 ||
        password.find('\0')!=std::string::npos || !rooted::CsvUtf8Valid(password) ||
        !rooted::CsvUtf8Valid(username) || !rooted::CsvUtf8Valid(url) ||
        !CefParseURL(url,parts) || (CefString(&parts.scheme)!="https" && CefString(&parts.scheme)!="http") ||
        CefString(&parts.host).empty() || !CefString(&parts.username).empty() || !CefString(&parts.password).empty()) {
      ++result.counts.rejectedPasswords; continue;
    }
    auto dictionary = CefDictionaryValue::Create();
    dictionary->SetString("url", url); dictionary->SetString("username", username); dictionary->SetString("password", password);
    if (batch.count++) batch.json += ",";
    auto serialized = Json(dictionary); batch.json += serialized;
    dictionary->SetString("password", ""); Wipe(serialized); Wipe(password);
    if (batch.count >= 128) flush();
  }
  if (secrets.appTried && !secrets.appReady)
    result.issues.push_back({profile.id, "passwords", "v20_key_unavailable:" + secrets.appBoundError});
  flush();
  result.passwords.insert(result.passwords.end(), std::make_move_iterator(staged.passwords.begin()), std::make_move_iterator(staged.passwords.end()));
}
std::shared_ptr<Prepared> Prepare(const std::vector<Profile>& selected, const std::set<std::string>& types, const RootedImportHandle& run) {
  auto result = std::make_shared<Prepared>();
  for (const auto& profile : selected) {
    for (const auto& type : types) {
      if (run->cancelled.load()) return result;
      try {
        if (SourceMissing(profile, type)) continue;
        if (type == "bookmarks") ReadBookmarks(profile, run, *result);
        else if (type == "history") ReadHistory(profile, run, *result);
        else if (type == "cookies") ReadCookies(profile, run, *result);
        else if (type == "passwords") ReadPasswords(profile, run, *result);
      } catch (const DbError& error) {
        ++result->counts.dbErrors; result->issues.push_back({profile.id, type, error.what()});
      } catch (...) {
        ++result->counts.readErrors; result->issues.push_back({profile.id, type, "source_read_failed"});
      }
    }
  }
  return result;
}
bool HasPartial(const RootedImportHandle& run) {
  const auto& c = run->counts;
  return (run->completed ? run->cancelledAtCompletion : run->cancelled.load()) || !run->issues.empty() || c.dbErrors || c.readErrors ||
    c.unsupportedCookies || c.unsupportedPasswords || c.decryptErrorsCookies || c.decryptErrorsPasswords ||
    c.skippedIsolationCookies || c.invalidCookies || c.expiredCookies || c.rejectedCookies ||
    c.passwordStoreErrors || c.rejectedPasswords || c.unsupportedSources || run->flushFailed;
}
CefRefPtr<CefDictionaryValue> Report(const RootedImportHandle& run) {
  auto report = run->scan ? run->scan->Copy(false) : CefDictionaryValue::Create();
  const auto& c = run->counts;
#define COUNT(name) report->SetInt(#name, c.name)
  COUNT(bookmarks); COUNT(history); COUNT(cookies); COUNT(passwords);
  COUNT(dbErrors); COUNT(readErrors); COUNT(unsupportedCookies); COUNT(unsupportedPasswords);
  COUNT(decryptErrorsCookies); COUNT(decryptErrorsPasswords); COUNT(hostDigestErrors);
  COUNT(skippedIsolationCookies); COUNT(invalidCookies); COUNT(expiredCookies); COUNT(rejectedCookies);
  COUNT(passwordStoreErrors); COUNT(rejectedPasswords); COUNT(unsupportedSources);
  COUNT(cookiesQueued); COUNT(cookiesPending);
#undef COUNT
  report->SetInt("blockedCookies", c.unsupportedCookies + c.decryptErrorsCookies + c.skippedIsolationCookies + c.invalidCookies);
  report->SetInt("blockedPasswords", c.unsupportedPasswords + c.decryptErrorsPasswords);
  report->SetBool("completed", run->completed);
  report->SetBool("cancelled", run->completed ? run->cancelledAtCompletion : run->cancelled.load());
  report->SetBool("partial", HasPartial(run));
  report->SetBool("ok", run->completed && !HasPartial(run));
  report->SetString("phase", run->phase);
  report->SetBool("flushStarted", run->flushStarted);
  report->SetBool("cookiesFlushed", run->cookiesFlushed);
  report->SetBool("flushFailed", run->flushFailed);
  report->SetString("passwordCountMeaning", "accepted records, including exact duplicates already stored");
  auto errors = CefListValue::Create();
  for (size_t i = 0; i < run->issues.size(); ++i) {
    auto issue = CefDictionaryValue::Create();
    issue->SetString("profile", run->issues[i].profile); issue->SetString("type", run->issues[i].type); issue->SetString("code", run->issues[i].code);
    errors->SetDictionary(i, issue);
  }
  report->SetList("errors", errors);
  return report;
}
void Finish(const RootedImportHandle& run) {
  if (run->completed) return;
  run->cancelledAtCompletion = run->cancelled.load();
  run->completed = true; run->phase = "completed";
  run->prepared.reset(); run->manager = nullptr;
  auto completion = std::move(run->completion);
  if (completion) completion(Json(Report(run)));
}
void ApplyNext(const RootedImportHandle& run);
void CookieCompleted(const RootedImportHandle& run, bool success) {
  if (run->completed) return;
  run->counts.cookiesPending = 0;
  if (success) ++run->counts.cookies;
  else ++run->counts.rejectedCookies;
  ApplyNext(run);
}
class CookieCallback final : public CefSetCookieCallback {
 public:
  explicit CookieCallback(RootedImportHandle run) : run_(std::move(run)) {}
  void OnComplete(bool success) override {
    if (called_.exchange(true)) return;
    // SetCookie completion may arrive on IO; counters and storage stay on UI.
    CefPostTask(TID_UI, base::BindOnce(&CookieCompleted, run_, success));
  }
 private:
  RootedImportHandle run_;
  std::atomic<bool> called_{false};
  IMPLEMENT_REFCOUNTING(CookieCallback);
};
void FlushCompleted(const RootedImportHandle& run) {
  if (run->completed) return;
  run->cookiesFlushed = true; Finish(run);
}
class FlushCallback final : public CefCompletionCallback {
 public:
  explicit FlushCallback(RootedImportHandle run) : run_(std::move(run)) {}
  void OnComplete() override {
    if (!called_.exchange(true)) CefPostTask(TID_UI, base::BindOnce(&FlushCompleted, run_));
  }
 private:
  RootedImportHandle run_;
  std::atomic<bool> called_{false};
  IMPLEMENT_REFCOUNTING(FlushCallback);
};
void FlushAndFinish(const RootedImportHandle& run) {
  if (run->completed || run->flushStarted || run->counts.cookiesPending) return;
  if (!run->counts.cookiesQueued) { Finish(run); return; }
  run->flushStarted = true; run->phase = "flushing";
  if (!run->manager || !run->manager->FlushStore(new FlushCallback(run))) {
    run->flushFailed = true; run->issues.push_back({"", "cookies", "cookie_flush_not_scheduled"}); Finish(run);
  }
  // FlushStore's boolean only means scheduled. Finish is in FlushCompleted.
}
void ApplyNext(const RootedImportHandle& run) {
  if (run->completed || run->counts.cookiesPending || run->flushStarted) return;
  if (run->cancelled.load()) { FlushAndFinish(run); return; }
  auto& data = *run->prepared;
  run->phase = "applying";
  // Storage's existing contract is UI-only. Bound work per turn; all source
  // reads, SQLite snapshots, JSON parsing and decryption happened on the worker.
  for (int budget = 0; budget < 16; ++budget) {
    if (run->cancelled.load()) { FlushAndFinish(run); return; }
    if (run->bookmarkIndex < data.bookmarks.size()) {
      const auto& bookmark = data.bookmarks[run->bookmarkIndex++];
      if (RootedStorage::AddImportedBookmark(bookmark.url, bookmark.title)) ++run->counts.bookmarks;
    } else if (run->historyIndex < data.history.size()) {
      const auto& visit = data.history[run->historyIndex++];
      if (RootedStorage::MergeImportedVisit(visit.url, visit.title, visit.count, visit.epoch)) ++run->counts.history;
    } else if (run->passwordIndex < data.passwords.size()) {
      auto& batch = data.passwords[run->passwordIndex++];
      if (RootedStorage::StoreImportedPasswords(batch.json)) run->counts.passwords += batch.count;
      else { ++run->counts.passwordStoreErrors; run->counts.rejectedPasswords += batch.count; }
      Wipe(batch.json);
      break;
    } else if (run->cookieIndex < data.cookies.size()) {
      if (!run->manager) run->manager = CefCookieManager::GetGlobalManager(nullptr);
      if (!run->manager) {
        run->counts.rejectedCookies += static_cast<int>(data.cookies.size() - run->cookieIndex);
        run->cookieIndex = data.cookies.size();
        run->issues.push_back({"", "cookies", "cookie_manager_unavailable"});
        FlushAndFinish(run); return;
      }
      auto& source = data.cookies[run->cookieIndex++];
      CefCookie cookie;
      CefString(&cookie.name) = source.name; CefString(&cookie.value) = source.value;
      const bool domainCookie = source.domain[0] == '.';
      // Empty domain is essential: CEF otherwise promotes host-only scope.
      CefString(&cookie.domain) = domainCookie ? source.domain : "";
      CefString(&cookie.path) = source.path;
      cookie.secure = source.secure; cookie.httponly = source.httpOnly;
      cookie.has_expires = source.persistent; cookie.expires.val = source.expires;
      switch (source.sameSite) {
        case -1: cookie.same_site = CEF_COOKIE_SAME_SITE_UNSPECIFIED; break;
        case 0: cookie.same_site = CEF_COOKIE_SAME_SITE_NO_RESTRICTION; break;
        case 1: cookie.same_site = CEF_COOKIE_SAME_SITE_LAX_MODE; break;
        case 2: cookie.same_site = CEF_COOKIE_SAME_SITE_STRICT_MODE; break;
      }
      const auto host = domainCookie ? source.domain.substr(1) : source.domain;
      // Use '/' for the source URL; the exact stored path is carried by cookie.path.
      const auto url = std::string(source.secure || source.sourceScheme == 2 ? "https://" : "http://") + host + "/";
      CefRefPtr<CookieCallback> callback = new CookieCallback(run);
      run->counts.cookiesPending = 1;
      if (run->manager->SetCookie(url, cookie, callback)) ++run->counts.cookiesQueued;
      else callback->OnComplete(false);
      Wipe(source.value);
      return;
    } else { FlushAndFinish(run); return; }
  }
  if (!CefPostTask(TID_UI, base::BindOnce(&ApplyNext, run))) {
    run->issues.push_back({"", "run", "ui_task_unavailable"}); FlushAndFinish(run);
  }
}
void PreparedOnUI(const RootedImportHandle& run, std::shared_ptr<Prepared> prepared) {
  run->counts = prepared->counts; run->issues = std::move(prepared->issues);
  run->prepared = std::move(prepared); ApplyNext(run);
}
void PrepareOnWorker(RootedImportHandle run, std::vector<Profile> selected, std::set<std::string> types) {
  std::shared_ptr<Prepared> prepared;
  try { prepared = Prepare(selected, types, run); }
  catch (...) {
    prepared = std::make_shared<Prepared>(); ++prepared->counts.readErrors;
    prepared->issues.push_back({"", "run", "import_read_failed"});
  }
  CefPostTask(TID_UI, base::BindOnce(&PreparedOnUI, run, std::move(prepared)));
}
long long Scalar(const std::filesystem::path& path, const char* sql) {
  Snapshot snapshot(path); Statement query(snapshot.copy.ptr, sql);
  if (!query.Next()) throw DbError("database_count_missing");
  const auto count = query.Int(0);
  if (count < 0 || query.Next()) throw DbError("database_count_invalid");
  return count;
}
void ScannedOnUI(const RootedImportHandle& run, std::vector<Profile> found,
                 CefRefPtr<CefDictionaryValue> report, Counts counts, std::vector<Issue> issues) {
  run->scan = report; run->counts = counts; run->issues = std::move(issues);
  if (!run->cancelled.load() && !counts.readErrors) {
    auto list = report->GetList("browsers");
    ++scan_generation;
    for (size_t i = 0; i < found.size(); ++i) {
      found[i].id = "scan" + std::to_string(scan_generation) + "-p" + std::to_string(i);
      list->GetDictionary(i)->SetString("id", found[i].id);
    }
    profiles = std::move(found);
  } else report->SetList("browsers", CefListValue::Create());
  Finish(run);
}
void ScanOnWorker(RootedImportHandle run) {
  std::vector<Profile> found; Counts counts; std::vector<Issue> issues;
  auto report = CefDictionaryValue::Create(); auto list = CefListValue::Create();
  try {
    if (!run->cancelled.load()) found = ScanProfiles();
    for (size_t i = 0; i < found.size() && !run->cancelled.load(); ++i) {
      const auto& profile = found[i]; auto item = CefDictionaryValue::Create();
      item->SetString("name", profile.name); item->SetString("kind", profile.kind);
      item->SetString("profile", CefString(profile.path.wstring())); item->SetBool("autofill", false);
      item->SetString("version", ProfileVersion(profile));
      item->SetString("icon", BrowserIcon(profile));
      for (const char* type : {"bookmarks", "history", "cookies", "passwords"}) {
        try {
          long long count = 0; const std::string kind(type);
          if (SourceMissing(profile, kind)) {
            item->SetInt(type, 0); item->SetString(kind + "Status", "source_missing"); continue;
          }
          if (kind == "bookmarks" && profile.kind == "chromium") {
            auto value = ReadJson(profile.path / L"Bookmarks");
            if (!value || value->GetType() != VTYPE_DICTIONARY) throw DbError("bookmarks_read_failed");
            std::vector<Bookmark> bookmarks; CollectBookmarks(value, bookmarks, run); count = bookmarks.size();
          } else if (kind == "bookmarks") count = Scalar(profile.path / L"places.sqlite", "SELECT COUNT(*) FROM moz_bookmarks WHERE type=1");
          else if (kind == "history") count = Scalar(profile.path / (profile.kind == "firefox" ? L"places.sqlite" : L"History"), profile.kind == "firefox" ? "SELECT COUNT(*) FROM moz_historyvisits" : "SELECT COUNT(*) FROM visits");
          else if (kind == "cookies") count = Scalar(CookiePath(profile), profile.kind == "firefox" ? "SELECT COUNT(*) FROM moz_cookies" : "SELECT COUNT(*) FROM cookies");
          else if (profile.kind == "firefox") { item->SetNull(type); item->SetString("passwordsError", "firefox_nss_unsupported"); continue; }
          else count = Scalar(profile.path / L"Login Data", "SELECT COUNT(*) FROM logins");
          item->SetDouble(type, static_cast<double>(count));
        } catch (const DbError& error) {
          item->SetNull(type); item->SetString(std::string(type) + "Error", error.what());
          ++counts.dbErrors; issues.push_back({std::to_string(i), type, error.what()});
        }
      }
      list->SetDictionary(i, item);
    }
  } catch (...) { ++counts.readErrors; issues.push_back({"", "scan", "profile_scan_failed"}); }
  report->SetList("browsers", list); report->SetBool("sqlite", DB().Load());
  report->SetString("cookieNotice", "Счётчики показывают записи в профиле, а не гарантию их расшифровки. Прямой импорт App-Bound v20 не поддерживается, включая Chrome 144. Для таких cookies используйте разрешённый перенос через расширение исходного браузера, для паролей — его штатный CSV-экспорт. При блокировке базы/WAL закройте исходный браузер и обновите список. Файлы профиля не изменяются.");
  CefPostTask(TID_UI, base::BindOnce(&ScannedOnUI, run, std::move(found), report, counts, std::move(issues)));
}
RootedImportHandle NewRun(RootedImportCompletion completion) {
  if (!CefCurrentlyOn(TID_UI) || !completion) return {};
  auto run = std::make_shared<RootedImportOperation>(); run->completion = std::move(completion); return run;
}
void DeferredFinish(const RootedImportHandle& run) { CefPostTask(TID_UI, base::BindOnce(&Finish, run)); }
// COM ownership must survive errors and nested modal loops without leaks.
template<class T> struct ComOwner {
  T* ptr = nullptr;
  ~ComOwner() { if (ptr) ptr->Release(); }
};
struct DialogPath {
  PWSTR ptr = nullptr;
  ~DialogPath() { if (ptr) CoTaskMemFree(ptr); }
};
void HtmlOnWorker(RootedImportHandle run, std::filesystem::path path) {
  auto prepared = std::make_shared<Prepared>();
  try {
    if (!run->cancelled.load()) {
      std::ifstream file(path, std::ios::binary);
      if (!file) throw DbError("bookmarks_read_failed");
      auto parsed = rooted::ReadBookmarkHtml(file, [&]() { return run->cancelled.load(); });
      if (!parsed.error.empty() && parsed.error != "cancelled") throw DbError(parsed.error);
      for (auto& bookmark : parsed.bookmarks) {
        if (run->cancelled.load()) break;
        CefURLParts parts;
        if (!CefParseURL(bookmark.url, parts) || CefString(&parts.host).empty() ||
            !CefString(&parts.username).empty() || !CefString(&parts.password).empty()) {
          ++parsed.skipped; continue;
        }
        prepared->bookmarks.push_back({std::move(bookmark.url), std::move(bookmark.title)});
      }
      if (parsed.skipped) prepared->issues.push_back({"", "bookmarks", "html_bookmarks_skipped:" + std::to_string(parsed.skipped)});
    }
  } catch (const DbError& error) {
    ++prepared->counts.readErrors; prepared->issues.push_back({"", "bookmarks", error.what()});
  } catch (...) {
    ++prepared->counts.readErrors; prepared->issues.push_back({"", "bookmarks", "bookmarks_read_failed"});
  }
  CefPostTask(TID_UI, base::BindOnce(&PreparedOnUI, run, std::move(prepared)));
}
}

RootedImportHandle RootedImportScanJson(RootedImportCompletion completion) {
  auto run = NewRun(std::move(completion)); if (!run) return {};
  if (!CefPostTask(TID_FILE_USER_BLOCKING, base::BindOnce(&ScanOnWorker, run))) {
    run->issues.push_back({"", "scan", "worker_unavailable"}); DeferredFinish(run);
  }
  return run;
}
RootedImportHandle RootedImportRun(CefRefPtr<CefDictionaryValue> request, RootedImportCompletion completion) {
  auto run = NewRun(std::move(completion)); if (!run) return {};
  if (auto active = active_import.lock(); active && !active->completed) {
    run->issues.push_back({"", "run", "import_already_running"}); DeferredFinish(run); return run;
  }
  // Immutable C++ snapshots: no mutable renderer dictionary or global profile
  // reference crosses the asynchronous boundary, and stale scan IDs fail closed.
  auto ids = request ? request->GetList("profiles") : nullptr;
  auto requestedTypes = request ? request->GetList("types") : nullptr;
  std::vector<Profile> selected; std::set<std::string> selectedIds, types;
  if (ids && requestedTypes) {
    for (size_t i = 0; i < ids->GetSize(); ++i) {
      if (ids->GetType(i) != VTYPE_STRING) {
        run->issues.push_back({"", "run", "unknown_or_stale_profile"}); continue;
      }
      const std::string id = ids->GetString(i);
      const auto found = std::find_if(profiles.begin(), profiles.end(), [&](const Profile& profile) { return profile.id == id; });
      if (found == profiles.end()) run->issues.push_back({id, "run", "unknown_or_stale_profile"});
      else if (selectedIds.insert(id).second) selected.push_back(*found);
    }
    for (size_t i = 0; i < requestedTypes->GetSize(); ++i) {
      if (requestedTypes->GetType(i) != VTYPE_STRING) {
        run->issues.push_back({"", "run", "unsupported_selection"}); continue;
      }
      const std::string type = requestedTypes->GetString(i);
      if (type != "bookmarks" && type != "history" && type != "cookies" && type != "passwords")
        run->issues.push_back({"", "run", "unsupported_selection"});
      else types.insert(type);
    }
  }
  if (selected.empty() || types.empty()) run->issues.push_back({"", "run", "empty_selection_scan_first"});
  if (!run->issues.empty()) { DeferredFinish(run); return run; }
  active_import = run;
  if (!CefPostTask(TID_FILE_USER_BLOCKING, base::BindOnce(&PrepareOnWorker, run, std::move(selected), std::move(types)))) {
    run->issues.push_back({"", "run", "worker_unavailable"}); DeferredFinish(run);
  }
  return run;
}
void RootedImportCancel(const RootedImportHandle& run) { if (run) run->cancelled.store(true); }
std::string RootedImportReport(const RootedImportHandle& run) {
  if (!CefCurrentlyOn(TID_UI) || !run) return "{\"error\":\"invalid_import_handle_or_thread\"}";
  return Json(Report(run));
}
RootedImportHandle RootedImportBookmarksHtml(HWND owner, RootedImportCompletion completion,
    std::function<bool()> still_current) {
  auto run = NewRun(std::move(completion)); if (!run) return {};
  if (auto active = active_import.lock(); active && !active->completed) {
    run->issues.push_back({"", "run", "import_already_running"}); DeferredFinish(run); return run;
  }
  active_import = run;
  run->phase = "selecting";
  ComOwner<IFileOpenDialog> dialog;
  ComOwner<IShellItem> item;
  DialogPath path;
  const auto current = [&]() { return still_current && IsWindow(owner) && still_current(); };
  if (!current()) { run->cancelled.store(true); DeferredFinish(run); return run; }
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog.ptr)))) {
    run->issues.push_back({"", "bookmarks", "file_dialog_unavailable"}); DeferredFinish(run); return run;
  }
  COMDLG_FILTERSPEC filters[] = {{L"HTML bookmarks", L"*.html;*.htm"}, {L"All files", L"*.*"}};
  dialog.ptr->SetFileTypes(2, filters); dialog.ptr->SetTitle(L"Import bookmarks from HTML");
  DWORD options = 0;
  if (SUCCEEDED(dialog.ptr->GetOptions(&options)))
    dialog.ptr->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
  const HRESULT shown = dialog.ptr->Show(owner);
  // Show pumps messages: the query, renderer, tab and shell can die or move.
  // Never read a file or change storage on behalf of that obsolete document.
  if (FAILED(shown) || !current()) {
    run->cancelled.store(true); DeferredFinish(run); return run;
  }
  if (FAILED(dialog.ptr->GetResult(&item.ptr)) ||
      FAILED(item.ptr->GetDisplayName(SIGDN_FILESYSPATH, &path.ptr)) || !path.ptr) {
    run->issues.push_back({"", "bookmarks", "bookmarks_path_unavailable"}); DeferredFinish(run); return run;
  }
  if (!current()) { run->cancelled.store(true); DeferredFinish(run); return run; }
  run->phase = "reading";
  if (!CefPostTask(TID_FILE_USER_BLOCKING, base::BindOnce(&HtmlOnWorker, run, std::filesystem::path(path.ptr)))) {
    run->issues.push_back({"", "bookmarks", "worker_unavailable"}); DeferredFinish(run);
  }
  return run;
}

#include "import_transfer.inc"

std::string RootedFileIconDataUri(const std::wstring& path) {
  static std::mutex cache_mutex; static std::map<std::wstring, std::string> cache;
  std::wstring ext;
  const auto dot = path.find_last_of(L'.'), slash = path.find_last_of(L"\\/");
  if (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash) && path.size() - dot <= 16) ext = path.substr(dot);
  for (auto& c : ext) c = static_cast<wchar_t>(::towlower(c));
  const bool own = (ext == L".exe" || ext == L".ico" || ext == L".lnk") && ::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
  const std::wstring key = own ? path : (ext.empty() ? L"." : ext);
  { std::lock_guard<std::mutex> lock(cache_mutex); auto it = cache.find(key); if (it != cache.end()) return it->second; }
  const HRESULT coinited = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  SHFILEINFOW info{};
  const std::wstring query = own ? path : L"file" + ext;
  UINT flags = SHGFI_ICON | SHGFI_LARGEICON | (own ? 0 : SHGFI_USEFILEATTRIBUTES);
  std::string uri;
  if (::SHGetFileInfoW(query.c_str(), FILE_ATTRIBUTE_NORMAL, &info, sizeof(info), flags) && info.hIcon) {
    uri = IconPngDataUri(info.hIcon);
    ::DestroyIcon(info.hIcon);
  }
  if (SUCCEEDED(coinited)) ::CoUninitialize();
  std::lock_guard<std::mutex> lock(cache_mutex);
  if (cache.size() > 256) cache.clear();
  cache[key] = uri; return uri;
}
