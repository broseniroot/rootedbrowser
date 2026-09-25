#include "password_manager.h"
#include "password_save_flow.h"
#include "password_security.h"
#include "password_url_policy.h"
#include "device_auth.h"
#include "password_popup.h"
#include "password_agent.generated.h"
#include "storage.h"

#include <algorithm>
#include <bcrypt.h>
#include <cstring>
#include <map>
#include <memory>
#include <cmath>
#include <utility>
#include <vector>

#include "include/cef_navigation_entry.h"
#include "include/base/cef_logging.h"
#include "include/cef_parser.h"
#include "include/cef_ssl_status.h"
#include "include/cef_task.h"
#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"

#pragma comment(lib, "bcrypt.lib")

namespace {
using Callback = CefMessageRouterBrowserSide::Callback;
constexpr char kPrepare[] = "RootedPassword.Prepare";
constexpr char kReady[] = "RootedPassword.Ready";
constexpr char kCommit[] = "RootedPassword.Commit";
constexpr char kDone[] = "RootedPassword.Done";
constexpr ULONGLONG kFillLifetime = 10000;

struct Secret {
  std::string value;
  ~Secret() { if (!value.empty()) SecureZeroMemory(value.data(), value.size()); }
};

std::string Json(CefRefPtr<CefDictionaryValue> dictionary) {
  auto value = CefValue::Create(); value->SetDictionary(dictionary);
  return CefWriteJSON(value, JSON_WRITER_DEFAULT);
}

std::string Token() {
  unsigned char bytes[16];
  if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return {};
  const char hex[] = "0123456789abcdef";
  std::string result;
  for (unsigned char b : bytes) { result += hex[b >> 4]; result += hex[b & 15]; }
  return result;
}

bool ManagerPage(const std::string& url) {
  return url == "rooted://passwords" || url == "rooted://passwords/" ||
         url == "rooted://app/password-manager.html";
}

bool Foreground(HWND owner) {
  return owner && IsWindow(owner) && IsWindowVisible(owner) && !IsIconic(owner) &&
      GetAncestor(GetForegroundWindow(), GA_ROOTOWNER) == GetAncestor(owner, GA_ROOTOWNER);
}

bool OwnedBrowser(HWND owner, CefRefPtr<CefBrowser> browser) {
  if (!browser || !browser->IsValid() || !browser->GetHost()) return false;
  HWND child = browser->GetHost()->GetWindowHandle();
  return child && IsWindowVisible(child) && GetAncestor(child, GA_ROOT) == GetAncestor(owner, GA_ROOT);
}

bool SameBrowser(CefRefPtr<CefBrowser> a, CefRefPtr<CefBrowser> b) {
  return a && b && a->IsValid() && b->IsValid() && a->IsSame(b);
}

bool SourceAllowed(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                   HWND owner, bool chrome, CefRefPtr<CefBrowser> active) {
  if (!frame || !frame->IsValid() || !frame->IsMain() || !Foreground(owner) ||
      !OwnedBrowser(owner, browser) || !SameBrowser(browser, frame->GetBrowser())) return false;
  const std::string url = frame->GetURL();
  return chrome ? url == "rooted://app/index.html" :
                  ManagerPage(url) && SameBrowser(browser, active);
}

// Only fixed reason codes reach debug.log: no URLs, usernames, tokens or secrets.
bool PasswordReject(const char* reason) {
  static thread_local std::map<std::string, ULONGLONG> last;
  const auto now = GetTickCount64();
  const auto found = last.find(reason);
  if (found == last.end() || now - found->second >= 5000) {
    last[reason] = now;
    LOG(WARNING) << "rooted/password-manager: " << reason;
  }
  return false;
}
// Positive checkpoints are intentionally visible at the configured WARNING level.
// Like rejection codes they contain no site, account, token or secret.
void PasswordNote(const char* reason) { (void)PasswordReject(reason); }
std::string PasswordURL(const std::string& url) {
  const auto origin = RootedStorage::PasswordOrigin(url);
  CefURLParts parts;
  if (origin.empty() || !CefParseURL(url, parts)) return {};
  const std::string spec = CefString(&parts.spec);
  const auto query = spec.find('?'), fragment = spec.find('#');
  return rooted::PasswordURLKey(origin, CefString(&parts.path), CefString(&parts.query),
      query != std::string::npos && (fragment == std::string::npos || query < fragment),
      CefString(&parts.fragment), fragment != std::string::npos);
}
bool PasswordURLsEqual(const std::string& a, const std::string& b) {
  const auto key = PasswordURL(a);
  return !key.empty() && key == PasswordURL(b);
}

bool SafeTarget(HWND owner, CefRefPtr<CefBrowser> browser, CefRefPtr<CefBrowser> active,
                const std::string& origin, const std::string& url, bool allow_loading = false,
                CefRefPtr<CefFrame> target_frame = nullptr) {
  if (origin.empty()) return PasswordReject("target-invalid-origin");
  if (!Foreground(owner) || !SameBrowser(browser, active) || !OwnedBrowser(owner, browser))
    return PasswordReject("target-not-active-owned-window");
  if (!allow_loading && browser->IsLoading()) return PasswordReject("target-loading");
  auto frame = target_frame ? target_frame : browser->GetMainFrame();
  auto current = frame ? browser->GetFrameByIdentifier(frame->GetIdentifier()) : nullptr;
  if (!frame || !frame->IsValid() || !current || !current->IsValid() ||
      !SameBrowser(browser, frame->GetBrowser()) || current->GetIdentifier() != frame->GetIdentifier() ||
      !PasswordURLsEqual(current->GetURL(), url) || !PasswordURLsEqual(frame->GetURL(), url) ||
      RootedStorage::PasswordOrigin(url) != origin) return PasswordReject("target-document-url-mismatch");
  auto entry = browser->GetHost()->GetVisibleNavigationEntry();
  auto ssl = entry ? entry->GetSSLStatus() : nullptr;
  // TLS belongs to the committed origin, not the current History API path.
  // Full frame URL and document/context tokens still protect prepare/commit;
  // BeforeBrowse cancels fills on real navigation, AddressChanged on SPA moves.
  auto top = browser->GetMainFrame();
  const auto top_origin = top ? RootedStorage::PasswordOrigin(top->GetURL()) : "";
  if (top_origin.empty() || !entry || RootedStorage::PasswordOrigin(entry->GetURL()) != top_origin)
    return PasswordReject("target-navigation-origin-mismatch");
  // Explicit HTTP credentials are supported, with a separate origin and a
  // native warning at selection. An HTTPS credential never matches this path.
  if (top_origin.rfind("http://", 0) == 0) return true;
  if (!ssl) return PasswordReject("target-missing-tls-status");
  if (!rooted::PasswordCertificateAllowed(ssl->IsSecureConnection(), static_cast<uint32_t>(ssl->GetCertStatus())))
    return PasswordReject("target-certificate-rejected");
  // CEF exposes TLS details for the visible top-level navigation. It rejects
  // subframe certificate failures by default; mixed/cert-error active content
  // must not turn a safe top-level certificate into a false assurance.
  constexpr uint32_t kUnsafeActiveContent = (1u << 1) | (1u << 3);
  if ((static_cast<uint32_t>(ssl->GetContentStatus()) & kUnsafeActiveContent) != 0)
    return PasswordReject("target-active-content-insecure");
  return true;
}

std::wstring Display(const std::string& text) {
  auto wide = CefString(text).ToWString();
  if (wide.size() > 240) wide = wide.substr(0, 240) + L"...";
  for (auto& c : wide)
    if (c < 0x20 || (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069)) c = L' ';
  return wide;
}

bool Confirm(HWND owner, const std::wstring& action, const RootedStorage::PasswordMetadata& meta) {
  static bool showing = false;
  if (showing || !Foreground(owner)) return false;
  const std::wstring warning = meta.origin.rfind("http://", 0) == 0 ?
      L"HTTP: соединение не зашифровано. Введённый пароль может быть перехвачен.\n\n" : L"";
  const std::wstring text = warning + action + L"\n\nSite: " + Display(meta.origin.empty() ? meta.url : meta.origin) +
      L"\nUsername: " + Display(meta.username.empty() ? "(empty username)" : meta.username) +
      L"\nRecord: " + Display(meta.id.substr(0, 8)) + L"\n\nOnly continue if you requested this action.";
  showing = true;
  const int result = MessageBoxW(owner, text.c_str(), L"ROOTED Password Manager",
      MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2 | MB_APPLMODAL);
  showing = false;
  return result == IDYES && Foreground(owner);
}

void ClearCopiedPassword(DWORD sequence) {
  CEF_REQUIRE_UI_THREAD();
  if (GetClipboardSequenceNumber() != sequence || !OpenClipboard(nullptr)) return;
  if (GetClipboardSequenceNumber() == sequence) EmptyClipboard();
  CloseClipboard();
}

bool ClipboardFlag(const wchar_t* name) {
  UINT format = RegisterClipboardFormatW(name);
  HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
  if (!format || !memory) { if (memory) GlobalFree(memory); return false; }
  if (!SetClipboardData(format, memory)) { GlobalFree(memory); return false; }
  return true;
}

bool CopyPassword(HWND owner, const std::string& value) {
  if (value.find('\0') != std::string::npos) return false;
  std::wstring wide = CefString(value).ToWString();
  const size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
  HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
  void* buffer = memory ? GlobalLock(memory) : nullptr;
  if (!buffer) { if (memory) GlobalFree(memory); if (!wide.empty()) SecureZeroMemory(wide.data(), wide.size() * sizeof(wchar_t)); return false; }
  memcpy(buffer, wide.c_str(), bytes);
  GlobalUnlock(memory);
  if (!wide.empty()) SecureZeroMemory(wide.data(), wide.size() * sizeof(wchar_t));
  bool ok = false;
  DWORD sequence = 0;
  if (OpenClipboard(owner)) {
    if (EmptyClipboard() && ClipboardFlag(L"CanIncludeInClipboardHistory") &&
        ClipboardFlag(L"CanUploadToCloudClipboard")) {
      ok = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
      if (ok) { memory = nullptr; sequence = GetClipboardSequenceNumber(); }
    }
    CloseClipboard();
  }
  if (memory) {
    buffer = GlobalLock(memory);
    if (buffer) { SecureZeroMemory(buffer, bytes); GlobalUnlock(memory); }
    GlobalFree(memory);
  }
  if (ok) CefPostDelayedTask(TID_UI, base::BindOnce(&ClearCopiedPassword, sequence), 30000);
  return ok;
}

struct PendingFill {
  HWND owner = nullptr;
  CefRefPtr<CefBrowser> browser;
  CefRefPtr<CefFrame> source_frame;
  CefRefPtr<Callback> callback;
  RootedStorage::PasswordMetadata meta;
  std::string url;
  ULONGLONG expires = 0;
  bool committed = false;
  std::string document;
  int field = 0;
  CefRefPtr<CefFrame> target_frame;
};
std::map<std::string, PendingFill>& Pending() { static std::map<std::string, PendingFill> pending; return pending; }

void Finish(const std::string& token, const std::string& error) {
  auto it = Pending().find(token);
  if (it == Pending().end()) return;
  auto callback = it->second.callback;
  if (!error.empty()) PasswordReject("fill-cancelled-or-expired");
  Pending().erase(it);
  if (callback) {
    if (!error.empty()) callback->Failure(-2, error);
    else callback->Success("{\"filled\":true}");
  }
}
void FillTimeout(std::string token) {
  CEF_REQUIRE_UI_THREAD();
  Finish(token, "Fill expired or the page could not accept it. No form was submitted.");
}

// Every fill uses the document-start closure, including the toolbar picker.
// There is no second, page-modifiable eval-based implementation.
struct PreparedFill {
  CefRefPtr<CefV8Context> context;
  std::string origin, url;
  int browser_id = 0;
  ULONGLONG expires = 0;
  std::string document;
  int field = 0;
  bool needs_password = false;
  int reason = 0;  // 0 ok; negative = agent/native diagnostic codes; positive = step codes
};
std::map<std::string, PreparedFill>& Prepared() { static std::map<std::string, PreparedFill> prepared; return prepared; }
void ForgetPrepared(std::string token) { CEF_REQUIRE_RENDERER_THREAD(); Prepared().erase(token); }

bool RunPageFill(const PreparedFill& state, const std::string& mode, const std::string& username, const std::string& password);

bool RunFill(const PreparedFill& state, const std::string& mode, const std::string& username,
             const std::string& password) {
  return !state.document.empty() && state.field > 0 && RunPageFill(state, mode, username, password);
}
void CancelFills(int browser_id);

// A trusted POST may carry a native-only candidate across a bounded same-origin
// redirect chain. No secret is sent to the destination renderer. SPA changes,
// unrelated navigation, tab switches and expiry cancel. Login success is not
// inferred; explicit native consent is still required. Never overwrite records.
constexpr char kSaveOpen[] = "RootedPassword.SaveOpen";
constexpr char kSaveCandidate[] = "RootedPassword.SaveCandidate";
constexpr char kSaveSubmitted[] = "RootedPassword.SaveSubmitted";
constexpr char kSaveCancel[] = "RootedPassword.SaveCancel";
constexpr char kSaveRelease[] = "RootedPassword.SaveRelease";
constexpr char kSaveCheck[] = "RootedPassword.SaveCheck";
constexpr char kSaveChecked[] = "RootedPassword.SaveChecked";
constexpr ULONGLONG kSaveLifetime = rooted::PasswordSaveFlow::kLifetime;
constexpr size_t kSaveUsernameLimit = 4096, kSavePasswordLimit = 16384;

constexpr char kSaveReset[] = "RootedPassword.SaveReset";
constexpr char kRequestSuggestion[] = "RootedPassword.RequestSuggestion";
constexpr char kRefreshRegistration[] = "RootedPassword.RefreshRegistration";
constexpr char kSuggestOpen[] = "RootedPassword.SaveSuggest";
constexpr char kSuggestDismiss[] = "RootedPassword.SaveDismiss";
constexpr char kSuggestKey[] = "RootedPassword.SavePickKey";
constexpr char kSuggestUnavailable[] = "RootedPassword.SaveUnavailable";
constexpr char kSuggestionState[] = "RootedPassword.SuggestionState";
struct ExplicitOffer { std::string url; ULONGLONG expires = 0; };
std::map<int, ExplicitOffer>& ExplicitOffers() { static std::map<int, ExplicitOffer> offers; return offers; }
bool TakeExplicitOffer(int id, const std::string& url) {
  auto it = ExplicitOffers().find(id);
  if (it == ExplicitOffers().end()) return false;
  const bool current = PasswordURLsEqual(it->second.url, url) && GetTickCount64() < it->second.expires;
  ExplicitOffers().erase(it); return current;
}
void SuggestionState(CefRefPtr<CefFrame> frame, const std::string& document, int field, int count) {
  if (!frame || !frame->IsValid()) return;
  auto message = CefProcessMessage::Create(kSuggestionState); auto values = message->GetArgumentList();
  values->SetString(0, document); values->SetInt(1, field); values->SetInt(2, count);
  frame->SendProcessMessage(PID_RENDERER, message);
}

struct SaveContext {
  CefRefPtr<CefV8Context> context;
  CefRefPtr<CefFrame> frame;
  CefRefPtr<CefV8Value> verify;
  std::string origin, url;
  int browser_id = 0;
  ULONGLONG expires = 0;
  bool attempted = false, submitted = false, released = false;
};
std::map<std::string, SaveContext>& SaveContexts() {
  static std::map<std::string, SaveContext> contexts; return contexts;
}
// Retry registration, NEVER evaluate page agent source after page scripts ran.
// A dormant about:blank listener already captured the DOM intrinsics at context
// creation. Activate only after native AND JS origins agree in the SAME context.
bool RefreshSaveContext(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame) {
  if (!browser || !frame || !frame->IsValid()) return false;
  const auto url = PasswordURL(frame->GetURL()), origin = RootedStorage::PasswordOrigin(url);
  auto current = frame->GetV8Context();
  if (origin.empty() || !current || !current->IsValid()) return false;
  for (auto& [document, state] : SaveContexts()) {
    if (state.browser_id != browser->GetIdentifier() || state.released || !state.verify ||
        !state.context || !state.context->IsValid() || !state.context->IsSame(current) ||
        (!state.origin.empty() && state.origin != origin) || !current->Enter()) continue;
    auto value = state.verify->ExecuteFunction(nullptr,
        {CefV8Value::CreateString("activate"), CefV8Value::CreateString(origin)});
    const bool ok = value && value->IsBool() && value->GetBoolValue();
    current->Exit();
    if (!ok) return PasswordReject("registration-js-origin-mismatch");
    state.origin = origin; state.url = url;
    auto message = CefProcessMessage::Create(kSaveOpen);
    message->GetArgumentList()->SetString(0, document); message->GetArgumentList()->SetString(1, url);
    frame->SendProcessMessage(PID_BROWSER, message); return true;
  }
  return PasswordReject("registration-context-unavailable");
}
void RetrySaveContext(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    CefRefPtr<CefV8Context> original) {
  CEF_REQUIRE_RENDERER_THREAD();
  if (!frame || !frame->IsValid() || !original || !original->IsValid()) return;
  auto current = frame->GetV8Context();
  if (current && current->IsValid() && original->IsSame(current)) RefreshSaveContext(browser, frame);
}

bool RunPageFill(const PreparedFill& state, const std::string& mode, const std::string& username, const std::string& password) {
  auto it = SaveContexts().find(state.document);
  if (it == SaveContexts().end() || it->second.released || !it->second.verify ||
      it->second.browser_id != state.browser_id || it->second.origin != state.origin ||
      !state.context || !state.context->IsValid() || !it->second.context->IsValid() ||
      !it->second.context->IsSame(state.context) || !state.context->Enter()) return false;
  CefV8ValueList args{CefV8Value::CreateString(mode), CefV8Value::CreateInt(state.field),
      CefV8Value::CreateString(username), CefV8Value::CreateString(password)};
  auto value = it->second.verify->ExecuteFunction(nullptr,args);
  const bool ok = value && value->IsBool() && value->GetBoolValue();
  state.context->Exit(); return ok;
}
// A toolbar account choice restores the actual page focus, then asks the
// SAME closure to bind one visible pair. Only a document token and field id are
// retained here; the account secret has not been read yet.
bool BindPageFill(PreparedFill& prepared) {
  for (auto& [document, state] : SaveContexts()) {
    if (state.browser_id != prepared.browser_id || state.released || !state.verify ||
        state.origin != prepared.origin || !state.context || !state.context->IsValid() ||
        !state.context->IsSame(prepared.context) || !prepared.context->Enter()) continue;
    auto value = state.verify->ExecuteFunction(nullptr, {CefV8Value::CreateString("prepare")});
    const int field = value && value->IsInt() ? value->GetIntValue() : 0;
    prepared.context->Exit();
    if (field <= 0) { prepared.reason = field ? field : -10; return false; }
    prepared.document = document; prepared.field = field; return true;
  }
  prepared.reason = -11;  // no registered page context for this browser+origin
  return false;
}
void SaveSignal(CefRefPtr<CefFrame> frame, const char* name, const std::string& document) {
  auto message = CefProcessMessage::Create(name);
  message->GetArgumentList()->SetString(0, document);
  frame->SendProcessMessage(PID_BROWSER, message);
}
void ExpireSaveContext(std::string document) {
  CEF_REQUIRE_RENDERER_THREAD();
  auto it = SaveContexts().find(document);
  if (it == SaveContexts().end() || it->second.released || GetTickCount64() < it->second.expires) return;
  it->second.submitted = false; it->second.attempted = false;
  auto frame = it->second.frame;
  if (frame && frame->IsValid()) SaveSignal(frame, kSaveCancel, document);
}

class SaveHandler : public CefV8Handler {
 public:
  explicit SaveHandler(std::string document) : document_(std::move(document)) {}
  bool Execute(const CefString&, CefRefPtr<CefV8Value>, const CefV8ValueList& args,
               CefRefPtr<CefV8Value>& result, CefString&) override {
    CEF_REQUIRE_RENDERER_THREAD();
    result = CefV8Value::CreateBool(false);
    auto it = SaveContexts().find(document_);
    auto current = CefV8Context::GetCurrentContext();
    if (it == SaveContexts().end() || !current || !current->IsValid() ||
        !it->second.context->IsValid() || !it->second.context->IsSame(current) ||
        args.empty() || !args[0]->IsString()) return true;
    auto& state = it->second;
    auto frame = current->GetFrame();
    if (!frame || !frame->IsValid()) return true;
    const std::string operation = args[0]->GetStringValue();
    if ((operation == "cancel" || operation == "release" || operation == "suspend") && args.size() == 1) {
      state.submitted = false; if (operation != "suspend") state.verify = nullptr; state.released = true;
      SaveSignal(frame, operation == "cancel" ? kSaveCancel : kSaveRelease, document_); return true;
    }
    if (operation == "resume" && args.size() == 1 && state.verify &&
        RootedStorage::PasswordOrigin(frame->GetURL()) == state.origin) {
      state.released = false; state.attempted = false; state.submitted = false; state.expires = 0;
      result = CefV8Value::CreateBool(true); return true;
    }
    if (operation == "arm" && args.size() == 1 && !state.released) {
      const std::string url = PasswordURL(frame->GetURL());
      if (RootedStorage::PasswordOrigin(url) != state.origin) return true;
      state.url = url;
      auto message = CefProcessMessage::Create(kSaveOpen);
      message->GetArgumentList()->SetString(0, document_); message->GetArgumentList()->SetString(1, url);
      frame->SendProcessMessage(PID_BROWSER, message); result = CefV8Value::CreateBool(true); return true;
    }
    if (operation == "dismiss" && args.size() == 1) { SaveSignal(frame, kSuggestDismiss, document_); return true; }
    if (operation == "unavailable" && args.size() == 1 && !state.released) { SaveSignal(frame, kSuggestUnavailable, document_); return true; }
    if (operation == "pickKey" && args.size() == 3 && args[1]->IsInt() && args[2]->IsString() && !state.released) {
      const std::string key = args[2]->GetStringValue();
      if (key != "ArrowDown" && key != "ArrowUp" && key != "Enter") return true;
      auto message = CefProcessMessage::Create(kSuggestKey); auto values = message->GetArgumentList();
      values->SetString(0, document_); values->SetInt(1, args[1]->GetIntValue()); values->SetString(2, key);
      frame->SendProcessMessage(PID_BROWSER, message); return true;
    }
    if (operation == "suggest" && args.size() == 6 && args[1]->IsInt() && !state.released) {
      auto message = CefProcessMessage::Create(kSuggestOpen); auto values = message->GetArgumentList();
      values->SetString(0, document_); values->SetInt(1, args[1]->GetIntValue());
      for (int i=2;i<6;++i) { if (!args[i]->IsDouble() && !args[i]->IsInt()) return true; values->SetDouble(i,args[i]->GetDoubleValue()); }
      frame->SendProcessMessage(PID_BROWSER,message); return true;
    }
    if (!PasswordURLsEqual(frame->GetURL(), state.url)) return true;
    if (operation == "candidate" && args.size() == 4 && !state.attempted &&
        args[1]->IsString() && args[2]->IsString() && args[3]->IsString()) {
      state.attempted = true;
      // UTF-16 bounds before conversion, then independent UTF-8 IPC bounds.
      if (args[1]->GetStringValue().length() > 1024 || args[2]->GetStringValue().length() > 4096) return true;
      Secret username, password;
      username.value = args[1]->GetStringValue(); password.value = args[2]->GetStringValue();
      if (username.value.size() > kSaveUsernameLimit ||
          password.value.empty() || password.value.size() > kSavePasswordLimit ||
          username.value.find('\0') != std::string::npos || password.value.find('\0') != std::string::npos) return true;
      const std::string action = PasswordURL(args[3]->GetStringValue());
      if (action.size() > 8192 || RootedStorage::PasswordOrigin(action) != state.origin) return true;
      state.expires = GetTickCount64() + kSaveLifetime;
      auto message = CefProcessMessage::Create(kSaveCandidate);
      auto values = message->GetArgumentList();
      values->SetString(0, document_); values->SetString(1, username.value);
      values->SetString(2, password.value); values->SetDouble(3, static_cast<double>(state.expires));
      values->SetString(4, action);
      frame->SendProcessMessage(PID_BROWSER, message);
      CefPostDelayedTask(TID_RENDERER, base::BindOnce(&ExpireSaveContext, document_), kSaveLifetime);
      result = CefV8Value::CreateBool(true);
    } else if (operation == "submitted" && args.size() == 1 && state.attempted &&
               !state.submitted && GetTickCount64() <= state.expires) {
      state.submitted = true; SaveSignal(frame, kSaveSubmitted, document_);
    }
    return true;
  }
 private:
  const std::string document_;
  IMPLEMENT_REFCOUNTING(SaveHandler);
};

bool CheckSaveContext(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                      const std::string& document) {
  auto it = SaveContexts().find(document);
  if (it == SaveContexts().end()) return false;
  const auto state = it->second;
  auto current = frame->GetV8Context();
  if (!state.submitted || !state.verify || GetTickCount64() > state.expires ||
      state.browser_id != browser->GetIdentifier() || !PasswordURLsEqual(frame->GetURL(), state.url) ||
      !current || !current->IsValid() || !state.context->IsValid() ||
      !state.context->IsSame(current) || !current->Enter()) return false;
  auto result = state.verify->ExecuteFunction(nullptr, {});
  const bool ok = result && result->IsBool() && result->GetBoolValue();
  current->Exit(); return ok;
}

struct SaveDocument : rooted::PasswordSaveFlow {
  HWND owner = nullptr;
  CefRefPtr<CefBrowser> browser;
  CefRefPtr<CefFrame> frame;
  std::string document, origin, url, challenge;
  Secret username, password;
  std::vector<std::pair<std::string, std::string>> accounts;
  bool offer_visible = false;
  int suggested_field = 0;
  void Wipe() {
    Cancel(); challenge.clear();
    for (auto* text : {&username.value, &password.value}) {
      if (!text->empty()) SecureZeroMemory(text->data(), text->size());
      text->clear();
    }
  }
  ~SaveDocument() { Wipe(); }
};
std::map<std::string, std::shared_ptr<SaveDocument>>& SaveDocuments() {
  static std::map<std::string, std::shared_ptr<SaveDocument>> documents; return documents;
}
// Source token -> replacement document. A sibling iframe can never replace it.
std::map<std::string, std::shared_ptr<SaveDocument>>& NextSaveDocuments() {
  static std::map<std::string, std::shared_ptr<SaveDocument>> documents; return documents;
}
std::map<int, std::string>& PopupDocuments() { static std::map<int,std::string> owners; return owners; }
bool SameFrameSlot(CefRefPtr<CefFrame> a, CefRefPtr<CefFrame> b) {
  return a && b && ((a->IsMain() && b->IsMain()) || a->GetIdentifier() == b->GetIdentifier());
}
std::shared_ptr<SaveDocument> FrameDocument(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame) {
  if (!browser || !frame) return nullptr;
  for (const auto& [token,state] : SaveDocuments())
    if (SameBrowser(state->browser,browser) && SameFrameSlot(state->frame,frame)) return state;
  return nullptr;
}
CefRefPtr<CefFrame> DocumentFrame(const SaveDocument& state) {
  if (!state.browser || !state.browser->IsValid() || !state.frame) return nullptr;
  return state.frame->IsMain() ? state.browser->GetMainFrame() :
      state.browser->GetFrameByIdentifier(state.frame->GetIdentifier());
}
void CloseDocumentPopup(int browser_id, const std::string& document = "", bool suggestions_only = false) {
  auto owner=PopupDocuments().find(browser_id);
  if (!document.empty() && (owner==PopupDocuments().end() || owner->second!=document)) return;
  if (owner!=PopupDocuments().end()) {
    auto found=SaveDocuments().find(owner->second);
    if (found!=SaveDocuments().end()) {
      if (suggestions_only && found->second->offer_visible) return;
      found->second->offer_visible=false;
    }
    PopupDocuments().erase(owner);
  }
  RootedPasswordClosePopup(browser_id,suggestions_only);
}
void DropSave(int browser_id, const std::string& document) {
  auto it = SaveDocuments().find(document);
  if (it == SaveDocuments().end() || it->second->browser->GetIdentifier()!=browser_id) return;
  CloseDocumentPopup(browser_id,document);
  if (it->second->frame && it->second->frame->IsValid()) {
    auto reset = CefProcessMessage::Create(kSaveReset); reset->GetArgumentList()->SetString(0,document);
    it->second->frame->SendProcessMessage(PID_RENDERER,reset);
  }
  it->second->Wipe(); SaveDocuments().erase(it);
  auto next = NextSaveDocuments().find(document);
  if (next == NextSaveDocuments().end()) return;
  const auto state = next->second;
  NextSaveDocuments().erase(next);
  auto current=DocumentFrame(*state);
  if (state->live && current && current->IsValid() && state->frame && state->frame->IsValid() &&
      current->GetIdentifier()==state->frame->GetIdentifier() && PasswordURLsEqual(current->GetURL(),state->url))
    SaveDocuments()[state->document]=state;
}
// Context release can arrive after CEF invalidated the frame, so renderer IPC
// is not guaranteed. Reclaim orphaned idle registrations before the capacity
// check; pending candidates/rendezvous retain their existing bounded deadline.
void PruneSaveDocuments() {
  std::vector<std::pair<int,std::string>> remove;
  for (const auto& [document,state] : SaveDocuments()) {
    auto current=DocumentFrame(*state);
    const bool idle=!state->candidate && !state->handoff_deadline && !state->InNavigation();
    if (state->Expired(GetTickCount64()) || !state->browser->IsValid() ||
        (idle && (!state->frame || !state->frame->IsValid() || !current || !current->IsValid() ||
                  current->GetIdentifier()!=state->frame->GetIdentifier())))
      remove.emplace_back(state->browser->GetIdentifier(),document);
  }
  for (const auto& [browser_id,document] : remove) DropSave(browser_id,document);
}
void SaveTimeout(int browser_id, std::string document) {
  CEF_REQUIRE_UI_THREAD();
  auto it = SaveDocuments().find(document);
  if (it != SaveDocuments().end() && it->second->browser->GetIdentifier()==browser_id &&
      it->second->Expired(GetTickCount64())) DropSave(browser_id, document);
}
void ScheduleSaveTimeout(const SaveDocument& state, ULONGLONG delay) {
  CefPostDelayedTask(TID_UI, base::BindOnce(&SaveTimeout, state.browser->GetIdentifier(), state.document), delay);
}
bool SaveTarget(const SaveDocument& state, CefRefPtr<CefBrowser> active) {
  return state.live && !state.released && !state.Expired(GetTickCount64()) && state.frame && state.frame->IsValid() &&
    SameBrowser(state.browser, state.frame->GetBrowser()) &&
    SafeTarget(state.owner, state.browser, active, state.origin, state.url, true, state.frame);
}
bool SaveAccounts(const SaveDocument& state,
                  std::vector<std::pair<std::string, std::string>>* accounts, bool* identical) {
  std::string json, error;
  *identical = false;
  if (!RootedStorage::PasswordsJson("", state.origin, &json, &error)) return false;
  auto value = CefParseJSON(json, JSON_PARSER_RFC);
  auto root = value && value->GetType() == VTYPE_DICTIONARY ? value->GetDictionary() : nullptr;
  auto rows = root && root->GetType("credentials") == VTYPE_LIST ? root->GetList("credentials") : nullptr;
  if (!rows) return false;
  for (size_t i = 0; i < rows->GetSize(); ++i) {
    auto row = rows->GetDictionary(i);
    if (!row || row->GetString("origin").ToString() != state.origin) return false;
    if (row->GetString("username").ToString() != state.username.value) continue;
    if (accounts->size() >= 32 || GetTickCount64() > state.expires) return false;
    const std::string id = row->GetString("id"), revision = row->GetString("revision");
    accounts->emplace_back(id, revision);
    // Native-only read for exact deduplication; never returned to renderer/UI.
    Secret stored;
    if (!RootedStorage::PasswordSecret(id, revision, &stored.value, &error)) return false;
    if (stored.value == state.password.value) *identical = true;
  }
  std::sort(accounts->begin(), accounts->end()); return true;
}
bool RequestSaveCheck(SaveDocument& state) {
  state.challenge = Token();
  if (state.challenge.empty()) return false;
  auto message = CefProcessMessage::Create(kSaveCheck);
  auto values = message->GetArgumentList();
  values->SetString(0, state.document); values->SetString(1, state.challenge);
  state.frame->SendProcessMessage(PID_RENDERER, message); return true;
}

void OfferDestination(CefRefPtr<CefBrowser> browser,
    const std::function<CefRefPtr<CefBrowser>()>& get_active);

// Consumed before the fill protocol: save messages have their own strict schema.
// No caller-supplied gesture flag, password-manager query, or generic IPC can
// create a save offer. Only the private document listener produces candidates.
void StartSuggestedFill(const std::shared_ptr<SaveDocument>& state, int field,
    const RootedStorage::PasswordMetadata& meta, const std::function<CefRefPtr<CefBrowser>()>& get_active) {
  if (!state->live || state->suggested_field != field || field <= 0 || !get_active ||
      meta.origin != state->origin || !state->frame || !state->frame->IsValid() ||
      !SafeTarget(state->owner,state->browser,get_active(),state->origin,state->url,true,state->frame)) {
    PasswordReject("selection-no-longer-valid"); return;
  }
  const auto top=state->browser->GetMainFrame();
  const auto top_origin=top ? RootedStorage::PasswordOrigin(top->GetURL()) : "";
  if ((state->origin.rfind("http://",0)==0 || top_origin.rfind("http://",0)==0 || top_origin!=state->origin) &&
      (!Confirm(state->owner, L"Заполнить пароль в выбранной форме? Проверьте адрес получателя ниже.\nСтраница: " + Display(top_origin), meta) ||
       !state->live || state->suggested_field != field ||
       !SafeTarget(state->owner,state->browser,get_active(),state->origin,state->url,true,state->frame))) return;
  CancelFills(state->browser->GetIdentifier());
  if (Pending().size() >= 8) return;
  const auto token = Token(); if (token.empty()) return;
  PendingFill fill;
  fill.owner = state->owner; fill.browser = state->browser; fill.meta = meta; fill.url = state->url;
  fill.expires = GetTickCount64()+kFillLifetime; fill.document = state->document; fill.field = field;
  fill.target_frame = state->frame;
  Pending()[token] = fill;
  auto message = CefProcessMessage::Create(kPrepare); auto args=message->GetArgumentList();
  args->SetString(0,token); args->SetString(1,state->origin); args->SetString(2,state->url);
  args->SetDouble(3,static_cast<double>(fill.expires)); args->SetString(4,state->document); args->SetInt(5,field);
  state->frame->SendProcessMessage(PID_RENDERER,message);
  CefPostDelayedTask(TID_UI,base::BindOnce(&FillTimeout,token),kFillLifetime);
}
void OfferLater(std::shared_ptr<SaveDocument> state, std::function<CefRefPtr<CefBrowser>()> get_active) {
  if (state->live) OfferDestination(state->browser,get_active);
}
bool SaveBrowserMessage(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                        CefRefPtr<CefProcessMessage> message, HWND owner,
                        const std::function<CefRefPtr<CefBrowser>()>& get_active) {
  const auto active = get_active ? get_active() : nullptr;
  const std::string name = message->GetName();
  if (name.rfind("RootedPassword.Save",0) != 0) return false;
  auto args=message->GetArgumentList();
  if (!args || args->GetType(0)!=VTYPE_STRING || !SameBrowser(browser,frame->GetBrowser())) return true;
  const std::string document=args->GetString(0); const int browser_id=browser->GetIdentifier();
  if (document.size()!=32) return true;
  if (name == kSaveOpen) {
    if (args->GetSize()!=2 || args->GetType(1)!=VTYPE_STRING || !frame->IsValid()) return true;
    const std::string supplied_url=args->GetString(1), url=PasswordURL(supplied_url), origin=RootedStorage::PasswordOrigin(url);
    auto host=browser->GetHost(); HWND child=host ? host->GetWindowHandle() : nullptr;
    if (origin.empty() || supplied_url.size()>8192 || !PasswordURLsEqual(url,frame->GetURL()) || !owner || !IsWindow(owner) || !child ||
        GetAncestor(child,GA_ROOT)!=GetAncestor(owner,GA_ROOT)) { PasswordReject("registration-url-or-owner-mismatch"); return true; }
    PruneSaveDocuments();
    auto previous=FrameDocument(browser,frame);
    if (previous && previous->document==document) {
      if (!previous->candidate) previous->url=url;
      else if (!previous->InNavigation() && !previous->offer_visible)
        CefPostDelayedTask(TID_UI,base::BindOnce(&OfferLater,previous,get_active),250);
      return true;
    }
    if (SaveDocuments().size()>=512) { PasswordReject("registration-capacity-reached"); return true; }
    auto state=std::make_shared<SaveDocument>(); state->owner=owner; state->browser=browser; state->frame=frame;
    state->document=document; state->origin=origin; state->url=url;
    if (previous && previous->InNavigation()) {
      if (PasswordURLsEqual(url,previous->destination) && origin==previous->origin) NextSaveDocuments()[previous->document]=state;
      return true;
    }
    if (previous) { NextSaveDocuments().erase(previous->document); DropSave(browser_id,previous->document); }
    SaveDocuments()[document]=state;
    PasswordNote("registration-accepted"); return true;
  }
  auto it=SaveDocuments().find(document);
  if (it==SaveDocuments().end()) {
    if (name==kSaveRelease || name==kSaveCancel) {
      for (auto next=NextSaveDocuments().begin();next!=NextSaveDocuments().end();)
        if (next->second->document==document && SameBrowser(next->second->browser,browser) &&
            next->second->frame->GetIdentifier()==frame->GetIdentifier()) next=NextSaveDocuments().erase(next); else ++next;
    }
    return true;
  }
  const auto state=it->second;
  if (owner!=state->owner || !SameBrowser(state->browser,browser) || frame->GetIdentifier()!=state->frame->GetIdentifier()) return true;
  if (name==kSuggestDismiss && args->GetSize()==1) {
    state->suggested_field=0; CloseDocumentPopup(browser_id,document,true); return true;
  }
  if (name==kSuggestUnavailable && args->GetSize()==1) {
    if (TakeExplicitOffer(browser_id,state->url) && SaveTarget(*state,active))
      MessageBoxW(owner,L"Не удалось выбрать поле входа. Нажмите правой кнопкой именно на видимое поле логина или пароля. Поля кодов подтверждения, формы смены пароля и формы с другим адресом отправки не заполняются.",L"ROOTED — Автозаполнение",MB_OK|MB_ICONINFORMATION);
    return true;
  }
  if (name==kSuggestKey) {
    if (args->GetSize()!=3 || args->GetType(1)!=VTYPE_INT || args->GetType(2)!=VTYPE_STRING ||
        args->GetInt(1)!=state->suggested_field || !SaveTarget(*state,active) ||
        PopupDocuments().find(browser_id)==PopupDocuments().end() || PopupDocuments().at(browser_id)!=document) return true;
    const std::string key=args->GetString(2);
    if (key!="ArrowDown" && key!="ArrowUp" && key!="Enter") return true;
    if (!RootedPasswordSuggestKey(browser_id,key)) SuggestionState(frame,document,state->suggested_field,0);
    return true;
  }
  if (name==kSuggestOpen) {
    if (args->GetSize()!=6 || args->GetType(1)!=VTYPE_INT || !SaveTarget(*state,active) || state->offer_visible) return true;
    for (const auto& [token,other] : SaveDocuments())
      if (SameBrowser(other->browser,browser) && other->offer_visible) return true;
    RECT content{}; auto child=browser->GetHost()->GetWindowHandle(); GetClientRect(child,&content);
    double r[4];
    for (int i=0;i<4;++i) { if (args->GetType(i+2)!=VTYPE_DOUBLE) return true; r[i]=args->GetDouble(i+2); if (!std::isfinite(r[i]) || r[i]<0 || r[i]>100000) return true; }
    if (r[2]<=r[0] || r[3]<=r[1] || r[0]>=content.right || r[1]>=content.bottom) return true;
    const int field=args->GetInt(1); if (field<=0) return true;
    state->suggested_field=field;
    POINT top{static_cast<LONG>(r[0]),static_cast<LONG>(r[1])}, bottom{static_cast<LONG>((std::min)(r[2],static_cast<double>(content.right))),static_cast<LONG>((std::min)(r[3],static_cast<double>(content.bottom)))};
    ClientToScreen(child,&top); ClientToScreen(child,&bottom); RECT anchor{top.x,top.y,bottom.x,bottom.y};
    if (!frame->IsMain()) {
      // An OOPIF reports coordinates in its own viewport, not the top viewport.
      // Anchor its native popup at the real pointer, clamped to the content HWND,
      // instead of treating untrusted local geometry as top-level coordinates.
      POINT pointer{}; GetCursorPos(&pointer);
      RECT bounds{}; GetWindowRect(child,&bounds);
      pointer.x=(std::max)(bounds.left,(std::min)(pointer.x,bounds.right-1));
      pointer.y=(std::max)(bounds.top,(std::min)(pointer.y,bounds.bottom-1));
      anchor={pointer.x,pointer.y,pointer.x+1,pointer.y+1};
    }
    const bool explicit_offer=TakeExplicitOffer(browser_id,state->url);
    std::string json,error;
    if (!RootedStorage::PasswordsJson("",state->origin,&json,&error)) {
      PasswordReject("vault-read-failed");
      SuggestionState(frame,document,field,0);
      if (explicit_offer) MessageBoxW(owner,L"Не удалось прочитать локальное хранилище паролей. Проверьте раздел «Пароли».",L"ROOTED",MB_OK|MB_ICONWARNING);
      return true;
    }
    auto value=CefParseJSON(json,JSON_PARSER_RFC);
    auto root=value && value->GetType()==VTYPE_DICTIONARY ? value->GetDictionary() : nullptr;
    auto rows=root ? root->GetList("credentials") : nullptr;
    if (!rows) { PasswordReject("vault-invalid-metadata"); return true; }
    std::vector<RootedStorage::PasswordMetadata> matches; std::vector<std::string> names;
    for (size_t i=0;i<rows->GetSize();++i) {
      auto row=rows->GetDictionary(i); if (!row) continue;
      // One vault read per offer, not one DPAPI/decode transaction per account.
      // Secret lookup revalidates id+revision immediately before committing.
      RootedStorage::PasswordMetadata meta;
      meta.id=row->GetString("id"); meta.revision=row->GetString("revision");
      meta.origin=row->GetString("origin"); meta.url=row->GetString("url"); meta.username=row->GetString("username");
      if (meta.id.empty() || meta.revision.empty() || meta.origin!=state->origin) continue;
      matches.push_back(meta); names.push_back(meta.username);
    }
    if (names.empty()) {
      PasswordReject("suggestion-no-saved-accounts");
      CloseDocumentPopup(browser_id,document,true); SuggestionState(frame,document,field,0);
      if (explicit_offer) MessageBoxW(owner,L"Для этого адреса нет сохранённых аккаунтов. Сохраните пароль после входа или перенесите его в разделе «Импорт». Пароли других сайтов и поддоменов автоматически не раскрываются.",L"ROOTED — Пароли",MB_OK|MB_ICONINFORMATION);
      return true;
    }
    CloseDocumentPopup(browser_id,"",true);
    PopupDocuments()[browser_id]=document;
    const bool shown=RootedPasswordSuggestPopup(browser_id,owner,anchor,state->origin,names,[state,field,matches,get_active](int index) {
      SuggestionState(state->frame,state->document,field,0);
      if (index>=0 && static_cast<size_t>(index)<matches.size()) StartSuggestedFill(state,field,matches[index],get_active);
    });
    SuggestionState(frame,document,field,shown ? static_cast<int>(names.size()) : 0);
    return true;
  }
  if (name==kSaveCancel || name==kSaveRelease) {
    if (args->GetSize()!=1) return true;
    if (name==kSaveCancel) DropSave(browser_id,document);
    else if (!state->Release(GetTickCount64())) DropSave(browser_id,document);
    else ScheduleSaveTimeout(*state,rooted::PasswordSaveFlow::kHandoffGrace);
    return true;
  }
  if (name==kSaveCandidate) {
    if (args->GetSize()!=5 || args->GetType(1)!=VTYPE_STRING || args->GetType(2)!=VTYPE_STRING ||
        args->GetType(3)!=VTYPE_DOUBLE || args->GetType(4)!=VTYPE_STRING || state->candidate) return true;
    const double expires=args->GetDouble(3), now=static_cast<double>(GetTickCount64());
    const std::string action=PasswordURL(args->GetString(4));
    const bool source_ok=state->InNavigation() ? Foreground(owner)&&OwnedBrowser(owner,browser)&&SameBrowser(browser,active) :
        SafeTarget(owner,browser,active,state->origin,state->url,true,state->frame);
    if (!std::isfinite(expires) || expires<=now || expires>now+kSaveLifetime || !source_ok || action.size()>8192 ||
        RootedStorage::PasswordOrigin(action)!=state->origin || !state->Capture(static_cast<ULONGLONG>(now),static_cast<ULONGLONG>(expires),action)) {
      DropSave(browser_id,document); return true;
    }
    state->username.value=args->GetString(1); state->password.value=args->GetString(2);
    if (state->username.value.size()>kSaveUsernameLimit || state->password.value.empty() || state->password.value.size()>kSavePasswordLimit ||
        state->username.value.find('\0')!=std::string::npos || state->password.value.find('\0')!=std::string::npos) {
      DropSave(browser_id,document); return true;
    }
    CloseDocumentPopup(browser_id,"",true);
    PasswordNote("save-candidate-accepted");
    ScheduleSaveTimeout(*state,kSaveLifetime);
    CefPostDelayedTask(TID_UI,base::BindOnce(&OfferLater,state,get_active),500);
    return true;
  }
  if (name==kSaveSubmitted && args->GetSize()==1) OfferDestination(browser,get_active);
  return true;
}

// Manager grants contain no secret, are bound to one active page/site and are
// invalidated by navigation, tab switching, explicit lock and a short expiry.
struct ManagerGrant {
  std::string token, site, url;
  ULONGLONG expires = 0;
};
std::map<int, ManagerGrant>& ManagerGrants() { static std::map<int, ManagerGrant> value; return value; }
std::map<int, unsigned long long>& ManagerEpochs() { static std::map<int, unsigned long long> value; return value; }
std::string PasswordSite(const RootedStorage::PasswordMetadata& meta) {
  if (!meta.origin.empty()) return meta.origin;
  CefURLParts parts;
  if (CefParseURL(meta.url, parts)) {
    const std::string scheme = CefString(&parts.scheme), host = CefString(&parts.host), port = CefString(&parts.port);
    if ((scheme == "http" || scheme == "https") && !host.empty())
      return scheme + "://" + host + (port.empty() ? "" : ":" + port);
  }
  return meta.url.empty() ? "(Без сайта)" : meta.url;
}
bool SiteRows(const std::string& site, CefRefPtr<CefListValue>& selected, std::string& error) {
  std::string json;
  if (!RootedStorage::PasswordsJson("", "", &json, &error)) return false;
  auto value = CefParseJSON(json, JSON_PARSER_RFC);
  auto all = value && value->GetType() == VTYPE_DICTIONARY ? value->GetDictionary()->GetList("credentials") : nullptr;
  if (!all) { error = "Invalid vault metadata."; return false; }
  selected = CefListValue::Create();
  for (size_t i = 0; i < all->GetSize(); ++i) {
    auto row = all->GetDictionary(i);
    if (!row) continue;
    RootedStorage::PasswordMetadata meta;
    meta.url = row->GetString("url"); meta.origin = row->GetString("origin");
    const auto key = PasswordSite(meta);
    if (site.empty() || key == site) {
      auto copy = row->Copy(false); copy->SetString("site", key);
      selected->SetDictionary(selected->GetSize(), copy);
    }
  }
  return true;
}
bool AuthorizedManager(int browser_id, const std::string& token, const std::string& site, const std::string& url) {
  auto it = ManagerGrants().find(browser_id);
  return it != ManagerGrants().end() && !token.empty() && it->second.token == token &&
      it->second.site == site && it->second.url == url && GetTickCount64() < it->second.expires;
}

void RendererReply(CefRefPtr<CefFrame> frame, const char* name, const std::string& token, bool ok) {
  auto reply = CefProcessMessage::Create(name);
  reply->GetArgumentList()->SetString(0, token);
  reply->GetArgumentList()->SetBool(1, ok);
  frame->SendProcessMessage(PID_BROWSER, reply);
}
}  // namespace

