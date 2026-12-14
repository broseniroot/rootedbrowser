// Browser side of the H.264/AAC compatibility path — see codec_bridge.h and
// docs/MEDIA-CODECS-PLAN.md §9 step 6.
//
// rooted_codec_host.exe parses MP4 from arbitrary websites outside the
// Chromium sandbox, so it is started like a sandboxed child:
//  - restricted token (DISABLE_MAX_PRIVILEGE) at low integrity (S-1-16-4096);
//  - Job Object: 1.5 GB per process, one active process (no children),
//    kill on job close / unhandled exception, UI restrictions;
//  - working directory: %TEMP% (it never touches the profile);
//  - a private pipe \\.\pipe\rooted-codec-<pid>-<128 random bits>: DACL =
//    current user only, low-integrity no-write-up label so the low host can
//    open it, PIPE_REJECT_REMOTE_CLIENTS, one instance.
// One host per browser process, started at the first session, stopped after
// 60 s without sessions. A crash fails every in-flight request with
// "host-crashed" (the page shim reopens its sessions); more than 3 crashes a
// minute switch the feature off until ROOTED restarts (codec.log says why).
#ifndef _CRT_RAND_S
#define _CRT_RAND_S
#endif
#include <stdlib.h>

#include "codec_bridge.h"

#include <windows.h>
#include <sddl.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <tuple>
#include <vector>

#include "codec/codec_host_ipc.h"
#include "codec/pipe_io_win.h"
#include "codec_messages.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_helpers.h"
#include "scheme.h"
#include "storage.h"

namespace {

using rooted_codec::MsgHeader;
using rooted_codec::MsgType;
namespace ipc = rooted_codec_ipc;

constexpr size_t kMaxSessionsPerBrowser = 8;  // = kMaxSessionsPerContext in the renderer; in auto mode every frame of the tab shares it
constexpr size_t kMaxPendingPerBrowser = 16;
constexpr int64_t kIdleShutdownMs = 60000;
constexpr int64_t kProbeDelayMs = 5000;
constexpr int64_t kSelfTestIntervalMs = 5000;
constexpr DWORD kConnectTimeoutMs = 10000;
constexpr size_t kMaxCrashesPerMinute = 3;
constexpr SIZE_T kHostMemoryLimit = SIZE_T(1536) << 20;
constexpr char kProvisionalCaps[] = "h264,aac";

class FnTask : public CefTask {
 public:
  explicit FnTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override {
    if (fn_) fn_();
  }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FnTask);
};
void PostUi(std::function<void()> fn, int64_t delay_ms = 0) {
  if (delay_ms > 0)
    CefPostDelayedTask(TID_UI, new FnTask(std::move(fn)), delay_ms);
  else
    CefPostTask(TID_UI, new FnTask(std::move(fn)));
}

// ---------------------------------------------------------------------------
// codec.log in the profile (rotates at 1 MB). Fixed messages and numbers only:
// nothing page-controlled is written.
std::mutex g_log_mutex;
void Log(const std::string& line) {
  const std::wstring dir = RootedStorage::DataDir();
  if (dir.empty()) return;
  std::lock_guard<std::mutex> lock(g_log_mutex);
  std::error_code ec;
  const std::filesystem::path path = std::filesystem::path(dir) / L"codec.log";
  if (std::filesystem::exists(path, ec) && std::filesystem::file_size(path, ec) > (1u << 20)) {
    auto old = path;
    old += L".1";
    std::filesystem::remove(old, ec);
    std::filesystem::rename(path, old, ec);
  }
  std::ofstream out(path, std::ios::binary | std::ios::app);
  if (!out) return;
  SYSTEMTIME t;
  GetLocalTime(&t);
  char stamp[32];
  std::snprintf(stamp, sizeof(stamp), "%04u-%02u-%02u %02u:%02u:%02u ", t.wYear, t.wMonth,
                t.wDay, t.wHour, t.wMinute, t.wSecond);
  out << stamp << line << "\r\n";
}

int64_t NowMs() { return int64_t(GetTickCount64()); }

std::wstring QuoteArg(const std::wstring& value) {
  std::wstring out = L"\"";
  for (wchar_t c : value) {
    if (c == L'"') out += L'\\';
    out += c;
  }
  return out + L"\"";
}

