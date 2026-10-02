#include "jumplist.h"

#include <windows.h>
#include <objbase.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <knownfolders.h>
#include <cstdint>
#include <cstdio>
#include <cwchar>

#include <map>
#include <string>
#include <vector>

#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include "include/cef_parser.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/cef_values.h"
#include "storage.h"

#pragma comment(lib, "propsys.lib")

// Path of the current custom (theme/logo-mode) icon, written by
// RootedRefreshTaskbarIcon in rooted_main.cc. Empty until the first refresh.
extern std::wstring g_rootedTaskIconPath;

namespace {

std::deque<std::string> pending_closed;
int pending_serial = 0;

std::wstring ExePath() {
  std::wstring path(MAX_PATH, L'\0');
  for (;;) {
    const DWORD n = ::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (n == 0) return L"";
    if (n < path.size()) { path.resize(n); return path; }
    path.resize(path.size() * 2);
  }
}

// Only complete http(s)/rooted URLs become command-line arguments; quotes and
// control characters are rejected so an item can never inject extra switches.
bool SafeArgument(const std::string& url) {
  if (url.empty() || url.size() > 2048) return false;
  for (unsigned char c : url) if (c < 0x20 || c == '"') return false;
  return url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0 || url.rfind("rooted://", 0) == 0;
}

std::wstring Title(const std::string& url) {
  CefURLParts parts;
  if (CefParseURL(url, parts)) {
    std::wstring host = CefString(&parts.host).ToWString();
    if (host.rfind(L"www.", 0) == 0) host = host.substr(4);
    if (!host.empty()) return host;
  }
  return CefString(url).ToWString().substr(0, 80);
}

IShellLinkW* MakeLink(const std::wstring& exe, const std::wstring& args, const std::wstring& title, int icon = 0) {
  IShellLinkW* link = nullptr;
  if (FAILED(::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) return nullptr;
  link->SetPath(exe.c_str());
  link->SetArguments(args.c_str());
  // Same custom logo as the window and the pinned button, not the stock exe icon.
  if (!g_rootedTaskIconPath.empty() && ::GetFileAttributesW(g_rootedTaskIconPath.c_str()) != INVALID_FILE_ATTRIBUTES)
    link->SetIconLocation(g_rootedTaskIconPath.c_str(), 0);
  else
    link->SetIconLocation(exe.c_str(), icon);
  link->SetDescription(title.c_str());
  IPropertyStore* store = nullptr;
  if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&store)))) {
    PROPVARIANT value;
    if (SUCCEEDED(::InitPropVariantFromString(title.c_str(), &value))) {
      store->SetValue(PKEY_Title, value);
      store->Commit();
      ::PropVariantClear(&value);
    }
    store->Release();
  }
  return link;
}

// Round 8: explicit identity again, but stamped only onto shortcuts ROOTED
// created itself (pinned/user shortcuts with a different ID are left alone).
const wchar_t kRootedAppUserModelId[] = L"Rooted.Browser";


std::wstring KnownFolder(REFKNOWNFOLDERID id) {
  PWSTR raw = nullptr;
  std::wstring out;
  if (SUCCEEDED(::SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw)) && raw) out = raw;
  if (raw) ::CoTaskMemFree(raw);
  return out;
}