bool RootedPasswordManagerQuery(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    CefRefPtr<CefDictionaryValue> request, CefRefPtr<Callback> callback, HWND owner,
    bool source_is_chrome, const std::function<CefRefPtr<CefBrowser>()>& get_active) {
  CEF_REQUIRE_UI_THREAD();
  if (!request) return false;
  const std::string command = request->GetString("cmd");
  if (command.rfind("password", 0) != 0) return false;
  if (!callback) return true;
  if (command == "passwordLock" && browser && frame && frame->IsValid() && frame->IsMain() &&
      SameBrowser(browser,frame->GetBrowser()) && ManagerPage(frame->GetURL())) {
    const int id=browser->GetIdentifier(); ManagerGrants().erase(id); ++ManagerEpochs()[id];
    callback->Success(R"JSON({"locked":true})JSON"); return true;
  }
  const bool chrome_command = command == "passwordMatches" || command == "passwordFill";
  auto active = get_active ? get_active() : nullptr;
  if (source_is_chrome != chrome_command ||
      !SourceAllowed(browser, frame, owner, source_is_chrome, active)) {
    callback->Failure(-3, "Passwords are available only in the active manager page or native fill picker."); return true;
  }
  std::string error, result;
  const int manager_id = browser->GetIdentifier();
  if (command == "passwordLock") {
    ManagerGrants().erase(manager_id); ++ManagerEpochs()[manager_id];
    callback->Success("{\"locked\":true}"); return true;
  }
  if (command == "passwordSites" || command == "passwordList") {
    CefRefPtr<CefListValue> rows;
    if (!SiteRows("", rows, error)) { callback->Failure(-2, error); return true; }
    std::map<std::string, int> counts;
    for (size_t i = 0; i < rows->GetSize(); ++i) ++counts[rows->GetDictionary(i)->GetString("site").ToString()];
    auto sites = CefListValue::Create();
    for (const auto& [site, count] : counts) {
      auto row = CefDictionaryValue::Create(); row->SetString("site", site); row->SetInt("count", count);
      sites->SetDictionary(sites->GetSize(), row);
    }
    auto response = CefDictionaryValue::Create(); response->SetList("sites", sites);
    callback->Success(Json(response)); return true;
  }
  if (command == "passwordUnlockSite") {
    const std::string site = request->GetString("site"), source_url = frame->GetURL();
    if (site.empty() || site.size() > 16384 || !request->GetBool("gesture")) {
      callback->Failure(-3, "Choose a site in the manager."); return true;
    }
    ManagerGrants().erase(manager_id);
    const auto epoch = ++ManagerEpochs()[manager_id];
    RootedVerifyDevice(owner, [browser, frame, owner, get_active, callback, site, source_url, manager_id, epoch]
        (bool verified, const std::string& why) {
      if (!verified) { callback->Failure(why == "cancelled" ? -4 : -2, why); return; }
      if (ManagerEpochs()[manager_id] != epoch || !get_active ||
          !SourceAllowed(browser, frame, owner, false, get_active()) || frame->GetURL().ToString() != source_url) {
        callback->Failure(-3, "The manager page changed during Windows verification."); return;
      }
      CefRefPtr<CefListValue> rows; std::string error;
      if (!SiteRows(site, rows, error)) { callback->Failure(-2, error); return; }
      const auto token = Token();
      if (token.empty()) { callback->Failure(-2, "Windows random generator failed."); return; }
      ManagerGrants()[manager_id] = {token, site, source_url, GetTickCount64() + 60000};
      auto response = CefDictionaryValue::Create(); response->SetList("credentials", rows);
      response->SetString("session", token); response->SetInt("expiresIn", 60);
      callback->Success(Json(response));
    });
    return true;
  }
  if (command == "passwordMatches") {
    auto target = active ? active->GetFocusedFrame() : nullptr;
    if (!target && active) target=active->GetMainFrame();
    const std::string url = target ? target->GetURL().ToString() : "";
    const std::string origin = RootedStorage::PasswordOrigin(url);
    if (!SafeTarget(owner, active, active, origin, url, true, target)) {
      callback->Failure(-3, "Откройте HTTP/HTTPS-вкладку; для HTTPS нужен действительный сертификат."); return true;
    }
    if (!RootedStorage::PasswordsJson("", origin, &result, &error)) callback->Failure(-2, error);
    else {
      auto dictionary = CefParseJSON(result, JSON_PARSER_RFC)->GetDictionary()->Copy(false);
      dictionary->SetString("origin", origin); dictionary->SetString("targetFrame", target->GetIdentifier()); callback->Success(Json(dictionary));
    }
    return true;
  }
  if (command == "passwordAdd" || command == "passwordEdit") {
    if (request->HasKey("password")) request->Remove("password");
    callback->Failure(-3, "Save passwords using the browser's sign-in offer. Manual creation is disabled."); return true;
  }
  if (request->GetType("gesture") != VTYPE_BOOL || !request->GetBool("gesture")) {
    callback->Failure(-3, "Use the password manager's action button."); return true;
  }
  if (command != "passwordRemove" && command != "passwordReveal" && command != "passwordCopy" && command != "passwordFill") {
    callback->Failure(-2, "Unknown password manager action."); return true;
  }
  RootedStorage::PasswordMetadata meta;
  const std::string id = request->GetString("id"), revision = request->GetString("revision");
  if (!RootedStorage::PasswordMetadataById(id, &meta, &error)) { callback->Failure(-2, error); return true; }
  if (revision != meta.revision) { callback->Failure(-2, "This password changed. Reopen the site before using it."); return true; }
  const std::string source_url = frame->GetURL();
  Secret password;
  if (!chrome_command && !AuthorizedManager(manager_id, request->GetString("session"), PasswordSite(meta), source_url)) {
    callback->Failure(-5, "Locked. Verify your Windows account to open this site."); return true;
  }
  auto target_frame = chrome_command && active ? active->GetFocusedFrame() : nullptr;
  if (chrome_command && active && !request->GetString("targetFrame").empty())
    target_frame=active->GetFrameByIdentifier(request->GetString("targetFrame"));
  if (!target_frame && chrome_command && active && request->GetString("targetFrame").empty()) target_frame=active->GetMainFrame();
  const std::string target_url = target_frame ? target_frame->GetURL().ToString() : "";
  if (command == "passwordFill" && !SafeTarget(owner, active, active, meta.origin, target_url, true, target_frame)) {
    callback->Failure(-3, "This login does not match the active site origin (including its scheme and port)."); return true;
  }
  const std::wstring action = command == "passwordFill" ? L"Fill this login into the active site? The site can read filled values. The form will not be submitted by ROOTED." :
      command == "passwordReveal" ? L"Reveal this password on the manager page for 20 seconds?" :
      command == "passwordCopy" ? L"Copy this password to the Windows clipboard? Other local applications can read it. ROOTED clears an unchanged clipboard after 30 seconds." :
      L"Remove this individual login from the active vault? An encrypted import recovery backup, if present, is not changed.";
  if (command == "passwordFill" && !Confirm(owner, action, meta)) { callback->Failure(-4, "Cancelled."); return true; }
  if (!get_active || !SourceAllowed(browser, frame, owner, source_is_chrome, get_active()) || frame->GetURL().ToString() != source_url) {
    callback->Failure(-3, "The active page changed."); return true;
  }
  if (!chrome_command && !AuthorizedManager(manager_id, request->GetString("session"), PasswordSite(meta), source_url)) {
    callback->Failure(-5, "Windows verification expired. Reopen this site."); return true;
  }
  if (command == "passwordRemove") {
    if (!RootedStorage::RemovePassword(id, revision, &error)) callback->Failure(-2, error);
    else callback->Success("{\"removed\":true}");
    return true;
  }
  if (command == "passwordFill") {
    if (!SafeTarget(owner, active, get_active(), meta.origin, target_url, true, target_frame) || Pending().size() >= 8) {
      callback->Failure(-3, "The active site changed or a fill is already pending."); return true;
    }
    const auto token = Token();
    if (token.empty()) { callback->Failure(-2, "Windows random generator failed."); return true; }
    CancelFills(active->GetIdentifier());
    CloseDocumentPopup(active->GetIdentifier(),"",true);
    Pending()[token] = {owner, active, frame, callback, meta, target_url, GetTickCount64() + kFillLifetime, false, "", 0, target_frame};
    active->GetHost()->SetFocus(true);
    auto message = CefProcessMessage::Create(kPrepare);
    auto args = message->GetArgumentList();
    args->SetString(0, token); args->SetString(1, meta.origin); args->SetString(2, target_url);
    args->SetDouble(3, static_cast<double>(GetTickCount64() + kFillLifetime));
    target_frame->SendProcessMessage(PID_RENDERER, message);
    CefPostDelayedTask(TID_UI, base::BindOnce(&FillTimeout, token), kFillLifetime);
    return true;
  }
  if (!RootedStorage::PasswordSecret(id, revision, &password.value, &error)) { callback->Failure(-2, error); return true; }
  if (command == "passwordCopy") {
    if (!CopyPassword(owner, password.value)) callback->Failure(-2, "Windows clipboard is unavailable or this password cannot be copied as text.");
    else callback->Success("{\"copied\":true,\"clearAfterSeconds\":30}");
  } else {
    auto d = CefDictionaryValue::Create(); d->SetString("password", password.value);
    Secret response; response.value = Json(d); callback->Success(response.value);
    d->SetString("password", "");
  }
  return true;
}