std::wstring HostExe() { return ExeDirW() + L"\\rooted_codec_host.exe"; }
bool HostExeExists() {
  const DWORD attributes = GetFileAttributesW(HostExe().c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

// Value of a flat "key":"value" pair in the host's probe JSON (escapes kept
// minimal: the host writes \" and \\ only).
std::string JsonString(const std::string& json, const char* key) {
  const std::string needle = std::string("\"") + key + "\":\"";
  size_t pos = json.find(needle);
  if (pos == std::string::npos) return std::string();
  std::string out;
  for (pos += needle.size(); pos < json.size() && json[pos] != '"'; ++pos) {
    if (json[pos] == '\\' && pos + 1 < json.size()) ++pos;
    out += json[pos];
  }
  return out.size() > 200 ? out.substr(0, 200) : out;
}

bool FeatureEnabled() { return RootedStorage::Setting("codecCompat") != "0"; }
// Settings «Аппаратное декодирование» (codecGpu, default on): read at every
// host start, so it applies once the host restarts (idle stop / ROOTED restart).
bool GpuDecodeEnabled() { return RootedStorage::Setting("codecGpu") != "0"; }
// «Автоматически на всех сайтах» (codecAuto, default on): "*" for the shim,
// which then works on every site except ExcludeSetting().
bool AutoSites() { return RootedStorage::Setting("codecAuto") != "0"; }
std::string SitesSetting() {
  if (AutoSites()) return "*";
  const std::string value = RootedStorage::Setting("codecSites");
  return value.empty() ? std::string(kRootedCodecDefaultSites) : value;
}
std::string ExcludeSetting() {
  const std::string value = RootedStorage::Setting("codecExclude");
  if (value == "none") return std::string();
  return value.empty() || !RootedCodecValidExclude(value) ? std::string(kRootedCodecDefaultExclude) : value;
}

std::string Lower(std::string s) {
  for (char& c : s)
    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
  return s;
}

// Host of an http(s) URL, lower case; empty for anything else.
std::string HttpHost(const std::string& url) {
  const std::string lower = Lower(url);
  size_t start = 0;
  if (lower.rfind("https://", 0) == 0) start = 8;
  else if (lower.rfind("http://", 0) == 0) start = 7;
  else return std::string();
  size_t end = lower.find_first_of("/?#", start);
  std::string authority = lower.substr(start, end == std::string::npos ? std::string::npos : end - start);
  const size_t at = authority.rfind('@');
  if (at != std::string::npos) authority = authority.substr(at + 1);
  if (!authority.empty() && authority[0] == '[') return std::string();  // IPv6 literal
  const size_t colon = authority.find(':');
  if (colon != std::string::npos) authority.resize(colon);
  while (!authority.empty() && authority.back() == '.') authority.pop_back();
  return authority;
}

bool HostAllowed(const std::string& host, const std::string& sites) {
  if (host.empty()) return false;
  size_t pos = 0;
  while (pos <= sites.size()) {
    size_t comma = sites.find(',', pos);
    if (comma == std::string::npos) comma = sites.size();
    const std::string site = sites.substr(pos, comma - pos);
    if (!site.empty() && (host == site || (host.size() > site.size() &&
                                           host.compare(host.size() - site.size(), site.size(), site) == 0 &&
                                           host[host.size() - site.size() - 1] == '.')))
      return true;
    pos = comma + 1;
  }
  return false;
}

// Same rule as the shim (codec-shim.js eligible()): the frame's own host and
// the tab's top-level host, so a player embedded from another domain follows
// the site of the tab. «Автоматически на всех сайтах» (sites "*") = every
// http(s) site except ExcludeSetting(); otherwise only the listed sites.
// 8.9.10.8 compared the host against the literal "*" here, which never
// matched: every open/append was refused with "disabled: site" and the video
// stopped after the first frame.
bool SiteAllowed(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame) {
  const std::string host = HttpHost(frame->GetURL().ToString());
  if (host.empty()) return false;
  std::string top;
  if (CefRefPtr<CefFrame> main = browser->GetMainFrame()) top = HttpHost(main->GetURL().ToString());
  if (top.empty()) top = host;
  const auto listed = [&](const std::string& sites) {
    return HostAllowed(host, sites) || HostAllowed(top, sites);
  };
  if (AutoSites()) return !listed(ExcludeSetting());
  return listed(SitesSetting());
}

std::string RandomHex128() {
  std::string out;
  char buf[9];
  for (int i = 0; i < 4; ++i) {
    unsigned int v = 0;
    if (rand_s(&v) != 0) return std::string();
    std::snprintf(buf, sizeof(buf), "%08x", v);
    out += buf;
  }
  return out;
}

std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

// "D:P(A;;GA;;;<user>)S:(ML;;NW;;;LW)": only the current user, and a low
// mandatory label so the low-integrity host may open it for writing.
bool PipeSecurity(PSECURITY_DESCRIPTOR* sd) {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
  DWORD size = 0;
  GetTokenInformation(token, TokenUser, nullptr, 0, &size);
  std::vector<uint8_t> buffer(size ? size : 1);
  bool ok = size && GetTokenInformation(token, TokenUser, buffer.data(), size, &size);
  CloseHandle(token);
  if (!ok) return false;
  LPWSTR sid = nullptr;
  if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &sid))
    return false;
  const std::wstring sddl = std::wstring(L"D:P(A;;GA;;;") + sid + L")S:(ML;;NW;;;LW)";
  LocalFree(sid);
  return ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, sd,
                                                              nullptr) != FALSE;
}

