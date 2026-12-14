// Installer integration, stage 1 of docs/INSTALLER-PLAN.md (see the header).
#include "installer_integration.h"
#include "version.h"

#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <propkey.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

namespace {

constexpr wchar_t kSetupKey[] = L"Software\\Rooted\\Setup";
// Registered names under StartMenuInternet / RegisteredApplications; must
// match installer/rooted.iss.
constexpr wchar_t kRegisteredApps[] = L"Software\\RegisteredApplications";

std::string Utf8(const std::wstring& w) {
  if (w.empty()) return "";
  const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string out(n > 0 ? n : 0, '\0');
  if (n > 0) ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
  return out;
}

std::string JsonString(const std::string& s) {
  std::string out = "\"";
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') { out.push_back('\\'); out.push_back(static_cast<char>(c)); }
    else if (c < 0x20) { char buf[8]; ::sprintf_s(buf, "\\u%04x", c); out += buf; }
    else out.push_back(static_cast<char>(c));
  }
  return out + "\"";
}

std::wstring ExePath() {
  std::wstring buf(32768, L'\0');
  const DWORD n = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
  buf.resize(n);
  return buf;
}

std::wstring KnownFolderPath(REFKNOWNFOLDERID id) {
  PWSTR raw = nullptr;
  std::wstring out;
  if (SUCCEEDED(::SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw)) && raw) out = raw;
  if (raw) ::CoTaskMemFree(raw);
  return out;
}

bool ReadString(HKEY root, const wchar_t* key, const wchar_t* name, std::wstring* out) {
  wchar_t buf[1024] = {};
  DWORD size = sizeof(buf) - sizeof(wchar_t), type = 0;
  if (::RegGetValueW(root, key, name, RRF_RT_REG_SZ, &type, buf, &size) != ERROR_SUCCESS) return false;
  *out = buf;
  return true;
}

bool ReadDword(HKEY root, const wchar_t* key, const wchar_t* name, DWORD* out) {
  DWORD size = sizeof(DWORD);
  return ::RegGetValueW(root, key, name, RRF_RT_REG_DWORD, nullptr, out, &size) == ERROR_SUCCESS;
}

std::mutex g_handoff_m;
RootedSetupHandoff g_handoff;

}  // namespace

std::wstring RootedNormalizeLaunchArgument(const std::wstring& raw) {
  std::wstring arg = raw;
  while (!arg.empty() && std::iswspace(arg.front())) arg.erase(arg.begin());
  while (!arg.empty() && std::iswspace(arg.back())) arg.pop_back();
  if (arg.size() >= 2 && arg.front() == L'"' && arg.back() == L'"') arg = arg.substr(1, arg.size() - 2);
  if (arg.empty()) return arg;
  // URLs (scheme:...) stay as they are; a drive path "C:\x" also contains ':'
  // so only paths that really exist on disk are converted.
  const bool drive = arg.size() >= 3 && std::iswalpha(arg[0]) && arg[1] == L':' && (arg[2] == L'\\' || arg[2] == L'/');
  const bool unc = arg.rfind(L"\\\\", 0) == 0;
  const bool relative = arg.find(L':') == std::wstring::npos && arg.find(L"//") == std::wstring::npos;
  if (!drive && !unc && !relative) return arg;
  std::error_code ec;
  std::filesystem::path path = std::filesystem::absolute(std::filesystem::path(arg), ec);
  if (ec || !std::filesystem::is_regular_file(path, ec)) return arg;
  wchar_t url[2084] = {};  // INTERNET_MAX_URL_LENGTH
  DWORD len = 2084;
  if (SUCCEEDED(::UrlCreateFromPathW(path.c_str(), url, &len, 0)) && url[0]) return url;
  return arg;
}