bool RootedPasswordManagerBrowserMessage(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    CefProcessId source, CefRefPtr<CefProcessMessage> message, HWND owner,
    const std::function<CefRefPtr<CefBrowser>()>& get_active) {
  CEF_REQUIRE_UI_THREAD();
  if (!message || message->GetName().ToString().rfind("RootedPassword.", 0) != 0) return false;
  if (source != PID_RENDERER || !browser || !browser->IsValid() || !frame) return true;
  // Save IPC from the old frame can arrive after detachment. Its stored private
  // document and frame identity are checked before any candidate is accepted.
  if (SaveBrowserMessage(browser, frame, message, owner, get_active)) return true;
  if (!frame->IsValid()) return true;
  const auto active_browser = get_active ? get_active() : nullptr;
  auto args = message->GetArgumentList();
  const std::string name = message->GetName();
  if (!args || args->GetSize() != (name == kReady ? 4u : 2u) || args->GetType(0) != VTYPE_STRING ||
      args->GetType(1) != VTYPE_BOOL || (name == kReady && args->GetType(2) != VTYPE_BOOL)) return true;
  const std::string token = args->GetString(0);
  auto it = Pending().find(token);
  if (it == Pending().end()) return true;
  const auto state = it->second;
  if (!SameBrowser(state.browser, browser) || !SameBrowser(browser, frame->GetBrowser())) return true;
  if (owner != state.owner || GetTickCount64() > state.expires ||
      (state.document.empty() && (!state.source_frame || !state.source_frame->IsValid() ||
      state.source_frame->GetURL().ToString() != "rooted://app/index.html")) ||
      !state.target_frame || state.target_frame->GetIdentifier()!=frame->GetIdentifier() ||
      !SafeTarget(owner, browser, active_browser, state.meta.origin, state.url, true, state.target_frame)) {
    Finish(token, "Fill cancelled because the active document changed."); return true;
  }
  if (name == kReady && !state.committed) {
    if (!args->GetBool(1)) {
      Finish(token, "Focus a visible password field on the matching HTTPS site and try again.");
      return true;
    }
    Secret secret;
    std::string error;
    const bool needs_password = args->GetBool(2);
    RootedStorage::PasswordMetadata current;
    if (!RootedStorage::PasswordMetadataById(state.meta.id,&current,&error) || current.revision!=state.meta.revision ||
        current.origin!=state.meta.origin || current.username!=state.meta.username) {
      Finish(token, "Сохранённый аккаунт изменился. Откройте список заново."); return true;
    }
    // Username-only steps receive no password at all, not even as an unused
    // renderer argument. Revalidate metadata for both kinds of fill.
    if (needs_password && !RootedStorage::PasswordSecret(state.meta.id, state.meta.revision, &secret.value, &error)) {
      Finish(token, error); return true;
    }
    if (secret.value.find('\0') != std::string::npos || secret.value.size() > kSavePasswordLimit || state.meta.username.size() > kSaveUsernameLimit) {
      Finish(token, "This imported record cannot be filled as a text credential."); return true;
    }
    auto commit = CefProcessMessage::Create(kCommit);
    auto values = commit->GetArgumentList();
    values->SetString(0, token); values->SetString(1, state.meta.username); values->SetString(2, secret.value);
    it->second.committed = true;
    frame->SendProcessMessage(PID_RENDERER, commit);
    return true;
  }
  if (name == kDone && state.committed)
    Finish(token, args->GetBool(1) ? "" : "Fill cancelled: the document, focus, or login form changed.");
  return true;
}