// Restricted, low-integrity, suspended child inside a locked-down job.
bool LaunchRestricted(const std::wstring& command, HANDLE* process, HANDLE* job,
                      std::string* error) {
  HANDLE token = nullptr, restricted = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(),
                        TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY | TOKEN_ADJUST_DEFAULT,
                        &token)) {
    *error = "OpenProcessToken " + std::to_string(GetLastError());
    return false;
  }
  const BOOL restricted_ok = CreateRestrictedToken(token, DISABLE_MAX_PRIVILEGE, 0, nullptr, 0,
                                                   nullptr, 0, nullptr, &restricted);
  CloseHandle(token);
  if (!restricted_ok) {
    *error = "CreateRestrictedToken " + std::to_string(GetLastError());
    return false;
  }
  PSID low = nullptr;
  bool ok = ConvertStringSidToSidW(L"S-1-16-4096", &low) != FALSE;
  if (ok) {
    TOKEN_MANDATORY_LABEL label{};
    label.Label.Attributes = SE_GROUP_INTEGRITY;
    label.Label.Sid = low;
    ok = SetTokenInformation(restricted, TokenIntegrityLevel, &label,
                             DWORD(sizeof(label) + GetLengthSid(low))) != FALSE;
    LocalFree(low);
  }
  if (!ok) {
    *error = "low integrity " + std::to_string(GetLastError());
    CloseHandle(restricted);
    return false;
  }
  wchar_t temp[MAX_PATH + 1] = {};
  const DWORD temp_len = GetTempPathW(MAX_PATH, temp);
  std::vector<wchar_t> mutable_command(command.begin(), command.end());
  mutable_command.push_back(L'\0');
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION info{};
  const std::wstring exe = HostExe();
  ok = CreateProcessAsUserW(restricted, exe.c_str(), mutable_command.data(), nullptr, nullptr,
                            FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr,
                            temp_len ? temp : nullptr, &startup, &info) != FALSE;
  CloseHandle(restricted);
  if (!ok) {
    *error = "CreateProcessAsUser " + std::to_string(GetLastError());
    return false;
  }
  HANDLE new_job = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags =
      JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS |
      JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
  limits.BasicLimitInformation.ActiveProcessLimit = 1;
  limits.ProcessMemoryLimit = kHostMemoryLimit;
  JOBOBJECT_BASIC_UI_RESTRICTIONS ui{};
  ui.UIRestrictionsClass = JOB_OBJECT_UILIMIT_DESKTOP | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS |
                           JOB_OBJECT_UILIMIT_EXITWINDOWS | JOB_OBJECT_UILIMIT_GLOBALATOMS |
                           JOB_OBJECT_UILIMIT_HANDLES | JOB_OBJECT_UILIMIT_READCLIPBOARD |
                           JOB_OBJECT_UILIMIT_WRITECLIPBOARD |
                           JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS;
  ok = new_job &&
       SetInformationJobObject(new_job, JobObjectExtendedLimitInformation, &limits,
                               sizeof(limits)) &&
       SetInformationJobObject(new_job, JobObjectBasicUIRestrictions, &ui, sizeof(ui)) &&
       AssignProcessToJobObject(new_job, info.hProcess) &&
       ResumeThread(info.hThread) != DWORD(-1);
  CloseHandle(info.hThread);
  if (!ok) {
    *error = "job " + std::to_string(GetLastError());
    TerminateProcess(info.hProcess, 0xC0DE);
    CloseHandle(info.hProcess);
    if (new_job) CloseHandle(new_job);
    return false;
  }
  *process = info.hProcess;
  *job = new_job;
  return true;
}