// Jump list icons must be .ico files on disk. A cached favicon (data: URL in
// history) becomes <LocalAppData>\Rooted\JumpListIcons\<hash>.ico; PNG frames
// are stored inside the ICO container as-is (supported since Vista).
std::wstring FaviconIcon(const std::string& url) {
  const std::string fav = RootedStorage::CachedFavicon(url);
  const size_t comma = fav.find(',');
  if (fav.rfind("data:image/", 0) != 0 || comma == std::string::npos || fav.find(";base64") > comma) return L"";
  const std::string mime = fav.substr(5, fav.find(';') - 5);
  const bool png = mime == "image/png", ico = mime == "image/x-icon" || mime == "image/vnd.microsoft.icon";
  if (!png && !ico) return L"";
  CefRefPtr<CefBinaryValue> bin = CefBase64Decode(fav.substr(comma + 1));
  if (!bin || bin->GetSize() < 24 || bin->GetSize() > 512 * 1024) return L"";
  std::string data(bin->GetSize(), '\0');
  bin->GetData(data.data(), data.size(), 0);
  if (png && data.compare(1, 3, "PNG") != 0) return L"";
  std::string file;
  if (png) {
    auto be32 = [&](size_t at) { return (unsigned(uint8_t(data[at])) << 24) | (unsigned(uint8_t(data[at + 1])) << 16) | (unsigned(uint8_t(data[at + 2])) << 8) | unsigned(uint8_t(data[at + 3])); };
    const unsigned w = be32(16), h = be32(20);
    const uint32_t size = static_cast<uint32_t>(data.size()), offset = 22;
    const unsigned char head[22] = {0, 0, 1, 0, 1, 0,
        static_cast<unsigned char>(w >= 256 ? 0 : w), static_cast<unsigned char>(h >= 256 ? 0 : h), 0, 0, 1, 0, 32, 0,
        static_cast<unsigned char>(size), static_cast<unsigned char>(size >> 8), static_cast<unsigned char>(size >> 16), static_cast<unsigned char>(size >> 24),
        static_cast<unsigned char>(offset), 0, 0, 0};
    file.assign(reinterpret_cast<const char*>(head), sizeof(head));
    file += data;
  } else {
    file = data;
  }
  const std::wstring base = KnownFolder(FOLDERID_LocalAppData);
  if (base.empty()) return L"";
  const std::wstring dir = base + L"\\Rooted\\JumpListIcons";
  ::SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
  uint64_t hash = 1469598103934665603ull;  // FNV-1a over the icon bytes
  for (unsigned char c : file) hash = (hash ^ c) * 1099511628211ull;
  wchar_t name[32];
  swprintf_s(name, L"%016llx.ico", static_cast<unsigned long long>(hash));
  const std::wstring path = dir + L"\\" + name;
  if (::GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
    HANDLE f = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return L"";
    DWORD written = 0;
    const BOOL ok = ::WriteFile(f, file.data(), static_cast<DWORD>(file.size()), &written, nullptr);
    ::CloseHandle(f);
    if (!ok || written != file.size()) { ::DeleteFileW(path.c_str()); return L""; }
  }
  return path;
}

std::wstring PageTitle(const std::string& url) {
  std::string title = RootedStorage::HistoryTitle(url);
  for (char& c : title) if (static_cast<unsigned char>(c) < 0x20) c = ' ';
  if (!title.empty()) {
    std::wstring w = CefString(title).ToWString();
    if (w.size() > 60) w = w.substr(0, 59) + L"…";
    return w;
  }
  return Title(url);
}

// Items the user removed with «Удалить из этого списка» must never come back:
// AppendCategory fails outright when a category contains one of them.
std::vector<std::wstring> LoadRemoved() {
  std::vector<std::wstring> out;
  const std::wstring all = CefString(RootedStorage::Setting("jumplistRemoved")).ToWString();
  size_t at = 0;
  while (at < all.size()) {
    const size_t next = all.find(L'\n', at);
    const std::wstring item = all.substr(at, next == std::wstring::npos ? std::wstring::npos : next - at);
    if (!item.empty()) out.push_back(item);
    if (next == std::wstring::npos) break;
    at = next + 1;
  }
  return out;
}

void SaveRemoved(std::vector<std::wstring> removed) {
  if (removed.size() > 64) removed.erase(removed.begin(), removed.end() - 64);
  std::wstring all;
  for (const auto& item : removed) { if (!all.empty()) all += L'\n'; all += item; }
  RootedStorage::SetSetting("jumplistRemoved", CefString(all).ToString());
}