bool RootedPasswordManagerRendererMessage(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    CefProcessId source, CefRefPtr<CefProcessMessage> message) {
  CEF_REQUIRE_RENDERER_THREAD();
  if (!message || message->GetName().ToString().rfind("RootedPassword.", 0) != 0) return false;
  if (source != PID_BROWSER || !browser || !frame || !frame->IsValid()) return true;
  auto args = message->GetArgumentList();
  const std::string name = message->GetName();
  if (name == kRefreshRegistration) {
    if (args && args->GetSize()==0) RefreshSaveContext(browser, frame);
    return true;
  }
  if (name == kRequestSuggestion) {
    if (!args || args->GetSize()!=0) return true;
    if (!RefreshSaveContext(browser, frame)) {
      PasswordReject("explicit-suggestion-no-agent"); return true;
    }
    auto current=frame->GetV8Context();
    for (auto& [document,state] : SaveContexts()) {
      if (state.browser_id!=browser->GetIdentifier() || state.released || !state.verify ||
          !current || !current->IsValid() || !state.context->IsValid() || !state.context->IsSame(current) ||
          RootedStorage::PasswordOrigin(frame->GetURL())!=state.origin || !current->Enter()) continue;
      state.verify->ExecuteFunction(nullptr,{CefV8Value::CreateString("offer")});
      current->Exit(); break;
    }
    return true;
  }
  if (!args || args->GetType(0) != VTYPE_STRING) return true;
  const std::string token = args->GetString(0);
  if (token.size() != 32) return true;
  if (name == kSuggestionState) {
    if (args->GetSize()!=3 || args->GetType(1)!=VTYPE_INT || args->GetType(2)!=VTYPE_INT) return true;
    auto it=SaveContexts().find(token); auto current=frame->GetV8Context();
    if (it!=SaveContexts().end() && !it->second.released && it->second.verify &&
        it->second.browser_id==browser->GetIdentifier() && current && current->IsValid() &&
        it->second.context->IsValid() && it->second.context->IsSame(current) && current->Enter()) {
      it->second.verify->ExecuteFunction(nullptr,{CefV8Value::CreateString("popup"),CefV8Value::CreateInt(args->GetInt(1)),CefV8Value::CreateInt(args->GetInt(2))});
      current->Exit();
    }
    return true;
  }
  if (name == kSaveReset && args->GetSize()==1) {
    auto it=SaveContexts().find(token);
    if (it!=SaveContexts().end() && it->second.browser_id==browser->GetIdentifier() &&
        it->second.frame && it->second.frame->GetIdentifier()==frame->GetIdentifier() &&
        !it->second.released && it->second.verify && it->second.context->IsValid() && it->second.context->Enter()) {
      it->second.attempted=false; it->second.submitted=false; it->second.expires=0;
      it->second.verify->ExecuteFunction(nullptr,{CefV8Value::CreateString("reset")}); it->second.context->Exit();
    }
    return true;
  }
  if (name == kSaveCheck) {
    if (args->GetSize() != 2 || args->GetType(1) != VTYPE_STRING ||
        args->GetString(1).length() != 32) return true;
    const bool ok = CheckSaveContext(browser, frame, token);
    auto reply = CefProcessMessage::Create(kSaveChecked);
    auto values = reply->GetArgumentList();
    values->SetString(0, token); values->SetString(1, args->GetString(1)); values->SetBool(2, ok);
    frame->SendProcessMessage(PID_BROWSER, reply);
    return true;
  }
  if (name == kPrepare) {
    if ((args->GetSize() != 4 && args->GetSize() != 6) || args->GetType(1) != VTYPE_STRING || args->GetType(2) != VTYPE_STRING ||
        args->GetType(3) != VTYPE_DOUBLE || Prepared().size() >= 8) return true;
    const std::string origin = args->GetString(1), url = args->GetString(2);
    const double expires = args->GetDouble(3);
    auto context = frame->GetV8Context();
    bool ok = expires >= static_cast<double>(GetTickCount64()) && expires <= static_cast<double>(GetTickCount64() + kFillLifetime) &&
      context && context->IsValid() && PasswordURLsEqual(frame->GetURL(), url) &&
      !origin.empty() && RootedStorage::PasswordOrigin(url) == origin;
    PreparedFill state{context, origin, url, browser->GetIdentifier(), ok ? static_cast<ULONGLONG>(expires) : 0};
    if (!ok) state.reason = 1;
    if (args->GetSize()==6) {
      if (args->GetType(4)!=VTYPE_STRING || args->GetString(4).length()!=32 || args->GetType(5)!=VTYPE_INT) ok=false;
      else { state.document=args->GetString(4); state.field=args->GetInt(5); }
    }
    if (ok && state.document.empty()) ok = BindPageFill(state);
    if (ok) ok = RunFill(state, "probe", "", "");
    if (!ok && !state.reason) state.reason = 3;
    if (ok) {
      state.needs_password = RunFill(state, "password", "", "");
      if (!state.needs_password) state.reason = 4;
      Prepared()[token] = state;
      CefPostDelayedTask(TID_RENDERER, base::BindOnce(&ForgetPrepared, token), kFillLifetime);
    }
    auto ready = CefProcessMessage::Create(kReady); auto values = ready->GetArgumentList();
    values->SetString(0,token); values->SetBool(1,ok); values->SetBool(2,ok && state.needs_password);
    values->SetInt(3, state.reason);
    frame->SendProcessMessage(PID_BROWSER,ready);
    return true;
  }
  if (name == kCommit) {
    if (args->GetSize() != 3 || args->GetType(1) != VTYPE_STRING || args->GetType(2) != VTYPE_STRING) return true;
    auto it = Prepared().find(token);
    if (it == Prepared().end()) { RendererReply(frame, kDone, token, false); return true; }
    const auto state = it->second;
    Prepared().erase(it);
    auto current = frame->GetV8Context();
    bool ok = state.browser_id == browser->GetIdentifier() && GetTickCount64() <= state.expires &&
      current && current->IsValid() && state.context->IsValid() && state.context->IsSame(current) &&
      PasswordURLsEqual(frame->GetURL(), state.url) && RootedStorage::PasswordOrigin(state.url) == state.origin;
    if (ok) {
      Secret secret; secret.value = args->GetString(2);
      const std::string username = args->GetString(1);
      ok = secret.value.size() <= kSavePasswordLimit && username.size() <= kSaveUsernameLimit &&
          (state.needs_password || secret.value.empty()) && RunFill(state, "fill", username, secret.value);
    }
    RendererReply(frame, kDone, token, ok);
    return true;
  }
  return true;
}