// ---------------------------------------------------------------------------
// One connection to one host process. Shared with its threads; the handles
// are closed when the last thread lets go.
struct Connection {
  uint64_t generation = 0;
  HANDLE pipe = INVALID_HANDLE_VALUE;
  HANDLE process = nullptr;
  HANDLE stop = nullptr;  // manual reset: cancels all waits
  std::mutex mu;
  std::condition_variable cv;
  std::deque<std::vector<uint8_t>> out;
  bool connected = false;
  bool closing = false;
  ~Connection() {
    if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);
    if (process) CloseHandle(process);
    if (stop) CloseHandle(stop);
  }
};

void ReaderThread(std::shared_ptr<Connection> c);
void WriterThread(std::shared_ptr<Connection> c);
void WatchdogThread(std::shared_ptr<Connection> c, HANDLE process);

struct PendingRequest {
  int browser_id = 0;  // -1: internal (probe)
  std::string frame_id;
  uint32_t renderer_request = 0;
  uint32_t renderer_session = 0;
  uint32_t op = 0;
};

using SessionKey = std::tuple<int, std::string, uint32_t>;  // browser, frame, page session

class Bridge {
 public:
  static Bridge& Get() {
    static Bridge* bridge = new Bridge();  // never destroyed: threads may outlive exit
    return *bridge;
  }

  bool available() const { return !disabled_ && FeatureEnabled() && HostExeExists(); }

  void HandleRequest(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                     ipc::CodecMessage& m) {
    const int browser_id = browser->GetIdentifier();
    const std::string frame_id = frame->GetIdentifier().ToString();
    auto fail = [&](const std::string& reason) {
      Reply(frame, ipc::kError, m.request_id, m.session, reason.data(), reason.size());
    };
    if (m.op == ipc::kClose) {
      CloseSession(SessionKey(browser_id, frame_id, m.session));
      return;
    }
    if (!available()) return fail(disabled_ ? "disabled: host keeps crashing" : "disabled");
    if (!SiteAllowed(browser, frame)) return fail("disabled: site");
    size_t pending_here = 0;
    for (const auto& [id, p] : pending_) pending_here += p.browser_id == browser_id;
    if (pending_here >= kMaxPendingPerBrowser) return fail("limit: requests");
    browsers_[browser_id] = browser;

    uint32_t host_session = 0;
    std::vector<uint8_t> payload;
    MsgType type;
    const SessionKey key(browser_id, frame_id, m.session);
    switch (m.op) {
      case ipc::kOpen: {
        if (sessions_.count(key)) return fail("session exists");
        size_t here = 0;
        for (const auto& [k, s] : sessions_) here += std::get<0>(k) == browser_id;
        if (here >= kMaxSessionsPerBrowser) return fail("limit: sessions");
        host_session = ++next_session_;
        if (!host_session) host_session = ++next_session_;
        sessions_[key] = host_session;
        if (m.size) payload.push_back(m.data[0] & 1);
        type = MsgType::kOpen;
        break;
      }
      case ipc::kAppend:
      case ipc::kReset:
      case ipc::kEndOfStream: {
        auto it = sessions_.find(key);
        if (it == sessions_.end()) return fail("no such session");
        if (m.size > ipc::kMaxAppendBytes) return fail("limit: append size");
        host_session = it->second;
        if (m.op == ipc::kAppend) payload.assign(m.data, m.data + m.size);
        type = MsgType(m.op);
        break;
      }
      case ipc::kSelfTest: {
        int64_t& last = last_selftest_[browser_id];
        if (last && NowMs() - last < kSelfTestIntervalMs) return fail("limit: self-test interval");
        last = NowMs();
        type = MsgType::kSelfTest;
        break;
      }
      default:
        return fail("bad request");
    }
    PendingRequest pending;
    pending.browser_id = browser_id;
    pending.frame_id = frame_id;
    pending.renderer_request = m.request_id;
    pending.renderer_session = m.session;
    pending.op = m.op;
    std::string error;
    const uint32_t request = ++next_request_;
    if (!Send(type, host_session, request, std::move(payload), &error)) {
      if (m.op == ipc::kOpen) sessions_.erase(key);
      Log("host unavailable: " + error);
      return fail("host-unavailable");
    }
    pending_[request] = pending;
  }

