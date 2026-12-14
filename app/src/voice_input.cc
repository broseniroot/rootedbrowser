// AI-CHAT-STYLES-PLAN §5.13 — local speech recognition for the AI panel.
//
// * The model (whisper.cpp ggml, quantized) is downloaded on request from the
//   settings page into <DataDir>\stt\, never shipped in the installer.
// * Recognition runs in a separate process (rooted_stt.exe, app/stt/), like the
//   module and codec hosts: a crash or a slow CPU never blocks the browser.
// * The panel sends a 16 kHz mono 16-bit WAV (max 3 min). The audio file of the
//   voice message itself is stored by the chat (AIChats/<id>/media).
#include "voice_input.h"
#include "storage.h"
#include "mcp.h"
#include <windows.h>
#include <winhttp.h>
#include <atomic>
#include <filesystem>
#include <iterator>
#include <fstream>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "include/cef_parser.h"
#include "include/cef_task.h"
#include "include/base/cef_callback.h"
#include "include/wrapper/cef_closure_task.h"

namespace {
struct VoiceModel { const char* id; const wchar_t* file; const wchar_t* path; std::uint64_t min_size; };
// huggingface.co/ggerganov/whisper.cpp — the official ggml conversions.
const VoiceModel kModels[] = {
  {"small", L"ggml-small-q5_1.bin", L"/ggerganov/whisper.cpp/resolve/main/ggml-small-q5_1.bin", 150ull << 20},
  {"base", L"ggml-base-q5_1.bin", L"/ggerganov/whisper.cpp/resolve/main/ggml-base-q5_1.bin", 40ull << 20},
};
const VoiceModel* FindModel(const std::string& id) {
  for (const auto& m : kModels) if (id == m.id) return &m;
  return nullptr;
}
std::filesystem::path Dir() { return std::filesystem::path(RootedStorage::DataDir()) / L"stt"; }
std::filesystem::path ModelPath(const VoiceModel& m) { return Dir() / m.file; }
std::filesystem::path HelperPath() {
  wchar_t buffer[MAX_PATH * 2] = {};
  const DWORD n = ::GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
  if (!n || n >= std::size(buffer)) return {};
  return std::filesystem::path(buffer).parent_path() / L"rooted_stt.exe";
}
std::string Json(CefRefPtr<CefDictionaryValue> d) { auto v = CefValue::Create(); v->SetDictionary(d); return CefWriteJSON(v, JSON_WRITER_DEFAULT); }
// A ggml model file starts with the magic 0x67676d6c ("lmgg" on disk).
bool ValidModelFile(const std::filesystem::path& path, std::uint64_t min_size) {
  std::error_code ec;
  const auto size = std::filesystem::file_size(path, ec);
  if (ec || size < min_size) return false;
  std::ifstream f(path, std::ios::binary);
  char magic[4] = {};
  if (!f.read(magic, 4)) return false;
  return magic[0] == 'l' && magic[1] == 'm' && magic[2] == 'g' && magic[3] == 'g';
}

// Download state is polled by the settings page (aiVoiceStatus). The thread is
// detached and owns only this heap object, so browser exit never waits for it.
struct Download {
  std::mutex lock;
  std::string model, error;
  std::atomic<bool> active{false}, cancel{false};
  std::atomic<std::uint64_t> received{0}, total{0};
};
Download& download() { static auto* d = new Download(); return *d; }

std::string WinError(DWORD code) {
  wchar_t* text = nullptr;
  const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS | FORMAT_MESSAGE_FROM_HMODULE;
  ::FormatMessageW(flags, ::GetModuleHandleW(L"winhttp.dll"), code, 0, reinterpret_cast<LPWSTR>(&text), 0, nullptr);
  std::wstring w = text ? text : L"";
  if (text) ::LocalFree(text);
  while (!w.empty() && (w.back() == L'\r' || w.back() == L'\n' || w.back() == L' ' || w.back() == L'.')) w.pop_back();
  std::string out = CefString(w).ToString();
  return (out.empty() ? std::string("ошибка") : out) + " (" + std::to_string(code) + ")";
}

void RunDownload(const VoiceModel* model) {
  auto& d = download();
  auto fail = [&](const std::string& message) { std::lock_guard<std::mutex> g(d.lock); d.error = message; };
  std::error_code ec;
  std::filesystem::create_directories(Dir(), ec);
  const auto final_path = ModelPath(*model);
  auto part = final_path; part += L".part";
  HINTERNET session = ::WinHttpOpen(L"ROOTED voice model", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  HINTERNET connect = session ? ::WinHttpConnect(session, L"huggingface.co", INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
  HINTERNET request = connect ? ::WinHttpOpenRequest(connect, L"GET", model->path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
  auto close = [&] { if (request) ::WinHttpCloseHandle(request); if (connect) ::WinHttpCloseHandle(connect); if (session) ::WinHttpCloseHandle(session); };
  if (!request) { fail("Не удалось начать загрузку: " + WinError(::GetLastError())); close(); d.active = false; return; }
  ::WinHttpSetTimeouts(request, 15000, 15000, 30000, 30000);
  DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
  ::WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));
  if (!::WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !::WinHttpReceiveResponse(request, nullptr)) {
    fail("Нет связи с huggingface.co: " + WinError(::GetLastError())); close(); d.active = false; return;
  }
  DWORD status = 0, size = sizeof(status);
  ::WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
  if (status != 200) { fail("Сервер модели ответил HTTP " + std::to_string(status)); close(); d.active = false; return; }
  wchar_t length[32] = {}; DWORD length_size = sizeof(length);
  if (::WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, length, &length_size, WINHTTP_NO_HEADER_INDEX))
    d.total = _wcstoui64(length, nullptr, 10);
  {
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    if (!out) { fail("Не удалось создать файл в папке stt"); close(); d.active = false; return; }
    std::vector<char> buffer(1 << 16);
    for (;;) {
      if (d.cancel) { out.close(); std::filesystem::remove(part, ec); fail("Загрузка отменена"); close(); d.active = false; return; }
      DWORD got = 0;
      if (!::WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()), &got)) {
        out.close(); std::filesystem::remove(part, ec); fail("Загрузка прервана: " + WinError(::GetLastError())); close(); d.active = false; return;
      }
      if (!got) break;
      out.write(buffer.data(), got);
      if (!out) { out.close(); std::filesystem::remove(part, ec); fail("Не хватает места на диске для модели"); close(); d.active = false; return; }
      d.received += got;
    }
  }
  close();
  if (!ValidModelFile(part, model->min_size)) { std::filesystem::remove(part, ec); fail("Скачанный файл не похож на модель whisper"); d.active = false; return; }
  std::filesystem::rename(part, final_path, ec);
  if (ec) { std::filesystem::remove(part, ec); fail("Не удалось сохранить модель в папке stt"); }
  d.active = false;
}