void RootedPasswordManagerRequestSuggestion(HWND owner, CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefBrowser> active, CefRefPtr<CefFrame> requested_frame) {
  CEF_REQUIRE_UI_THREAD();
  auto frame=requested_frame;
  if (!frame && browser && browser->IsValid()) frame=browser->GetFocusedFrame();
  if (!frame && browser && browser->IsValid()) frame=browser->GetMainFrame();
  if (!frame || !frame->IsValid()) return;
  const std::string url=frame->GetURL(), origin=RootedStorage::PasswordOrigin(url);
  if (!SafeTarget(owner,browser,active,origin,url,true,frame)) {
    if (Foreground(owner)) MessageBoxW(owner,L"Заполнение недоступно: проверьте адрес формы, сертификат и активную вкладку.",L"ROOTED — Пароли",MB_OK|MB_ICONINFORMATION);
    return;
  }
  ExplicitOffers()[browser->GetIdentifier()] = {url,GetTickCount64()+5000};
  browser->GetHost()->SetFocus(true);
  frame->SendProcessMessage(PID_RENDERER,CefProcessMessage::Create(kRequestSuggestion));
}

void RootedPasswordManagerRefreshRegistration(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame) {
  CEF_REQUIRE_UI_THREAD();
  if (!browser || !browser->IsValid() || !frame || !frame->IsValid() ||
      RootedStorage::PasswordOrigin(frame->GetURL()).empty()) return;
  frame->SendProcessMessage(PID_RENDERER, CefProcessMessage::Create(kRefreshRegistration));
}