// No installer in the repo: the Start menu shortcut is created/upgraded by
// the browser itself and carries the AppUserModelID, so the jump list and the
// pinned taskbar button belong to the same identity (Inno [Icons]
// AppUserModelID equivalent).
// True when `lnk` exists and points to `exe`.
bool ShortcutTargets(const std::wstring& lnk, const std::wstring& exe) {
  if (lnk.empty() || ::GetFileAttributesW(lnk.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
  IShellLinkW* link = nullptr;
  if (FAILED(::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) return false;
  bool same = false;
  IPersistFile* file = nullptr;
  if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && SUCCEEDED(file->Load(lnk.c_str(), STGM_READ))) {
    wchar_t target[MAX_PATH] = {};
    link->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH);
    same = _wcsicmp(target, exe.c_str()) == 0;
  }
  if (file) file->Release();
  link->Release();
  return same;
}

void EnsureStartMenuShortcut(const std::wstring& exe) {
  static bool done = false;
  if (done) return;
  done = true;
  // Installed «for all users»: the installer put Rooted.lnk into the common
  // Start menu; a second per-user one would show ROOTED twice (INSTALLER-PLAN §10.7).
  const std::wstring common = KnownFolder(FOLDERID_CommonPrograms);
  if (!common.empty() && ShortcutTargets(common + L"\\Rooted.lnk", exe)) return;
  const std::wstring programs = KnownFolder(FOLDERID_Programs);
  if (programs.empty()) return;
  const std::wstring lnk = programs + L"\\Rooted.lnk";
  IShellLinkW* link = nullptr;
  if (FAILED(::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) return;
  IPersistFile* file = nullptr;
  if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)))) {
    bool write = true;
    if (::GetFileAttributesW(lnk.c_str()) != INVALID_FILE_ATTRIBUTES && SUCCEEDED(file->Load(lnk.c_str(), STGM_READ))) {
      wchar_t target[MAX_PATH] = {};
      link->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH);
      // Someone else's shortcut (another copy of ROOTED) is left alone.
      write = _wcsicmp(target, exe.c_str()) == 0;
      if (write) {
        IPropertyStore* store = nullptr;
        if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&store)))) {
          PROPVARIANT current;
          ::PropVariantInit(&current);
          if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &current)) && current.vt == VT_LPWSTR && current.pwszVal && wcscmp(current.pwszVal, kRootedAppUserModelId) == 0) write = false;
          ::PropVariantClear(&current);
          store->Release();
        }
      }
    }
    if (write) {
      link->SetPath(exe.c_str());
      link->SetArguments(L"");
      // Custom logo (current dynamic theme icon) when ready; the exe icon is
      // the same rooted.ico and only a fallback. RootedUpdateShortcutIcons
      // keeps it in sync with the theme afterwards.
      const bool custom = !g_rootedTaskIconPath.empty() && ::GetFileAttributesW(g_rootedTaskIconPath.c_str()) != INVALID_FILE_ATTRIBUTES;
      link->SetIconLocation(custom ? g_rootedTaskIconPath.c_str() : exe.c_str(), 0);
      link->SetDescription(L"ROOTED — браузер");
      const size_t slash = exe.find_last_of(L"\\/");
      if (slash != std::wstring::npos) link->SetWorkingDirectory(exe.substr(0, slash).c_str());
      IPropertyStore* store = nullptr;
      if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&store)))) {
        PROPVARIANT value;
        if (SUCCEEDED(::InitPropVariantFromString(kRootedAppUserModelId, &value))) {
          store->SetValue(PKEY_AppUserModel_ID, value);
          store->Commit();
          ::PropVariantClear(&value);
        }
        store->Release();
      }
      file->Save(lnk.c_str(), TRUE);
    }
    file->Release();
  }
  link->Release();
}