  void CloseSession(const SessionKey& key) {
    auto it = sessions_.find(key);
    if (it == sessions_.end()) return;
    const uint32_t host_session = it->second;
    sessions_.erase(it);
    std::string ignored;
    if (conn_) Send(MsgType::kClose, host_session, 0, {}, &ignored);
    ScheduleIdleCheck();
  }

  void BrowserGone(int browser_id) {
    std::vector<SessionKey> keys;
    for (const auto& [k, s] : sessions_)
      if (std::get<0>(k) == browser_id) keys.push_back(k);
    for (const auto& k : keys) CloseSession(k);
    for (auto it = pending_.begin(); it != pending_.end();)
      it = it->second.browser_id == browser_id ? pending_.erase(it) : std::next(it);
    browsers_.erase(browser_id);
    last_selftest_.erase(browser_id);
  }

  void Probe() {
    if (!available()) return;
    PendingRequest pending;
    pending.browser_id = -1;
    pending.op = uint32_t(MsgType::kProbe);
    std::string error;
    const uint32_t request = ++next_request_;
    if (!Send(MsgType::kProbe, 0, request, {}, &error)) {
      Log("probe: host unavailable: " + error);
      return;
    }
    pending_[request] = pending;
    ScheduleIdleCheck();
  }

  // ---- from the pipe threads (posted to UI) ----
  void OnHostMessage(uint64_t generation, MsgHeader header, std::vector<uint8_t> payload) {
    if (!conn_ || conn_->generation != generation || header.request_id == 0) return;
    auto it = pending_.find(header.request_id);
    if (it == pending_.end()) return;
    const PendingRequest pending = it->second;
    pending_.erase(it);
    const bool ok = header.type == uint32_t(MsgType::kOk);
    if (!ok && pending.op == ipc::kOpen)
      sessions_.erase(SessionKey(pending.browser_id, pending.frame_id, pending.renderer_session));
    if (sessions_.empty()) ScheduleIdleCheck();
    if (pending.browser_id < 0) return OnProbeReply(ok, payload);
    auto browser = browsers_.find(pending.browser_id);
    if (browser == browsers_.end() || !browser->second->IsValid()) return;
    auto frame = browser->second->GetFrameByIdentifier(pending.frame_id);
    if (!frame || !frame->IsValid()) return;
    Reply(frame, ok ? ipc::kOk : ipc::kError, pending.renderer_request, pending.renderer_session,
          payload.data(), payload.size());
  }

  void OnHostGone(uint64_t generation, bool process_exited, DWORD exit_code) {
    if (!conn_ || conn_->generation != generation) return;
    const bool expected = stopping_;
    Disconnect();
    if (expected) return;
    Log(std::string("host ") + (process_exited ? "exited, code " : "disconnected, code ") +
        std::to_string(exit_code) + ", sessions " + std::to_string(sessions_.size()));
    const int64_t now = NowMs();
    crashes_.push_back(now);
    while (!crashes_.empty() && now - crashes_.front() > 60000) crashes_.pop_front();
    if (crashes_.size() > kMaxCrashesPerMinute && !disabled_) {
      disabled_ = true;
      Log("more than 3 host crashes in a minute: H.264/AAC compatibility is off until restart");
    }
    // Every in-flight request fails; the shim reopens its sessions.
    std::map<uint32_t, PendingRequest> pending;
    pending.swap(pending_);
    sessions_.clear();
    static const char kCrashed[] = "host-crashed";
    for (const auto& [id, p] : pending) {
      if (p.browser_id < 0) continue;
      auto browser = browsers_.find(p.browser_id);
      if (browser == browsers_.end() || !browser->second->IsValid()) continue;
      auto frame = browser->second->GetFrameByIdentifier(p.frame_id);
      if (frame && frame->IsValid())
        Reply(frame, ipc::kError, p.renderer_request, p.renderer_session, kCrashed,
              sizeof(kCrashed) - 1);
    }
  }