void RootedWriteProfileMarker(const std::wstring& data_dir) {
  if (data_dir.empty()) return;
  const std::filesystem::path marker = std::filesystem::path(data_dir) / L".rooted-profile";
  const std::string body = std::string("{\"product\":\"ROOTED\",\"schema\":") + std::to_string(ROOTED_PROFILE_SCHEMA) +
                           ",\"lastVersion\":" + JsonString(ROOTED_VERSION_STRING) + "}\n";
  {
    std::ifstream in(marker, std::ios::binary);
    std::string current((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (current == body) return;
  }
  const std::filesystem::path tmp = marker.wstring() + L".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) return;
    out << body;
    if (!out) return;
  }
  ::MoveFileExW(tmp.c_str(), marker.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

static RootedSetupHandoff ReadSetupHandoff(bool consume) {
  RootedSetupHandoff h;
  HKEY key = nullptr;
  if (::RegOpenKeyExW(HKEY_CURRENT_USER, kSetupKey, 0, consume ? KEY_READ | KEY_SET_VALUE : KEY_READ, &key) != ERROR_SUCCESS) return h;
  DWORD pending = 0;
  if (ReadDword(key, nullptr, L"Pending", &pending) && pending) {
    h.present = true;
    DWORD v = 0;
    if (ReadDword(key, nullptr, L"ProfileReused", &v)) h.profile_reused = v != 0;
    v = 0;
    if (ReadDword(key, nullptr, L"TransferExtension", &v)) h.transfer_extension = v != 0;
    std::wstring from;
    if (ReadString(key, nullptr, L"ImportFrom", &from)) {
      std::transform(from.begin(), from.end(), from.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
      // Only a short browser id (chrome, edge, brave, firefox, …).
      if (from.size() <= 32 && std::all_of(from.begin(), from.end(), [](wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'-'; }))
        h.import_from = from;
    }
    // A reused profile already has the user's data: never offer an import.
    if (h.profile_reused) { h.import_from.clear(); h.transfer_extension = false; }
  }
  if (!consume) { ::RegCloseKey(key); return h; }
  // Consumed once, whatever it contained.
  for (const wchar_t* name : {L"Pending", L"ProfileReused", L"TransferExtension", L"ImportFrom"}) ::RegDeleteValueW(key, name);
  ::RegCloseKey(key);
  std::lock_guard<std::mutex> lock(g_handoff_m);
  g_handoff = h;
  return h;
}

RootedSetupHandoff RootedPeekSetupHandoff() { return ReadSetupHandoff(false); }
RootedSetupHandoff RootedConsumeSetupHandoff() { return ReadSetupHandoff(true); }

std::string RootedSetupHandoffJson() {
  std::lock_guard<std::mutex> lock(g_handoff_m);
  const RootedSetupHandoff& h = g_handoff;
  std::wstring ext_dir = ExePath();
  const size_t slash = ext_dir.find_last_of(L"\\/");
  ext_dir = slash == std::wstring::npos ? L"" : ext_dir.substr(0, slash) + L"\\transfer-extension";
  return std::string("{\"present\":") + (h.present ? "true" : "false") +
         ",\"profileReused\":" + (h.profile_reused ? "true" : "false") +
         ",\"importFrom\":" + JsonString(Utf8(h.import_from)) +
         ",\"transferExtension\":" + (h.transfer_extension ? "true" : "false") +
         ",\"extensionDir\":" + JsonString(Utf8(ext_dir)) + "}";
}

void RootedSetupHandoffClear() {
  std::lock_guard<std::mutex> lock(g_handoff_m);
  g_handoff = RootedSetupHandoff{};
}

std::string RootedDefaultBrowserStateJson() {
  std::wstring registered;
  const bool installed = ReadString(HKEY_CURRENT_USER, kRegisteredApps, ROOTED_REGISTERED_APP_NAME, &registered) ||
                         ReadString(HKEY_LOCAL_MACHINE, kRegisteredApps, ROOTED_REGISTERED_APP_NAME, &registered);
  bool is_default = false;
  std::string current;
  IApplicationAssociationRegistration* reg = nullptr;
  if (SUCCEEDED(::CoCreateInstance(CLSID_ApplicationAssociationRegistration, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&reg)))) {
    PWSTR progid = nullptr;
    if (SUCCEEDED(reg->QueryCurrentDefault(L"https", AT_URLPROTOCOL, AL_EFFECTIVE, &progid)) && progid) {
      current = Utf8(progid);
      // ProgIDs registered by the installer: RootedHTML / RootedURL.
      is_default = _wcsnicmp(progid, L"Rooted", 6) == 0;
      ::CoTaskMemFree(progid);
    }
    reg->Release();
  }
  const char* state = is_default ? "default" : installed ? "registered" : "unregistered";
  return std::string("{\"state\":\"") + state + "\",\"current\":" + JsonString(current) +
         ",\"version\":" + JsonString(ROOTED_VERSION_STRING) + "}";
}

bool RootedOpenDefaultBrowserSettings() {
  // Windows 10/11 no longer let apps switch the default themselves; open the
  // ROOTED page of «Default apps» (falls back to the general page).
  const std::wstring uri = std::wstring(L"ms-settings:defaultapps?registeredAppUser=") + ROOTED_REGISTERED_APP_NAME;
  if (reinterpret_cast<INT_PTR>(::ShellExecuteW(nullptr, L"open", uri.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32) return true;
  return reinterpret_cast<INT_PTR>(::ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

void RootedUpdateShortcutIcons(const std::wstring& icon_path) {
  if (icon_path.empty()) return;
  static std::wstring last;
  if (last == icon_path) return;
  last = icon_path;
  const std::wstring exe = ExePath();
  std::vector<std::wstring> shortcuts;
  const std::wstring programs = KnownFolderPath(FOLDERID_Programs);
  if (!programs.empty()) shortcuts.push_back(programs + L"\\Rooted.lnk");
  const KNOWNFOLDERID* desktops[] = {&FOLDERID_Desktop, &FOLDERID_PublicDesktop};
  for (const KNOWNFOLDERID* folder : desktops) {
    const std::wstring dir = KnownFolderPath(*folder);
    std::error_code ec;
    if (dir.empty()) continue;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
      if (_wcsicmp(it->path().extension().c_str(), L".lnk") == 0) shortcuts.push_back(it->path().wstring());
  }
  for (const std::wstring& path : shortcuts) {
    if (::GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
    IShellLinkW* link = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) continue;
    IPersistFile* file = nullptr;
    bool changed = false;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && SUCCEEDED(file->Load(path.c_str(), STGM_READWRITE))) {
      wchar_t target[MAX_PATH] = {}, current[MAX_PATH] = {};
      int index = 0;
      link->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH);
      link->GetIconLocation(current, MAX_PATH, &index);
      // Only shortcuts to THIS exe (another ROOTED copy keeps its own icon).
      if (_wcsicmp(target, exe.c_str()) == 0 && _wcsicmp(current, icon_path.c_str()) != 0) {
        link->SetIconLocation(icon_path.c_str(), 0);
        changed = SUCCEEDED(file->Save(nullptr, TRUE));
      }
    }
    if (file) file->Release();
    link->Release();
    if (changed) ::SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, path.c_str(), nullptr);
  }
}

int RootedUninstallPrepareMain() {
  const HRESULT com = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  ICustomDestinationList* list = nullptr;
  if (SUCCEEDED(::CoCreateInstance(CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&list)))) {
    list->DeleteList(ROOTED_APP_USER_MODEL_ID);
    list->Release();
  }
  IApplicationDestinations* dest = nullptr;
  if (SUCCEEDED(::CoCreateInstance(CLSID_ApplicationDestinations, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dest)))) {
    dest->SetAppID(ROOTED_APP_USER_MODEL_ID);
    dest->RemoveAllDestinations();
    dest->Release();
  }
  // Pending first-run handoff of this install is meaningless after removal.
  ::RegDeleteTreeW(HKEY_CURRENT_USER, kSetupKey);
  ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSHNOWAIT, nullptr, nullptr);
  if (SUCCEEDED(com)) ::CoUninitialize();
  return 0;
}