// Running transcriptions: killed on browser exit so AiShutdown never waits.
std::mutex g_process_lock;
std::set<HANDLE> g_processes;
std::atomic<bool> g_shutdown{false};

std::wstring Quote(const std::wstring& arg) {
  std::wstring out = L"\"";
  for (wchar_t c : arg) { if (c == L'"') out += L'\\'; out += c; }
  return out + L"\"";
}

// Runs rooted_stt.exe and returns its stdout (JSON) or an error text.
bool RunHelper(const std::filesystem::path& wav, const std::filesystem::path& model, const std::string& lang, std::string* output, std::string* error) {
  const auto helper = HelperPath();
  std::error_code ec;
  if (helper.empty() || !std::filesystem::exists(helper, ec)) { *error = "В этой сборке нет rooted_stt.exe"; return false; }
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE read = nullptr, write = nullptr;
  if (!::CreatePipe(&read, &write, &sa, 1 << 20)) { *error = "Не удалось создать канал"; return false; }
  ::SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
  HANDLE nul = ::CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
  const unsigned cores = (std::max)(1u, std::thread::hardware_concurrency());
  const unsigned threads = (std::min)(8u, (std::max)(2u, cores / 2));
  std::wstring cmd = Quote(helper.wstring()) + L" --model " + Quote(model.wstring()) + L" --in " + Quote(wav.wstring()) +
                     L" --lang " + CefString(lang).ToWString() + L" --threads " + std::to_wstring(threads);
  STARTUPINFOW si{}; si.cb = sizeof(si); si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdOutput = write; si.hStdError = nul != INVALID_HANDLE_VALUE ? nul : write; si.hStdInput = nullptr;
  PROCESS_INFORMATION pi{};
  HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
  if (job) { JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{}; limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; ::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)); }
  const BOOL started = ::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, nullptr, helper.parent_path().c_str(), &si, &pi);
  ::CloseHandle(write);
  if (nul != INVALID_HANDLE_VALUE) ::CloseHandle(nul);
  if (!started) { ::CloseHandle(read); if (job) ::CloseHandle(job); *error = "Не удалось запустить rooted_stt.exe (" + std::to_string(::GetLastError()) + ")"; return false; }
  if (job) ::AssignProcessToJobObject(job, pi.hProcess);
  { std::lock_guard<std::mutex> g(g_process_lock); g_processes.insert(pi.hProcess); }
  ::ResumeThread(pi.hThread); ::CloseHandle(pi.hThread);
  if (g_shutdown) ::TerminateProcess(pi.hProcess, 1);
  // Up to 4 minutes for 3 minutes of audio on a slow CPU.
  const ULONGLONG deadline = ::GetTickCount64() + 240000;
  bool timed_out = false;
  std::string out;
  std::vector<char> buffer(1 << 14);
  for (;;) {
    DWORD avail = 0;
    if (::PeekNamedPipe(read, nullptr, 0, nullptr, &avail, nullptr) && avail) {
      DWORD got = 0;
      if (::ReadFile(read, buffer.data(), (std::min<DWORD>)(avail, static_cast<DWORD>(buffer.size())), &got, nullptr) && got) out.append(buffer.data(), got);
      if (out.size() > (4u << 20)) { ::TerminateProcess(pi.hProcess, 1); break; }
      continue;
    }
    if (::WaitForSingleObject(pi.hProcess, 100) == WAIT_OBJECT_0) {
      DWORD got = 0;
      while (::PeekNamedPipe(read, nullptr, 0, nullptr, &avail, nullptr) && avail && ::ReadFile(read, buffer.data(), (std::min<DWORD>)(avail, static_cast<DWORD>(buffer.size())), &got, nullptr) && got) out.append(buffer.data(), got);
      break;
    }
    if (g_shutdown || ::GetTickCount64() > deadline) { timed_out = !g_shutdown; ::TerminateProcess(pi.hProcess, 1); ::WaitForSingleObject(pi.hProcess, 2000); break; }
  }
  DWORD code = 1; ::GetExitCodeProcess(pi.hProcess, &code);
  { std::lock_guard<std::mutex> g(g_process_lock); g_processes.erase(pi.hProcess); }
  ::CloseHandle(pi.hProcess); ::CloseHandle(read); if (job) ::CloseHandle(job);
  if (timed_out) { *error = "Распознавание заняло слишком много времени"; return false; }
  if (g_shutdown) { *error = "Браузер закрывается"; return false; }
  if (code != 0) {
    *error = code == 2 ? "Не удалось загрузить модель распознавания. Скачайте её заново в настройках"
           : code == 3 ? "Некорректная запись звука"
           : "Распознавание завершилось с ошибкой (" + std::to_string(code) + ")";
    return false;
  }
  *output = out;
  return true;
}