 private:
  Bridge() = default;

  static void Reply(CefRefPtr<CefFrame> frame, uint32_t op, uint32_t request, uint32_t session,
                    const void* data, size_t size) {
    frame->SendProcessMessage(
        PID_RENDERER, ipc::BuildCodecMessage(ipc::kCodecReply, op, request, session, data, size));
  }

  void OnProbeReply(bool ok, const std::vector<uint8_t>& payload) {
    if (!ok) return;
    const std::string json(payload.begin(), payload.end());
    std::string caps;
    for (const char* codec : {"h264", "aac", "hevc", "ac3", "eac3"}) {
      if (json.find(std::string("\"") + codec + "\":true") != std::string::npos)
        caps += (caps.empty() ? "" : ",") + std::string(codec);
    }
    if (caps.empty()) caps = "none";  // e.g. Windows N without Media Feature Pack
    const std::string gpu = JsonString(json, "gpu"), note = JsonString(json, "gpuNote");
    Log(gpu.empty() ? "video decoding: CPU (" + (note.empty() ? std::string("GPU unavailable") : note) + ")"
                    : "video decoding: GPU (" + gpu + "), CPU fallback on errors");
    if (caps != RootedStorage::Setting("codecCaps")) {
      RootedStorage::SetSetting("codecCaps", caps);
      Log("decoders: " + caps + " (applies to pages opened after restart)");
    }
  }

  bool Send(MsgType type, uint32_t session, uint32_t request, std::vector<uint8_t> payload,
            std::string* error) {
    if (!conn_ && !Start(error)) return false;
    MsgHeader h;
    h.type = uint32_t(type);
    h.session = session;
    h.request_id = request;
    h.length = uint32_t(payload.size());
    std::vector<uint8_t> frame(rooted_codec::kMsgHeaderSize + payload.size());
    rooted_codec::EncodeHeader(h, frame.data());
    if (!payload.empty())
      std::copy(payload.begin(), payload.end(), frame.begin() + rooted_codec::kMsgHeaderSize);
    {
      std::lock_guard<std::mutex> lock(conn_->mu);
      conn_->out.push_back(std::move(frame));
    }
    conn_->cv.notify_all();
    return true;
  }