void RootedPasswordManagerContextCreated(CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame, CefRefPtr<CefV8Context> context) {
  CEF_REQUIRE_RENDERER_THREAD();
  if (!browser || !frame || !frame->IsValid() || !context || !context->IsValid()) return;
  if (SaveContexts().size() >= 512) { PasswordReject("registration-capacity-reached"); return; }
  // During OnContextCreated CEF may still report the previous document URL,
  // including rooted://newtab. Let the new context decide eligibility at
  // document-start; activate only once its JS origin agrees with native CEF.
  const std::string url = PasswordURL(frame->GetURL());
  for (const auto& [id, existing] : SaveContexts())
    if (existing.context && existing.context->IsValid() && existing.context->IsSame(context)) return;
  const std::string document = Token();
  if (document.empty() || !context->Enter()) { PasswordReject("registration-context-entry-failed"); return; }
  SaveContext state;
  state.context = context; state.frame = frame; state.url = url; state.browser_id = browser->GetIdentifier();
  SaveContexts()[document] = state;
  // The native save callback is published on the global (window-binding
  // pattern) and the agent IIFE consumes it during Eval. Calling a freshly
  // Eval'd factory via ExecuteFunction with a native-function argument fails
  // at the call boundary, so that path is never used for bootstrap.
  const char kNativeSave[] = "__rnmNativeSave";
  CefRefPtr<CefV8Value> global = context->GetGlobal();
  const bool notifyOk = global && global->SetValue(kNativeSave,
      CefV8Value::CreateFunction(kNativeSave, new SaveHandler(document)),
      V8_PROPERTY_ATTRIBUTE_NONE);
  CefRefPtr<CefV8Value> listener;
  CefRefPtr<CefV8Exception> exception;
  CefRefPtr<CefV8Value> verify;
  bool ok = notifyOk &&
      context->Eval(kPasswordPageAgent, "", 0, listener, exception) && listener && listener->IsFunction();
  if (ok) {
    verify = listener;  // The self-invoking agent returns its dispatch closure.
    SaveContexts()[document].verify = verify;
  }
  if (notifyOk && global && global->IsValid()) global->DeleteValue(kNativeSave);
  context->Exit();
  if (!ok) {
    SaveContexts().erase(document);
    // rooted:// and similar pages are expected to be declined by the agent
    // (it returns an __rnm:ineligible marker string); anything else means the
    // closure itself failed to evaluate and is worth a warning.
    const bool declined = listener && listener->IsString() &&
        listener->GetStringValue().ToString().rfind("__rnm:", 0) == 0;
    if (!declined) {
      // Fixed reason codes only (see PasswordReject): a V8 exception message
      // can carry page-controlled text and must not reach debug.log.
      if (!notifyOk) PasswordReject("registration-notify-failed");
      else if (exception && exception->GetMessage().length()) PasswordReject("registration-eval-exception");
      else PasswordReject("registration-eval-empty");
      PasswordReject("registration-bootstrap-failed");
    } else {
      PasswordReject("registration-page-not-fillable");
    }
    return;
  }
  PasswordNote("registration-agent-installed");
  RefreshSaveContext(browser, frame);
  for (int delay : {100, 500, 1500})
    CefPostDelayedTask(TID_RENDERER, base::BindOnce(&RetrySaveContext, browser, frame, context), delay);
}