// Replies from a worker thread on the UI thread.
class VoiceReply : public AiCallback {
 public:
  explicit VoiceReply(CefRefPtr<AiCallback> callback) : callback_(callback) {}
  void Success(const CefString& value) override { CefPostTask(TID_UI, base::BindOnce(&VoiceReply::Deliver, callback_, 0, value.ToString())); }
  void Success(const void* data, size_t size) override { Success(std::string(static_cast<const char*>(data), size)); }
  void Failure(int code, const CefString& value) override { CefPostTask(TID_UI, base::BindOnce(&VoiceReply::Deliver, callback_, code ? code : -1, value.ToString())); }
 private:
  static void Deliver(CefRefPtr<AiCallback> callback, int code, std::string text) { if (code) callback->Failure(code, text); else callback->Success(text); }
  CefRefPtr<AiCallback> callback_;
  IMPLEMENT_REFCOUNTING(VoiceReply);
};

std::string RandomName() {
  LARGE_INTEGER counter{}; ::QueryPerformanceCounter(&counter);
  return std::to_string(::GetCurrentProcessId()) + "-" + std::to_string(::GetCurrentThreadId()) + "-" + std::to_string(counter.QuadPart);
}
}  // namespace

void RootedVoiceShutdown() {
  g_shutdown = true;
  download().cancel = true;
  std::lock_guard<std::mutex> g(g_process_lock);
  for (HANDLE p : g_processes) ::TerminateProcess(p, 1);
}