  bool Start(std::string* error) {
    if (disabled_) {
      *error = "disabled after crashes";
      return false;
    }
    const std::string random = RandomHex128();
    if (random.empty()) {
      *error = "rand_s";
      return false;
    }
    const std::string name =
        "\\\\.\\pipe\\rooted-codec-" + std::to_string(GetCurrentProcessId()) + "-" + random;
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!PipeSecurity(&sd)) {
      *error = "pipe security " + std::to_string(GetLastError());
      return false;
    }
    SECURITY_ATTRIBUTES sa{sizeof(sa), sd, FALSE};
    HANDLE pipe = CreateNamedPipeW(
        Widen(name).c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 1 << 20,
        1 << 20, 0, &sa);
    LocalFree(sd);
    if (pipe == INVALID_HANDLE_VALUE) {
      *error = "CreateNamedPipe " + std::to_string(GetLastError());
      return false;
    }
    HANDLE process = nullptr, job = nullptr;
    const bool gpu = GpuDecodeEnabled();
    const std::wstring command =
        QuoteArg(HostExe()) + L" --pipe " + Widen(name) + (gpu ? L"" : L" --no-gpu");
    if (!LaunchRestricted(command, &process, &job, error)) {
      CloseHandle(pipe);
      return false;
    }
    auto c = std::make_shared<Connection>();
    c->generation = ++generation_;
    c->pipe = pipe;
    c->process = process;
    c->stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE watched = nullptr;
    if (!c->stop || !DuplicateHandle(GetCurrentProcess(), process, GetCurrentProcess(), &watched,
                                     SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, 0)) {
      *error = "watchdog handle";
      CloseHandle(job);  // kills the host
      return false;
    }
    try {
      std::thread(ReaderThread, c).detach();
      std::thread(WriterThread, c).detach();
      std::thread(WatchdogThread, c, watched).detach();
    } catch (...) {
      *error = "threads";
      SetEvent(c->stop);
      CloseHandle(job);
      return false;
    }
    conn_ = c;
    job_ = job;
    stopping_ = false;
    Log(gpu ? "host started" : "host started (GPU decoding off in settings)");
    return true;
  }

  void Disconnect() {
    if (!conn_) return;
    {
      std::lock_guard<std::mutex> lock(conn_->mu);
      conn_->closing = true;
    }
    conn_->cv.notify_all();
    SetEvent(conn_->stop);
    if (job_) CloseHandle(job_);  // KILL_ON_JOB_CLOSE
    job_ = nullptr;
    conn_.reset();
  }

  void ScheduleIdleCheck() {
    if (!sessions_.empty() || !conn_) return;
    const uint64_t generation = conn_->generation;
    const uint64_t token = ++idle_token_;
    PostUi(
        [generation, token] {
          Bridge& b = Bridge::Get();
          if (b.idle_token_ != token || !b.conn_ || b.conn_->generation != generation ||
              !b.sessions_.empty() || !b.pending_.empty())
            return;
          b.stopping_ = true;
          b.Disconnect();
          Log("host stopped (idle)");
        },
        kIdleShutdownMs);
  }

  std::shared_ptr<Connection> conn_;
  HANDLE job_ = nullptr;
  uint64_t generation_ = 0;
  uint64_t idle_token_ = 0;
  bool stopping_ = false;
  bool disabled_ = false;
  uint32_t next_session_ = 0;
  uint32_t next_request_ = 0;
  std::deque<int64_t> crashes_;
  std::map<SessionKey, uint32_t> sessions_;
  std::map<uint32_t, PendingRequest> pending_;
  std::map<int, CefRefPtr<CefBrowser>> browsers_;
  std::map<int, int64_t> last_selftest_;
};

void ReaderThread(std::shared_ptr<Connection> c) {
  OVERLAPPED ov{};
  ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  bool connected = false;
  if (ov.hEvent) {
    if (ConnectNamedPipe(c->pipe, &ov)) {
      connected = true;
    } else if (GetLastError() == ERROR_PIPE_CONNECTED) {
      connected = true;
    } else if (GetLastError() == ERROR_IO_PENDING) {
      HANDLE waits[3] = {ov.hEvent, c->stop, c->process};
      if (WaitForMultipleObjects(3, waits, FALSE, kConnectTimeoutMs) == WAIT_OBJECT_0) {
        DWORD ignored = 0;
        connected = GetOverlappedResult(c->pipe, &ov, &ignored, FALSE) != FALSE;
      } else {
        CancelIoEx(c->pipe, &ov);
        DWORD ignored = 0;
        GetOverlappedResult(c->pipe, &ov, &ignored, TRUE);
      }
    }
    CloseHandle(ov.hEvent);
  }
  {
    std::lock_guard<std::mutex> lock(c->mu);
    c->connected = connected;
  }
  c->cv.notify_all();
  const uint64_t generation = c->generation;
  while (connected) {
    uint8_t head[rooted_codec::kMsgHeaderSize];
    if (!rooted_codec::PipeReadAll(c->pipe, head, sizeof(head), c->stop)) break;
    MsgHeader h = rooted_codec::DecodeHeader(head);
    if (h.length > rooted_codec::kMaxMsgPayload) break;
    std::vector<uint8_t> payload(h.length);
    if (h.length && !rooted_codec::PipeReadAll(c->pipe, payload.data(), payload.size(), c->stop))
      break;
    auto shared = std::make_shared<std::vector<uint8_t>>(std::move(payload));
    PostUi([generation, h, shared] {
      Bridge::Get().OnHostMessage(generation, h, std::move(*shared));
    });
  }
  PostUi([generation] { Bridge::Get().OnHostGone(generation, false, 0); });
}