void RootedPasswordManagerContextReleased(CefRefPtr<CefV8Context> context) {
  CEF_REQUIRE_RENDERER_THREAD();
  for (auto it = SaveContexts().begin(); it != SaveContexts().end();) {
    if (!it->second.context->IsValid() || (context && it->second.context->IsSame(context))) {
      auto frame = it->second.frame;
      if (frame && frame->IsValid()) SaveSignal(frame, kSaveRelease, it->first);
      it = SaveContexts().erase(it);
    } else ++it;
  }
  for (auto it = Prepared().begin(); it != Prepared().end();) {
    if (!it->second.context->IsValid() || it->second.context->IsSame(context)) it = Prepared().erase(it);
    else ++it;
  }
}

namespace {
void CancelFills(int browser_id) {
  for (auto it = Pending().begin(); it != Pending().end();) {
    if (it->second.browser->GetIdentifier() == browser_id ||
        (it->second.source_frame && it->second.source_frame->IsValid() &&
         it->second.source_frame->GetBrowser()->GetIdentifier() == browser_id)) {
      const auto token = it->first;
      ++it;
      Finish(token, "Fill cancelled because a browser navigated or closed.");
    } else ++it;
  }
}
bool DestinationTarget(const SaveDocument& state, CefRefPtr<CefBrowser> active) {
  return state.live && !state.Expired(GetTickCount64()) && state.candidate &&
      SafeTarget(state.owner,state.browser,active,state.origin,state.destination,true,DocumentFrame(state));
}
void OfferDocument(const std::shared_ptr<SaveDocument>& state,
    const std::function<CefRefPtr<CefBrowser>()>& get_active) {
  auto browser=state->browser;
  if (!state->live || !state->candidate || state->offer_visible || state->Expired(GetTickCount64())) return;
  if (state->InNavigation() && !state->Ready(GetTickCount64())) return;
  auto frame=DocumentFrame(*state);
  const std::string current=frame ? frame->GetURL().ToString() : "";
  auto top=browser->GetMainFrame(); const std::string top_url=top ? top->GetURL().ToString() : "";
  if (!SafeTarget(state->owner,browser,get_active(),state->origin,current,true,frame)) return;
  for (const auto& [token,other] : SaveDocuments())
    if (SameBrowser(other->browser,browser) && other->offer_visible) return;
  std::vector<std::pair<std::string,std::string>> accounts; bool identical=false;
  if (!SaveAccounts(*state,&accounts,&identical) || identical) { DropSave(browser->GetIdentifier(),state->document); return; }
  CloseDocumentPopup(browser->GetIdentifier(),"",true);
  state->offer_visible=true;
  PopupDocuments()[browser->GetIdentifier()]=state->document;
  state->phase=state->InNavigation() ? rooted::PasswordSaveFlow::DestinationConsent : rooted::PasswordSaveFlow::Consent;
  RECT rect{}; GetWindowRect(browser->GetHost()->GetWindowHandle(),&rect);
  const int width=MulDiv(360,GetDpiForWindow(state->owner),96);
  RECT anchor{(std::max)(rect.left,rect.right-width),rect.top,rect.right,rect.top};
  PasswordNote("save-offer-shown");
  RootedPasswordSavePopup(browser->GetIdentifier(),state->owner,anchor,state->origin,state->username.value,
      [state,get_active,offered_url=current,top_url](bool consent,const std::string& username) {
    const int id=state->browser->GetIdentifier();
    auto frame=DocumentFrame(*state),top=state->browser->IsValid() ? state->browser->GetMainFrame() : nullptr;
    const std::string url=frame ? frame->GetURL().ToString() : "";
    if (!consent || !state->live || !top || !PasswordURLsEqual(top->GetURL(),top_url) ||
        !PasswordURLsEqual(url,offered_url) || state->Expired(GetTickCount64()) || username.size()>kSaveUsernameLimit ||
        username.find('\0')!=std::string::npos || !SafeTarget(state->owner,state->browser,get_active(),state->origin,url,true,frame)) {
      DropSave(id,state->document); return;
    }
    state->username.value=username;
    std::vector<std::pair<std::string,std::string>> current_accounts; bool identical=false;
    std::string saved_id,error;
    const bool known=SaveAccounts(*state,&current_accounts,&identical);
    const bool saved=known && (identical || RootedStorage::SavePassword("","",state->url,state->username.value,&state->password.value,&saved_id,&error));
    const HWND owner=state->owner; DropSave(id,state->document);
    if (saved) PasswordNote("save-committed");
    else if (Foreground(owner)) MessageBoxW(owner,L"Не удалось сохранить пароль. Проверьте локальное хранилище в разделе «Пароли».",L"ROOTED",MB_OK|MB_ICONWARNING);
  });
}
void OfferDestination(CefRefPtr<CefBrowser> browser,
    const std::function<CefRefPtr<CefBrowser>()>& get_active) {
  if (!browser || !get_active) return;
  // Copy pointers because deduplication/consent may remove registry entries.
  std::vector<std::shared_ptr<SaveDocument>> candidates;
  for (const auto& [token,state] : SaveDocuments())
    if (SameBrowser(state->browser,browser) && state->candidate) candidates.push_back(state);
  for (const auto& state : candidates) OfferDocument(state,get_active);
}
bool FrameInside(CefRefPtr<CefFrame> child, CefRefPtr<CefFrame> ancestor) {
  if (!child || !ancestor) return false;
  if (ancestor->IsMain()) return true;
  for (int depth=0;child && depth<64;++depth,child=child->GetParent())
    if (child->GetIdentifier()==ancestor->GetIdentifier()) return true;
  return false;
}
void CancelFrameDocuments(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                          const std::string& keep = "") {
  std::vector<std::string> remove;
  for (const auto& [token,state] : SaveDocuments())
    if (token!=keep && SameBrowser(state->browser,browser) && FrameInside(state->frame,frame)) remove.push_back(token);
  for (const auto& token : remove) { NextSaveDocuments().erase(token); DropSave(browser->GetIdentifier(),token); }
}
}