bool HandleAIVoice(CefRefPtr<CefDictionaryValue> req, CefRefPtr<AiCallback> cb) {
  const std::string cmd = req->GetString("cmd");
  if (cmd.rfind("aiVoice", 0) != 0) return false;
  auto& d = download();
  if (cmd == "aiVoiceStatus") {
    auto out = CefDictionaryValue::Create();
    std::error_code ec;
    const auto helper = HelperPath();
    out->SetBool("helper", !helper.empty() && std::filesystem::exists(helper, ec));
    auto models = CefDictionaryValue::Create();
    for (const auto& m : kModels) {
      auto x = CefDictionaryValue::Create();
      const auto path = ModelPath(m);
      const bool present = std::filesystem::exists(path, ec);
      x->SetBool("present", present);
      x->SetDouble("size", present ? static_cast<double>(std::filesystem::file_size(path, ec)) : 0.0);
      models->SetDictionary(m.id, x);
    }
    out->SetDictionary("models", models);
    {
      std::lock_guard<std::mutex> g(d.lock);
      if (d.active || !d.model.empty()) {
        auto x = CefDictionaryValue::Create();
        x->SetString("model", d.model); x->SetBool("active", d.active.load());
        x->SetDouble("received", static_cast<double>(d.received.load())); x->SetDouble("total", static_cast<double>(d.total.load()));
        x->SetString("error", d.error);
        out->SetDictionary("download", x);
      }
    }
    cb->Success(Json(out));
    return true;
  }
  if (cmd == "aiVoiceDownload") {
    const VoiceModel* model = FindModel(req->GetString("model"));
    if (!model) { cb->Failure(-2, "Неизвестная модель распознавания"); return true; }
    if (d.active) { cb->Failure(-2, "Модель уже скачивается"); return true; }
    { std::lock_guard<std::mutex> g(d.lock); d.model = model->id; d.error.clear(); }
    d.received = 0; d.total = 0; d.cancel = false; d.active = true;
    std::thread([model] { RunDownload(model); }).detach();
    cb->Success("{}");
    return true;
  }
  if (cmd == "aiVoiceCancel") { d.cancel = true; cb->Success("{}"); return true; }
  if (cmd == "aiVoiceRemove") {
    const VoiceModel* model = FindModel(req->GetString("model"));
    if (!model) { cb->Failure(-2, "Неизвестная модель распознавания"); return true; }
    if (d.active && d.model == model->id) { cb->Failure(-2, "Дождитесь окончания загрузки"); return true; }
    std::error_code ec;
    std::filesystem::remove(ModelPath(*model), ec);
    if (ec) { cb->Failure(-1, "Не удалось удалить модель: файл занят"); return true; }
    cb->Success("{}");
    return true;
  }
  if (cmd == "aiVoiceTranscribe") {
    const VoiceModel* model = FindModel(req->GetString("model"));
    std::string lang = req->GetString("lang");
    if (lang != "ru" && lang != "en") lang = "auto";
    if (!model) { cb->Failure(-2, "Неизвестная модель распознавания"); return true; }
    const auto model_path = ModelPath(*model);
    std::error_code ec;
    if (!std::filesystem::exists(model_path, ec)) { cb->Failure(-3, "Модель распознавания не скачана. Настройки → ИИ-помощник → Голосовой ввод"); return true; }
    auto bytes = CefBase64Decode(req->GetString("wav"));
    const size_t size = bytes ? bytes->GetSize() : 0;
    // 3 minutes of 16 kHz mono PCM16 ≈ 5.8 MB.
    if (size < 44 || size > (12u << 20)) { cb->Failure(-2, "Некорректная запись звука"); return true; }
    std::string wav(size, '\0');
    bytes->GetData(wav.data(), size, 0);
    if (wav.compare(0, 4, "RIFF") != 0 || wav.compare(8, 4, "WAVE") != 0) { cb->Failure(-2, "Ожидается WAV"); return true; }
    CefRefPtr<AiCallback> reply = new VoiceReply(cb);
    AiRunWorker([wav = std::move(wav), model_path, lang, reply] {
      std::error_code ec;
      const auto tmp = Dir() / L"tmp";
      std::filesystem::create_directories(tmp, ec);
      const auto file = tmp / (CefString(RandomName()).ToWString() + L".wav");
      {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(wav.data(), static_cast<std::streamsize>(wav.size()));
        if (!out) { reply->Failure(-1, "Не удалось записать временный файл в папку stt"); return; }
      }
      std::string output, error;
      const bool ok = RunHelper(file, model_path, lang, &output, &error);
      std::filesystem::remove(file, ec);
      if (!ok) { reply->Failure(-1, error); return; }
      auto parsed = CefParseJSON(output, JSON_PARSER_RFC);
      if (!parsed || parsed->GetType() != VTYPE_DICTIONARY) { reply->Failure(-1, "rooted_stt.exe вернул некорректный ответ"); return; }
      auto in = parsed->GetDictionary();
      auto out = CefDictionaryValue::Create();
      out->SetString("text", RootedCleanUtf8(in->GetString("text").ToString()));
      out->SetString("lang", in->GetString("lang"));
      out->SetDouble("ms", in->GetType("ms") == VTYPE_INT ? static_cast<double>(in->GetInt("ms")) : in->GetType("ms") == VTYPE_DOUBLE ? in->GetDouble("ms") : 0.0);
      reply->Success(Json(out));
    });
    return true;
  }
  cb->Failure(-2, "Неизвестная операция голосового ввода");
  return true;
}