void Build(const std::deque<std::string>& closed) {
  (void)closed;  // «Недавние» now come from history, which already holds closed tabs.
  const std::wstring exe = ExePath();
  if (exe.empty()) return;
  const HRESULT com = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  EnsureStartMenuShortcut(exe);
  ICustomDestinationList* list = nullptr;
  if (SUCCEEDED(::CoCreateInstance(CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&list)))) {
    list->SetAppID(kRootedAppUserModelId);
    UINT slots = 10;
    IObjectArray* removed = nullptr;
    if (SUCCEEDED(list->BeginList(&slots, IID_PPV_ARGS(&removed)))) {
      std::vector<std::wstring> blocked = LoadRemoved();
      bool blocked_changed = false;
      if (removed) {
        UINT count = 0;
        removed->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
          IShellLinkW* gone = nullptr;
          if (FAILED(removed->GetAt(i, IID_PPV_ARGS(&gone)))) continue;
          wchar_t args[2200] = {};
          if (SUCCEEDED(gone->GetArguments(args, 2200)) && args[0]) {
            blocked.push_back(args);
            blocked_changed = true;
          }
          gone->Release();
        }
      }
      if (blocked_changed) SaveRemoved(blocked);
      std::vector<std::string> seen;
      auto usable = [&](const std::string& url, std::wstring* args) {
        if (!SafeArgument(url) || url.rfind("rooted://", 0) == 0) return false;
        for (const auto& s : seen) if (s == url) return false;
        *args = L"--rooted-tab \"" + CefString(url).ToWString() + L"\"";
        for (const auto& b : blocked) if (b == *args) return false;
        return true;
      };
      std::map<std::string, std::string> titles;
      auto site_link = [&](const std::string& url, const std::wstring& args) -> IShellLinkW* {
        auto named = titles.find(url);
        std::wstring title = named != titles.end() && !named->second.empty() ? CefString(named->second).ToWString() : PageTitle(url);
        if (title.size() > 60) title = title.substr(0, 59) + L"…";
        IShellLinkW* link = MakeLink(exe, args, title);
        if (!link) return nullptr;
        const std::wstring icon = FaviconIcon(url);
        if (!icon.empty()) link->SetIconLocation(icon.c_str(), 0);
        return link;
      };
      auto append = [&](const wchar_t* name, const std::vector<std::string>& urls, UINT limit) {
        IObjectCollection* items = nullptr;
        if (FAILED(::CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&items)))) return;
        UINT added = 0;
        for (const auto& url : urls) {
          if (added >= limit) break;
          std::wstring args;
          if (!usable(url, &args)) continue;
          if (IShellLinkW* link = site_link(url, args)) {
            items->AddObject(link);
            link->Release();
            seen.push_back(url);
            ++added;
          }
        }
        IObjectArray* array = nullptr;
        if (added && SUCCEEDED(items->QueryInterface(IID_PPV_ARGS(&array)))) {
          list->AppendCategory(name, array);
          array->Release();
        }
        items->Release();
      };
      // «Сайты»: the user's bookmarks, in bookmark-bar order.
      auto rows = [&](const std::string& json, const char* key) {
        std::vector<std::string> urls;
        if (CefRefPtr<CefValue> parsed = CefParseJSON(json, JSON_PARSER_RFC)) {
          if (parsed->GetType() == VTYPE_DICTIONARY) {
            CefRefPtr<CefListValue> list = parsed->GetDictionary()->GetList(key);
            for (size_t i = 0; list && i < list->GetSize(); ++i)
              if (auto row = list->GetDictionary(i)) {
                const std::string url = row->GetString("u").ToString();
                urls.push_back(url);
                if (!titles.count(url)) titles[url] = row->GetString("t").ToString();
              }
          }
        }
        return urls;
      };
      const UINT budget = slots < 4 ? 4 : slots;
      const UINT sites = budget / 2;
      append(L"Сайты", rows(RootedStorage::BookmarksJson(""), "b"), sites);
      // «Недавние»: the last pages from history, newest first.
      append(L"Недавние", rows(RootedStorage::HistoryJson("", 40), "v"), budget - sites);
      // «Задачи»: static entry points. Sections open as a tab in the running
      // window (--rooted-tab); windows are explicit.
      IObjectCollection* tasks = nullptr;
      if (SUCCEEDED(::CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&tasks)))) {
        // Only the two window commands; sections live in the browser menu.
        const std::pair<const wchar_t*, const wchar_t*> items[] = {
            {L"", L"Новое окно"},
            {L"--rooted-private", L"Новое приватное окно"},
        };
        for (const auto& [args, title] : items) {
          if (!args) {
            // Separator between window commands and sections.
            IShellLinkW* sep = nullptr;
            if (SUCCEEDED(::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sep)))) {
              IPropertyStore* store = nullptr;
              if (SUCCEEDED(sep->QueryInterface(IID_PPV_ARGS(&store)))) {
                PROPVARIANT value;
                if (SUCCEEDED(::InitPropVariantFromBoolean(TRUE, &value))) {
                  store->SetValue(PKEY_AppUserModel_IsDestListSeparator, value);
                  store->Commit();
                  ::PropVariantClear(&value);
                }
                store->Release();
              }
              tasks->AddObject(sep);
              sep->Release();
            }
            continue;
          }
          if (IShellLinkW* link = MakeLink(exe, args, title)) { tasks->AddObject(link); link->Release(); }
        }
        IObjectArray* array = nullptr;
        if (SUCCEEDED(tasks->QueryInterface(IID_PPV_ARGS(&array)))) {
          list->AddUserTasks(array);
          array->Release();
        }
        tasks->Release();
      }
      list->CommitList();
      if (removed) removed->Release();
    }
    list->Release();
  }
  if (SUCCEEDED(com)) ::CoUninitialize();
}