void RootedPasswordManagerBeforeBrowse(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request, bool redirect, HWND owner, CefRefPtr<CefBrowser> active) {
  CEF_REQUIRE_UI_THREAD();
  if (!browser || !frame) return;
  const int id=browser->GetIdentifier();
  if (frame->IsMain()) { ManagerGrants().erase(id); ++ManagerEpochs()[id]; }
  CancelFills(id); ExplicitOffers().erase(id);
  auto state=FrameDocument(browser,frame);
  CancelFrameDocuments(browser,frame,state ? state->document : "");
  if (!state) return;
  const std::string target=request ? PasswordURL(request->GetURL()) : "";
  const bool common=request && state->live && owner==state->owner && Foreground(owner) &&
      OwnedBrowser(owner,browser) && SameBrowser(browser,active) && target.size()<=8192 &&
      RootedStorage::PasswordOrigin(target)==state->origin;
  const auto transition=request ? request->GetTransitionType() : TT_EXPLICIT;
  const bool form_post=(transition & TT_SOURCE_MASK)==TT_FORM_SUBMIT && !(transition & TT_FORWARD_BACK_FLAG);
  const bool source=state->InNavigation() ||
      ((form_post || state->candidate) && SameFrameSlot(frame,state->frame) &&
       SafeTarget(owner,browser,active,state->origin,state->url,true,state->frame));
  if (!common || !source || !state->Navigate(GetTickCount64(),target,request->GetMethod().ToString(),redirect)) {
    NextSaveDocuments().erase(state->document); DropSave(id,state->document); return;
  }
  CloseDocumentPopup(id,state->document);
  state->offer_visible=false; state->suggested_field=0; state->challenge.clear();
  NextSaveDocuments().erase(state->document);
  ScheduleSaveTimeout(*state,state->candidate ? kSaveLifetime : rooted::PasswordSaveFlow::kHandoffGrace);
}
void RootedPasswordManagerLoadFinished(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    int status, const std::function<CefRefPtr<CefBrowser>()>& get_active) {
  CEF_REQUIRE_UI_THREAD();
  if (!browser || !frame) return;
  RootedPasswordManagerRefreshRegistration(browser, frame);
  auto state=FrameDocument(browser,frame);
  if (!state || state->phase!=rooted::PasswordSaveFlow::Navigating) return;
  if (!state->Load(GetTickCount64(),PasswordURL(frame->GetURL()),status)) {
    DropSave(browser->GetIdentifier(),state->document); return;
  }
  state->Stopped(); // This frame finished; an unrelated iframe need not finish.
  OfferDestination(browser,get_active);
}
void RootedPasswordManagerLoadingStopped(CefRefPtr<CefBrowser> browser,
    const std::function<CefRefPtr<CefBrowser>()>& get_active) {
  CEF_REQUIRE_UI_THREAD();
  if (!browser) return;
  for (const auto& [token,state] : SaveDocuments()) if (SameBrowser(state->browser,browser)) state->Stopped();
  OfferDestination(browser,get_active);
}
void RootedPasswordManagerLoadFailed(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    const std::string& url, bool aborted) {
  CEF_REQUIRE_UI_THREAD();
  if (!browser || !frame) return;
  auto state=FrameDocument(browser,frame);
  if (state && state->SupersededAbort(PasswordURL(url),aborted)) return;
  CancelFills(browser->GetIdentifier()); CancelFrameDocuments(browser,frame);
}
void RootedPasswordManagerAddressChanged(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
    const std::string& raw_url) {
  CEF_REQUIRE_UI_THREAD();
  if (!browser || !frame) return;
  const int browser_id=browser->GetIdentifier(); const auto url=PasswordURL(raw_url);
  auto state=FrameDocument(browser,frame);
  if (state) {
    const auto expected=state->InNavigation() ? state->destination : state->url;
    if (!PasswordURLsEqual(expected,url)) {
      if (state->InNavigation() || RootedStorage::PasswordOrigin(url)!=state->origin) {
        PasswordReject("navigation-invalidated-document");
        CancelFills(browser_id); CancelFrameDocuments(browser,frame); return;
      }
      CancelFills(browser_id); ExplicitOffers().erase(browser_id); CloseDocumentPopup(browser_id);
      state->suggested_field=0; state->offer_visible=false; state->url=url;
    }
  }
  for (const auto& [token,fill] : Pending())
    if (SameBrowser(fill.browser,browser) && fill.target_frame && SameFrameSlot(fill.target_frame,frame) &&
        !PasswordURLsEqual(fill.url,url)) { CancelFills(browser_id); break; }
}

void RootedPasswordManagerCancelForBrowser(int browser_id) {
  CEF_REQUIRE_UI_THREAD();
  ExplicitOffers().erase(browser_id);
  ManagerGrants().erase(browser_id); ++ManagerEpochs()[browser_id];
  CloseDocumentPopup(browser_id);
  for (auto next=NextSaveDocuments().begin();next!=NextSaveDocuments().end();)
    if (next->second->browser->GetIdentifier()==browser_id) next=NextSaveDocuments().erase(next); else ++next;
  std::vector<std::string> remove;
  for (const auto& [token,state] : SaveDocuments()) if (state->browser->GetIdentifier()==browser_id) remove.push_back(token);
  for (const auto& token : remove) DropSave(browser_id,token);
  CancelFills(browser_id);
}