void WriterThread(std::shared_ptr<Connection> c) {
  for (;;) {
    std::vector<uint8_t> frame;
    {
      std::unique_lock<std::mutex> lock(c->mu);
      c->cv.wait(lock, [&] { return c->closing || (c->connected && !c->out.empty()); });
      if (c->closing) return;
      frame = std::move(c->out.front());
      c->out.pop_front();
    }
    if (!rooted_codec::PipeWriteAll(c->pipe, frame.data(), frame.size(), c->stop)) {
      SetEvent(c->stop);  // the reader reports the disconnect
      return;
    }
  }
}

void WatchdogThread(std::shared_ptr<Connection> c, HANDLE process) {
  HANDLE waits[2] = {process, c->stop};
  const DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
  DWORD exit_code = 0;
  if (w == WAIT_OBJECT_0) GetExitCodeProcess(process, &exit_code);
  CloseHandle(process);
  if (w != WAIT_OBJECT_0) return;
  const uint64_t generation = c->generation;
  PostUi([generation, exit_code] { Bridge::Get().OnHostGone(generation, true, exit_code); });
}

bool ValidList(const std::string& value, size_t max_items, bool (*valid_item)(const std::string&)) {
  if (value.size() > 4096) return false;
  size_t pos = 0, items = 0;
  while (pos <= value.size()) {
    size_t comma = value.find(',', pos);
    if (comma == std::string::npos) comma = value.size();
    const std::string item = value.substr(pos, comma - pos);
    if (!valid_item(item) || ++items > max_items) return false;
    pos = comma + 1;
  }
  return true;
}

bool ValidSite(const std::string& site) {
  if (site.empty() || site.size() > 253 || site.front() == '.' || site.back() == '.' ||
      site.find('.') == std::string::npos || site.find("..") != std::string::npos)
    return false;
  for (char c : site)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.')) return false;
  return true;
}

bool ValidCap(const std::string& cap) {
  return cap == "h264" || cap == "aac" || cap == "hevc" || cap == "ac3" || cap == "eac3";
}

}  // namespace

bool RootedCodecValidSites(const std::string& value) {
  return value.empty() || ValidList(value, 64, &ValidSite);
}

bool RootedCodecValidExclude(const std::string& value) {
  return value == "none" || ValidList(value, 64, &ValidSite);
}

bool RootedCodecValidCaps(const std::string& value) {
  return value == "none" || ValidList(value, 5, &ValidCap);
}

void RootedCodecInitialize() {
  CEF_REQUIRE_UI_THREAD();
  // Runs inside CefInitialize, before RootedStorage::SetDataDir(): no
  // settings reads here, the delayed probe checks them.
  PostUi([] {
    if (FeatureEnabled() && HostExeExists()) Bridge::Get().Probe();
  }, kProbeDelayMs);
}

void RootedCodecPrepareChildCommand(CefRefPtr<CefCommandLine> command) {
  if (!command || command->GetSwitchValue("type").ToString() != "renderer") return;
  if (!Bridge::Get().available()) return;
  std::string caps = RootedStorage::Setting("codecCaps");
  if (caps == "none") return;
  if (caps.empty() || !RootedCodecValidCaps(caps)) caps = kProvisionalCaps;
  command->AppendSwitchWithValue("rooted-codec-sites", SitesSetting());
  if (AutoSites()) command->AppendSwitchWithValue("rooted-codec-exclude", ExcludeSetting());
  command->AppendSwitchWithValue("rooted-codec-caps", caps);
}

bool RootedCodecBrowserMessage(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                               CefProcessId source, CefRefPtr<CefProcessMessage> message) {
  CEF_REQUIRE_UI_THREAD();
  if (!message || message->GetName() != rooted_codec_ipc::kCodecRequest) return false;
  if (source != PID_RENDERER || !browser || !frame || !frame->IsValid()) return true;
  rooted_codec_ipc::CodecMessage m;
  if (!rooted_codec_ipc::ParseCodecMessage(message, &m)) return true;
  Bridge::Get().HandleRequest(browser, frame, m);
  return true;
}

void RootedCodecBrowserGone(int browser_id) {
  CEF_REQUIRE_UI_THREAD();
  Bridge::Get().BrowserGone(browser_id);
}
