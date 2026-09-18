#include "external_protocol.h"
#include "shell.h"
#include <shellapi.h>
#include <shlwapi.h>
#include <map>
#include <memory>
#include <set>
#include "include/cef_parser.h"

namespace {
constexpr size_t kMaxUrlBytes = 8192;
constexpr unsigned kMaxDecodePasses = 8;
constexpr ULONGLONG kPromptCooldownMs = 2000;
constexpr ULONGLONG kQueueLifetimeMs = 5000;

std::string Scheme(const std::string& url) {
  const auto colon = url.find(':');
  // Single-letter schemes can be interpreted as Windows drive paths.
  if (colon == std::string::npos || colon < 2 || colon > 64) return {};
  std::string scheme = url.substr(0, colon);
  if (!((scheme[0] >= 'a' && scheme[0] <= 'z') || (scheme[0] >= 'A' && scheme[0] <= 'Z'))) return {};
  for (char& c : scheme) {
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '.' || c == '-')) return {};
  }
  return scheme;
}
int Hex(unsigned char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}
bool ForbiddenByte(unsigned char c) {
  return c < 0x20 || c == 0x7f || c == '"' || c == '\\';
}
bool Safe(const std::string& url, const std::string& scheme) {
  static const std::set<std::string> blocked = {
    "javascript", "vbscript", "shell", "ms-msdt", "search", "search-ms",
    "ms-settings", "ms-appinstaller", "powershell", "cmd", "wscript", "cscript"
  };
  if (scheme.empty() || blocked.count(scheme) || url.size() > kMaxUrlBytes) return false;
  // Decode a validation copy only. Preserve encoded spaces, Unicode, query
  // delimiters, percent signs and apostrophes in the actual tg/mailto target.
  std::string value = url;
  for (unsigned pass = 0; pass < kMaxDecodePasses; ++pass) {
    std::string decoded;
    decoded.reserve(value.size());
    bool changed = false;
    for (size_t i = 0; i < value.size(); ++i) {
      const auto c = static_cast<unsigned char>(value[i]);
      if (ForbiddenByte(c) || (pass == 0 && c == ' ')) return false;
      if (c == '%') {
        const int hi = i + 1 < value.size() ? Hex(value[i + 1]) : -1;
        const int lo = i + 2 < value.size() ? Hex(value[i + 2]) : -1;
        if (hi >= 0 && lo >= 0) {
          const auto byte = static_cast<unsigned char>((hi << 4) | lo);
          if (ForbiddenByte(byte)) return false;
          decoded += static_cast<char>(byte);
          i += 2;
          changed = true;
          continue;
        }
        // A decoded %25 may legitimately be literal text (e.g. "100%").
        if (pass == 0) return false;
      }
      decoded += static_cast<char>(c);
    }
    if (!changed) return true;
    value.swap(decoded);
  }
  // Bounded work; ambiguous, excessively nested encodings fail closed.
  return false;
}
std::wstring Display(const std::string& raw) {
  auto text = CefString(raw).ToWString();
  for (auto& c : text) if (c < L' ' || (c >= 0x7f && c <= 0x9f) ||
      (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069)) c = L' ';
  if (text.size() > 1400) { text.resize(1400); if (text.back() >= 0xd800 && text.back() <= 0xdbff) text.pop_back(); text += L"…"; }
  return text;
}
std::string Origin(const std::string& url) {
  CefURLParts parts;
  if (!CefParseURL(url, parts)) return {};
  const std::string scheme = CefString(&parts.scheme), host = CefString(&parts.host), port = CefString(&parts.port);
  if ((scheme != "http" && scheme != "https" && scheme != "rooted") || host.empty()) return {};
  return scheme + "://" + host + (port.empty() ? "" : ":" + port);
}
std::wstring AssociationValue(const std::string& scheme, ASSOCSTR kind) {
  const auto wide = CefString(scheme).ToWString();
  DWORD size = 0;
  const auto flags = static_cast<ASSOCF>(ASSOCF_IS_PROTOCOL | ASSOCF_NOTRUNCATE);
  AssocQueryStringW(flags, kind, wide.c_str(), L"open", nullptr, &size);
  if (!size || size > 32768) return {};
  std::wstring value(size, L'\0');
  if (FAILED(AssocQueryStringW(flags, kind, wide.c_str(), L"open", value.data(), &size))) return {};
  while (!value.empty() && !value.back()) value.pop_back();
  return value;
}
bool DifferentExecutable(const std::wstring& executable) {
  // Compare file identities, not just friendly names or path spellings. This
  // also rejects self-associations through short paths, symlinks or hard links.
  wchar_t own_path[32768];
  const DWORD length = GetModuleFileNameW(nullptr, own_path, 32768);
  if (!length || length >= 32768 || executable.empty()) return false;
  const DWORD sharing = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
  HANDLE own = CreateFileW(own_path, FILE_READ_ATTRIBUTES, sharing, nullptr, OPEN_EXISTING, 0, nullptr);
  HANDLE other = CreateFileW(executable.c_str(), FILE_READ_ATTRIBUTES, sharing, nullptr, OPEN_EXISTING, 0, nullptr);
  BY_HANDLE_FILE_INFORMATION a{}, b{};
  const bool known = own != INVALID_HANDLE_VALUE && other != INVALID_HANDLE_VALUE &&
      GetFileInformationByHandle(own, &a) && GetFileInformationByHandle(other, &b);
  if (own != INVALID_HANDLE_VALUE) CloseHandle(own);
  if (other != INVALID_HANDLE_VALUE) CloseHandle(other);
  return known && (a.dwVolumeSerialNumber != b.dwVolumeSerialNumber ||
      a.nFileIndexHigh != b.nFileIndexHigh || a.nFileIndexLow != b.nFileIndexLow);
}
struct Application {
  std::wstring name;
  std::wstring executable;
};
Application FindApplication(const std::string& scheme) {
  Application app{AssociationValue(scheme, ASSOCSTR_FRIENDLYAPPNAME),
                  AssociationValue(scheme, ASSOCSTR_EXECUTABLE)};
  if (app.name.empty() || !DifferentExecutable(app.executable)) return {};
  return app;
}
struct PromptState {
  RootedShell* shell = nullptr;  // Identity only; resolve again after every yield.
  uint64_t epoch = 0;
  ULONGLONG last = 0;
  bool has_last = false;
  bool open = false;  // Includes the queued task, not just the native dialog.
};
std::map<HWND, std::shared_ptr<PromptState>> prompts;  // UI thread only.
struct Source {
  HWND owner = nullptr;
  HWND content = nullptr;
  int64_t tab_id = 0;
  uint64_t epoch = 0;
  ULONGLONG queued_at = 0;
  CefRefPtr<CefBrowser> browser;
  CefRefPtr<CefFrame> frame;
  CefRefPtr<CefFrame> top;
  std::string frame_id, top_id, source_url, top_url;
};
bool LiveOwner(HWND owner, int64_t tab_id, CefRefPtr<CefBrowser> browser,
               RootedShell* expected, HWND* content) {
  CEF_REQUIRE_UI_THREAD();
  if (!IsWindow(owner) || !IsWindowVisible(owner) || IsIconic(owner) ||
      !IsWindowEnabled(owner) || GetAncestor(owner, GA_ROOT) != owner ||
      GetAncestor(GetForegroundWindow(), GA_ROOT) != owner) return false;
  auto* shell = RootedShell::ForWindow(owner);
  if (!shell || shell != expected || shell->NativeWindow() != owner ||
      shell->ActiveId() != tab_id || !browser || !browser->IsValid()) return false;
  const auto active = shell->ActiveBrowser();
  const auto host = browser->GetHost();
  if (!active || !active->IsValid() || !active->IsSame(browser) || !host) return false;
  const HWND child = host->GetWindowHandle();
  DWORD process = 0;
  GetWindowThreadProcessId(owner, &process);
  if (process != GetCurrentProcessId() || !IsWindow(child) || !IsWindowVisible(child) ||
      !IsChild(owner, child) || GetAncestor(child, GA_ROOT) != owner) return false;
  *content = child;
  return true;
}
bool OwnedFrame(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame) {
  CEF_REQUIRE_UI_THREAD();
  if (!frame || !frame->IsValid()) return false;
  const auto owner = frame->GetBrowser();
  if (!owner || !owner->IsValid() || !owner->IsSame(browser)) return false;
  const auto current = browser->GetFrameByIdentifier(frame->GetIdentifier());
  return current && current->IsValid() && current->GetURL() == frame->GetURL();
}
bool CurrentSource(const Source& source, const std::shared_ptr<PromptState>& state) {
  CEF_REQUIRE_UI_THREAD();
  const auto found = prompts.find(source.owner);
  if (found == prompts.end() || found->second != state || state->epoch != source.epoch) return false;
  HWND child = nullptr;
  if (!LiveOwner(source.owner, source.tab_id, source.browser, state->shell, &child) ||
      child != source.content || !OwnedFrame(source.browser, source.frame) ||
      !OwnedFrame(source.browser, source.top)) return false;
  const auto top = source.browser->GetMainFrame();
  return top && top->IsValid() && top->IsMain() &&
      top->GetIdentifier().ToString() == source.top_id &&
      source.top->GetIdentifier().ToString() == source.top_id &&
      source.frame->GetIdentifier().ToString() == source.frame_id &&
      source.frame->GetURL().ToString() == source.source_url &&
      top->GetURL().ToString() == source.top_url;
}
void FinishPrompt(const std::shared_ptr<PromptState>& state) {
  // A shared lease survives ForgetWindow during MessageBox's nested loop.
  // Never retain a map reference/iterator or recreate an erased HWND entry.
  state->open = false;
  state->last = GetTickCount64();
  state->has_last = true;
}
struct PromptLease {
  std::shared_ptr<PromptState> state;
  ~PromptLease() { FinishPrompt(state); }
};
void ConfirmLaunch(Source source, std::shared_ptr<PromptState> state, std::string url) {
  CEF_REQUIRE_UI_THREAD();
  const PromptLease lease{state};
  if (GetTickCount64() - source.queued_at > kQueueLifetimeMs || !CurrentSource(source, state)) return;
  const auto scheme = Scheme(url);
  if (!RootedIsExternalProtocol(url) || !Safe(url, scheme)) return;
  const auto origin = Origin(source.source_url), top_origin = Origin(source.top_url);
  if (origin.empty() || top_origin.empty()) return;
  const auto app = FindApplication(scheme);
  if (!CurrentSource(source, state)) return;
  if (app.name.empty()) {
    MessageBoxW(source.owner, L"No safe external application is registered for this protocol.",
                L"Open application", MB_OK | MB_ICONINFORMATION);
    return;
  }
  std::wstring text = L"Site " + Display(origin) + L" wants to open:\n\n" + Display(CefString(app.name).ToString());
  if (origin != top_origin) text += L"\n\nTab: " + Display(top_origin);
  text += L"\n\nLink: " + Display(url) + L"\n\nOpen this application? Permission applies only to this link.";
  const int answer = MessageBoxW(source.owner, text.c_str(), L"Open external application",
                                MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION);
  // Recheck foreground, visibility, HWND ownership, frames and lifecycle AFTER
  // the nested modal loop, then the exact association, then ownership again.
  if (answer != IDYES || !CurrentSource(source, state)) return;
  const auto current_app = FindApplication(scheme);
  if (current_app.name != app.name || current_app.executable != app.executable ||
      !CurrentSource(source, state)) return;
  const auto target = CefString(url).ToWString();
  SHELLEXECUTEINFOW info{}; info.cbSize = sizeof(info);
  info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
  info.hwnd = source.owner; info.lpVerb = L"open"; info.lpFile = target.c_str();
  info.lpParameters = nullptr; info.nShow = SW_SHOWNORMAL;
  if (!ShellExecuteExW(&info) && CurrentSource(source, state))
    MessageBoxW(source.owner, L"Windows could not open the application. Check its installation and protocol association.",
                L"ROOTED", MB_OK | MB_ICONWARNING);
}
class ProtocolHandler final : public CefResourceRequestHandler {
 public:
  void OnProtocolExecution(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                           CefRefPtr<CefRequest>, bool& allow_os_execution) override {
    // IO has no authenticated user gesture. No browser/frame/shell reads,
    // no posted launch, no redirect or subresource activation heuristic.
    allow_os_execution = false;
  }
 private:
  IMPLEMENT_REFCOUNTING(ProtocolHandler);
};
}
bool RootedIsExternalProtocol(const std::string& url) {
  static const std::set<std::string> internal = {"http", "https", "file", "about", "rooted", "data", "blob", "chrome", "chrome-extension", "devtools", "view-source", "ws", "wss", "ftp"};
  const auto scheme = Scheme(url);
  return !scheme.empty() && !internal.count(scheme);
}
void RootedExternalProtocolRegisterWindow(HWND owner) {
  CEF_REQUIRE_UI_THREAD();
  if (!CefCurrentlyOn(TID_UI)) return;
  auto* shell = RootedShell::ForWindow(owner);
  if (!IsWindow(owner) || !shell || shell->NativeWindow() != owner) return;
  const auto found = prompts.find(owner);
  if (found != prompts.end() && found->second->shell == shell) return;
  auto state = std::make_shared<PromptState>();
  state->shell = shell;
  prompts[owner] = std::move(state);
}
void RootedExternalProtocolForgetWindow(HWND owner) {
  CEF_REQUIRE_UI_THREAD();
  if (!CefCurrentlyOn(TID_UI)) return;
  prompts.erase(owner);
}
void RootedExternalProtocolInvalidate(HWND owner) {
  CEF_REQUIRE_UI_THREAD();
  if (!CefCurrentlyOn(TID_UI)) return;
  const auto found = prompts.find(owner);
  if (found != prompts.end()) ++found->second->epoch;
}
void RootedRequestExternalProtocol(HWND owner, int64_t tab_id,
    CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    const std::string& url, bool user_gesture) {
  // IO requests cannot acquire permission or sample a later document on UI.
  // Genuine navigation/popup callbacks snapshot their source synchronously on UI.
  if (!user_gesture || !CefCurrentlyOn(TID_UI)) return;
  CEF_REQUIRE_UI_THREAD();
  if (!RootedIsExternalProtocol(url) || !Safe(url, Scheme(url))) return;
  const auto found = prompts.find(owner);
  if (found == prompts.end()) return;
  const auto state = found->second;
  const auto now = GetTickCount64();
  if (state->open || (state->has_last && now - state->last < kPromptCooldownMs)) return;
  Source source;
  if (!LiveOwner(owner, tab_id, browser, state->shell, &source.content) || !OwnedFrame(browser, frame)) return;
  const auto top = browser->GetMainFrame();
  if (!OwnedFrame(browser, top) || !top->IsMain()) return;
  source.owner = owner; source.tab_id = tab_id; source.epoch = state->epoch; source.queued_at = now;
  source.browser = browser; source.frame = frame; source.top = top;
  source.frame_id = frame->GetIdentifier().ToString(); source.top_id = top->GetIdentifier().ToString();
  source.source_url = frame->GetURL().ToString(); source.top_url = top->GetURL().ToString();
  if (Origin(source.source_url).empty() || Origin(source.top_url).empty()) return;
  state->open = true;
  if (!CefPostTask(TID_UI, base::BindOnce(&ConfirmLaunch, source, state, url))) FinishPrompt(state);
}
CefRefPtr<CefResourceRequestHandler> RootedExternalProtocolHandler(
    CefRefPtr<CefRequest> request, bool is_navigation) {
  if (!is_navigation || !request || !RootedIsExternalProtocol(request->GetURL())) return nullptr;
  return new ProtocolHandler();
}