void RunPending(int serial) {
  if (serial != pending_serial) return;
  Build(pending_closed);
}

}  // namespace

void RootedSetWindowTaskbarIcon(void* window, const std::wstring& icon_path) {
  HWND hwnd = static_cast<HWND>(window);
  if (!hwnd || icon_path.empty()) return;
  IPropertyStore* store = nullptr;
  if (FAILED(::SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&store))) || !store) return;
  const std::wstring icon = icon_path + L",0";
  PROPVARIANT current;
  ::PropVariantInit(&current);
  const bool same = SUCCEEDED(store->GetValue(PKEY_AppUserModel_RelaunchIconResource, &current)) &&
                    current.vt == VT_LPWSTR && current.pwszVal && icon == current.pwszVal;
  ::PropVariantClear(&current);
  if (!same) {
    wchar_t exe[MAX_PATH] = {};
    ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const std::wstring command = L"\"" + std::wstring(exe) + L"\"";
    auto put = [store](const PROPERTYKEY& key, const wchar_t* text) {
      PROPVARIANT value;
      if (SUCCEEDED(::InitPropVariantFromString(text, &value))) {
        store->SetValue(key, value);
        ::PropVariantClear(&value);
      }
    };
    put(PKEY_AppUserModel_ID, kRootedAppUserModelId);
    put(PKEY_AppUserModel_RelaunchCommand, command.c_str());
    put(PKEY_AppUserModel_RelaunchDisplayNameResource, L"Rooted");
    put(PKEY_AppUserModel_RelaunchIconResource, icon.c_str());
    store->Commit();
  }
  store->Release();
}

void RootedJumpListSetAppId() {
  ::SetCurrentProcessExplicitAppUserModelID(kRootedAppUserModelId);
}

void RootedJumpListScheduleUpdate(const std::deque<std::string>& recently_closed) {
  pending_closed = recently_closed;
  const int serial = ++pending_serial;
  CefPostDelayedTask(TID_UI, base::BindOnce(&RunPending, serial), 3000);
}

void RootedJumpListTouch() {
  const int serial = ++pending_serial;
  CefPostDelayedTask(TID_UI, base::BindOnce(&RunPending, serial), 3000);
}

void RootedJumpListUpdateNow(const std::deque<std::string>& recently_closed) {
  ++pending_serial;
  Build(recently_closed);
}
