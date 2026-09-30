#include "jumplist.h"

#include <windows.h>
#include <objbase.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <string>
#include <vector>

#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include "include/cef_parser.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_closure_task.h"

#pragma comment(lib, "propsys.lib")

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

void Build(const std::deque<std::string>& closed) {
  const std::wstring exe = ExePath();
  if (exe.empty()) return;
  const HRESULT com = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  ICustomDestinationList* list = nullptr;
  if (SUCCEEDED(::CoCreateInstance(CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&list)))) {
    list->SetAppID(kRootedAppUserModelId);
    UINT slots = 10;
    IObjectArray* removed = nullptr;
    if (SUCCEEDED(list->BeginList(&slots, IID_PPV_ARGS(&removed)))) {
      // «Недавно закрытые»: the shell's own closed-tab stack (newest first).
      IObjectCollection* recent = nullptr;
      if (SUCCEEDED(::CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&recent)))) {
        UINT added = 0;
        std::vector<std::string> seen;
        for (const auto& url : closed) {
          if (added >= (slots > 2 ? slots - 2 : 1) || added >= 8) break;
          if (!SafeArgument(url) || url.rfind("rooted://", 0) == 0) continue;
          bool dup = false;
          for (const auto& s : seen) dup = dup || s == url;
          if (dup) continue;
          seen.push_back(url);
          if (IShellLinkW* link = MakeLink(exe, L"\"" + CefString(url).ToWString() + L"\"", Title(url))) {
            recent->AddObject(link);
            link->Release();
            ++added;
          }
        }
        IObjectArray* array = nullptr;
        if (added && SUCCEEDED(recent->QueryInterface(IID_PPV_ARGS(&array)))) {
          list->AppendCategory(L"Недавно закрытые", array);
          array->Release();
        }
        recent->Release();
      }
      // «Задачи»: static entry points (private window arrives with incognito).
      IObjectCollection* tasks = nullptr;
      if (SUCCEEDED(::CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&tasks)))) {
        const std::pair<const wchar_t*, const wchar_t*> items[] = {
            {L"", L"Новое окно"},
            {L"\"rooted://history\"", L"История"},
            {L"\"rooted://downloads\"", L"Загрузки"},
            {L"\"rooted://settings\"", L"Настройки"},
        };
        for (const auto& [args, title] : items)
          if (IShellLinkW* link = MakeLink(exe, args, title)) { tasks->AddObject(link); link->Release(); }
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

void RootedJumpListSetAppId() {
  ::SetCurrentProcessExplicitAppUserModelID(kRootedAppUserModelId);
}

void RootedJumpListScheduleUpdate(const std::deque<std::string>& recently_closed) {
  pending_closed = recently_closed;
  const int serial = ++pending_serial;
  CefPostDelayedTask(TID_UI, base::BindOnce(&RunPending, serial), 3000);
}

void RootedJumpListUpdateNow(const std::deque<std::string>& recently_closed) {
  ++pending_serial;
  Build(recently_closed);
}
