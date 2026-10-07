// BUGS-r8955 §17: MCP client for the AI chat.
//
// Transports: stdio (newline-delimited JSON-RPC, child process inside a
// kill-on-close job object) and Streamable HTTP (JSON or SSE responses,
// Mcp-Session-Id). Config + secrets live in <profile>\mcp.dat (DPAPI,
// RootedPrivate). Pages and the model only ever see masked values.
#include "mcp.h"

#include <windows.h>
#include <winhttp.h>
#include <shlobj.h>
#include <knownfolders.h>

#include <algorithm>
#include <atomic>
#include <ctime>
#include <functional>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "include/cef_cookie.h"
#include "include/cef_parser.h"
#include "include/cef_task.h"
#include "include/cef_values.h"
#include "desktop_services.h"
#include "private_store.h"
#include "scheme.h"
#include "storage.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace {

using Callback = CefMessageRouterBrowserSide::Callback;
constexpr char kProtocol[] = "2025-06-18";
constexpr char kKeep[] = "__rooted_keep__";

// ---------------------------------------------------------------- presets
// Ready servers of the MCP ecosystem (pinned versions, the user can edit
// them as a custom server). Fields marked secret go to the DPAPI store and
// are injected as env vars / HTTP headers; the page gets "set: true" only.
const char kPresets[] = R"JSON([
{"id":"github","name":"GitHub","icon":"github","transport":"http","url":"https://api.githubcopilot.com/mcp/",
 "description":"Официальный удалённый GitHub MCP: репозитории, issues, PR, коммиты, файлы, ревью, Actions.",
 "permissions":["Чтение и изменение репозиториев, issues и PR от вашего имени (в пределах прав токена)"],
 "fields":[{"key":"token","label":"Personal access token","secret":true,"header":"Authorization","template":"Bearer {value}","required":true,"placeholder":"github_pat_…"}],
 "setup":"Создайте fine-grained token: https://github.com/settings/personal-access-tokens/new — выберите репозитории и права (Contents, Issues, Pull requests: Read and write). Вставьте его в форму.",
 "confirm":"writes"},
{"id":"gmail","name":"Gmail","icon":"mail","transport":"stdio","command":"npx","args":["-y","email-smtp-imap-mcp@2.2.0"],
 "env":{"SMTP_HOST":"smtp.gmail.com","SMTP_PORT":"465","SMTP_SECURE":"true","IMAP_HOST":"imap.gmail.com","IMAP_PORT":"993","IMAP_SECURE":"true"},
 "description":"Почта Gmail через IMAP/SMTP: поиск, чтение, отправка, ответы, пересылка, черновики, вложения, папки и метки.",
 "permissions":["Чтение всей почты","Отправка писем от вашего имени"],
 "fields":[{"key":"user","label":"Адрес Gmail","env":"SMTP_USER","required":true,"placeholder":"you@gmail.com"},
           {"key":"password","label":"Пароль приложения","secret":true,"env":"SMTP_PASS","required":true,"placeholder":"16 символов"}],
 "setup":"Нужна двухэтапная аутентификация Google и пароль приложения: https://myaccount.google.com/apppasswords. Обычный пароль Google не подойдёт. Требуется Node.js (npx).",
 "confirm":"writes","requires":"node"},
{"id":"mailru","name":"Mail.ru","icon":"mail","transport":"stdio","command":"npx","args":["-y","email-smtp-imap-mcp@2.2.0"],
 "env":{"SMTP_HOST":"smtp.mail.ru","SMTP_PORT":"465","SMTP_SECURE":"true","IMAP_HOST":"imap.mail.ru","IMAP_PORT":"993","IMAP_SECURE":"true"},
 "description":"Почта Mail.ru через IMAP/SMTP: поиск, чтение, отправка, ответы, пересылка, черновики, вложения, папки.",
 "permissions":["Чтение всей почты","Отправка писем от вашего имени"],
 "fields":[{"key":"user","label":"Адрес Mail.ru","env":"SMTP_USER","required":true,"placeholder":"you@mail.ru"},
           {"key":"password","label":"Пароль для внешнего приложения","secret":true,"env":"SMTP_PASS","required":true}],
 "setup":"Mail.ru → Настройки → Безопасность → Пароли для внешних приложений → создайте пароль с доступом IMAP/SMTP. Требуется Node.js (npx).",
 "confirm":"writes","requires":"node"},
{"id":"telegram","name":"Telegram","icon":"send","transport":"stdio","command":"npx","args":["-y","@overpod/mcp-telegram@1.43.1"],
 "env":{"TELEGRAM_SESSION_PATH":"{dataDir}\\mcp\\telegram\\session"},
 "description":"Ваш аккаунт Telegram (MTProto, не бот): чаты, поиск, медиа, отправка файлов, реакции, ответы, пересылка, папки, топики, истории.",
 "permissions":["Полный доступ к вашему аккаунту Telegram","Отправка сообщений от вашего имени"],
 "fields":[{"key":"apiId","label":"api_id","env":"TELEGRAM_API_ID","required":true,"shared":true,"placeholder":"1234567"},
           {"key":"apiHash","label":"api_hash","secret":true,"env":"TELEGRAM_API_HASH","required":true,"shared":true},
           {"key":"password2fa","label":"Облачный пароль (если включён)","secret":true,"env":"TELEGRAM_2FA_PASSWORD"}],
 "setup":"Получите api_id и api_hash на https://my.telegram.org → API development tools. После включения вызовите инструмент telegram-login: появится QR-код, отсканируйте его в Telegram (Настройки → Устройства → Подключить устройство). Требуется Node.js (npx).",
 "accountHint":"api_id и api_hash — ключи приложения, они берутся из основного аккаунта. Для нового аккаунта нужен только вход по QR-коду — он появится здесь сразу после сохранения (или кнопка «QR» у аккаунта). Сессия хранится отдельно для каждого аккаунта.",
 "login":"telegram-login","loginStatus":"telegram-status","confirm":"writes","requires":"node"},
{"id":"discord","name":"Discord","icon":"chat","transport":"stdio","command":"npx","args":["-y","@pasympa/discord-mcp@2.2.0"],
 "description":"Discord через вашего бота: серверы, каналы, сообщения, вложения, упоминания, реакции, треды, роли.",
 "permissions":["Чтение и отправка сообщений на серверах, куда добавлен бот"],
 "fields":[{"key":"token","label":"Bot token","secret":true,"env":"DISCORD_TOKEN","required":true}],
 "setup":"https://discord.com/developers/applications → New Application → Bot → Reset Token (включите Message Content Intent) → OAuth2 → URL Generator (bot) → пригласите бота на сервер. Требуется Node.js (npx).",
 "confirm":"writes","requires":"node"},
{"id":"steam","name":"Steam","icon":"game","transport":"stdio","command":"node","args":["{exeDir}\\mcp\\steam-mcp.mjs"],
 "description":"Steam: локальный клиент (игры, запуск/установка/закрытие игры, загрузки, место), Web API (профиль, библиотека, друзья, достижения, обмены) и действия аккаунта через вход в браузере ROOTED (комментарии, профиль, приватность, инвентарь, маркет, трейды, друзья, желаемое).",
 "permissions":["Управление локальным клиентом Steam и закрытие запущенных игр Steam","Чтение профиля через Web API","Действия от имени аккаунта Steam через вход на steamcommunity.com в ROOTED"],
 "fields":[{"key":"apiKey","label":"Steam Web API key","secret":true,"env":"STEAM_API_KEY"},
           {"key":"steamId","label":"SteamID64","env":"STEAM_ID","placeholder":"7656119…"}],
 "browserCookies":[{"url":"https://steamcommunity.com/","env":"STEAM_COMMUNITY_COOKIE"},{"url":"https://store.steampowered.com/","env":"STEAM_STORE_COOKIE"}],
 "setup":"Ключ: https://steamcommunity.com/dev/apikey. SteamID64 виден в адресе профиля steamcommunity.com/profiles/<число>. Для комментариев, профиля, инвентаря, маркета и обменов войдите в Steam на steamcommunity.com и store.steampowered.com в ROOTED: сервер берёт этот вход сам, пароль не нужен. Требуется Node.js 18+.",
 "confirm":"writes","requires":"node"},
{"id":"zcode","name":"ZCode","icon":"code","transport":"stdio","command":"node","args":["{exeDir}\\mcp\\zcode-mcp.mjs"],
 "description":"Задачи для агента ZCode (GLM): написать модуль, код, исправление — и получить результат и изменённые файлы.",
 "permissions":["ZCode выполняет команды и меняет файлы в выбранной папке"],
 "fields":[{"key":"workdir","label":"Рабочая папка","env":"ZCODE_WORKDIR","placeholder":"C:\\Users\\…\\projects"},
           {"key":"bin","label":"Путь к zcode.cjs (если не в PATH)","env":"ZCODE_BIN","shared":true,"placeholder":"%LOCALAPPDATA%\\Programs\\ZCode\\resources\\glm\\zcode.cjs"}],
 "setup":"Установите ZCode Desktop и войдите в аккаунт (учётные данные в ~/.zcode). Обёртка ROOTED запускает его через zcode-acp-server (npx). Требуется Node.js 22+.",
 "confirm":"all","requires":"node"}
])JSON";

CefRefPtr<CefListValue> Presets() {
  static CefRefPtr<CefListValue> cached;
  if (!cached) {
    auto v = CefParseJSON(kPresets, JSON_PARSER_RFC);
    cached = v && v->GetType() == VTYPE_LIST ? v->GetList()->Copy() : CefListValue::Create();
  }
  return cached;
}

CefRefPtr<CefDictionaryValue> Preset(const std::string& id) {
  auto list = Presets();
  for (size_t i = 0; i < list->GetSize(); ++i)
    if (auto p = list->GetDictionary(i); p && p->GetString("id").ToString() == id) return p;
  return nullptr;
}

std::string Json(CefRefPtr<CefDictionaryValue> d) { return RootedPrivate::Json(d); }
std::string JsonValue(CefRefPtr<CefValue> v) { return CefWriteJSON(v, JSON_WRITER_DEFAULT); }

std::wstring W(const std::string& s) { return CefString(s).ToWString(); }
std::string U(const std::wstring& s) { return CefString(s).ToString(); }

// ---------------------------------------------------------------- config
std::mutex g_config_mutex;
CefRefPtr<CefDictionaryValue> g_config;

std::filesystem::path ConfigPath() { return std::filesystem::path(RootedStorage::DataDir()) / L"mcp.dat"; }

CefRefPtr<CefDictionaryValue> Config() {
  if (!g_config) {
    bool healthy = true;
    g_config = RootedPrivate::Read(ConfigPath(), healthy);
    if (!g_config) g_config = CefDictionaryValue::Create();
    if (!g_config->HasKey("servers")) g_config->SetList("servers", CefListValue::Create());
  }
  return g_config;
}

bool SaveConfig() { return RootedPrivate::Write(ConfigPath(), Config()); }

CefRefPtr<CefDictionaryValue> FindServer(const std::string& id, size_t* index = nullptr) {
  auto list = Config()->GetList("servers");
  for (size_t i = 0; list && i < list->GetSize(); ++i)
    if (auto s = list->GetDictionary(i); s && s->GetString("id").ToString() == id) {
      if (index) *index = i;
      return s;
    }
  return nullptr;
}

bool ValidId(const std::string& id) {
  if (id.empty() || id.size() > 32) return false;
  for (char c : id) if (!(isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')) return false;
  return true;
}

std::string Expand(std::string value) {
  auto replace = [&](const std::string& from, const std::string& to) {
    for (size_t at = value.find(from); at != std::string::npos; at = value.find(from, at + to.size())) value.replace(at, from.size(), to);
  };
  replace("{exeDir}", U(ExeDirW()));
  replace("{dataDir}", U(RootedStorage::DataDir()));
  return value;
}

// Masked copy for pages/model: secrets → {"set":true}; nothing else hidden.
CefRefPtr<CefDictionaryValue> Masked(CefRefPtr<CefDictionaryValue> s) {
  auto out = s->Copy(false);
  auto secrets = s->GetDictionary("secrets");
  out->Remove("secrets");
  auto set = CefListValue::Create();
  if (secrets) {
    CefDictionaryValue::KeyList keys;
    secrets->GetKeys(keys);
    for (const auto& k : keys) if (!secrets->GetString(k).empty()) set->SetString(set->GetSize(), k);
  }
  out->SetList("secretsSet", set);
  // Multi-account: every extra account is masked the same way.
  if (auto accounts = s->GetList("accounts")) {
    auto masked = CefListValue::Create();
    for (size_t i = 0; i < accounts->GetSize(); ++i) {
      auto a = accounts->GetDictionary(i);
      if (!a) continue;
      auto m = a->Copy(false);
      m->Remove("secrets");
      auto keys_set = CefListValue::Create();
      if (auto sec = a->GetDictionary("secrets")) {
        CefDictionaryValue::KeyList keys;
        sec->GetKeys(keys);
        for (const auto& k : keys) if (!sec->GetString(k).empty()) keys_set->SetString(keys_set->GetSize(), k);
      }
      m->SetList("secretsSet", keys_set);
      masked->SetDictionary(masked->GetSize(), m);
    }
    out->SetList("accounts", masked);
  }
  if (!out->HasKey("activeAccount")) out->SetString("activeAccount", "main");
  if (!out->HasKey("accountLabel")) out->SetString("accountLabel", "Основной");
  out->SetBool("aiSwitch", s->GetBool("aiSwitch"));
  return out;
}

// Multi-account: the extra account currently selected for a server, or null
// for the primary ("main") account stored at the server's top level.
CefRefPtr<CefDictionaryValue> FindAccount(CefRefPtr<CefDictionaryValue> server, const std::string& account, size_t* index = nullptr) {
  if (!server || account.empty() || account == "main") return nullptr;
  auto list = server->GetList("accounts");
  for (size_t i = 0; list && i < list->GetSize(); ++i)
    if (auto a = list->GetDictionary(i); a && a->GetString("id").ToString() == account) {
      if (index) *index = i;
      return a;
    }
  return nullptr;
}

// Field definitions of a server. Built-in presets always use the shipped list,
// so flags such as "shared" also apply to servers saved by older builds.
CefRefPtr<CefListValue> FieldsOf(CefRefPtr<CefDictionaryValue> server) {
  if (auto preset = Preset(server->GetString("preset")))
    if (auto f = preset->GetList("fields")) return f;
  return server->GetList("fields");
}

// "shared" fields are app-level credentials (Telegram api_id/api_hash, a Steam
// Web API key…): an extra account inherits them from the primary account
// unless it sets its own value.
bool PrimaryHas(CefRefPtr<CefDictionaryValue> server, CefRefPtr<CefDictionaryValue> f) {
  const std::string key = f->GetString("key");
  auto dict = server->GetDictionary(f->GetBool("secret") ? "secrets" : "values");
  return dict && !dict->GetString(key).ToString().empty();
}

// ---------------------------------------------------------------- sessions
struct Session {
  std::string id;
  CefRefPtr<CefDictionaryValue> config;  // snapshot incl. secrets
  std::mutex m;
  std::condition_variable cv;
  std::map<int64_t, std::string> responses;
  std::atomic<int64_t> next_id{1};
  bool dead = false, initialized = false;
  bool err_done = false;  // stderr reader drained (diagnostics complete)
  std::string error, stderr_tail, tools_json, server_name;
  // stdio
  HANDLE job = nullptr, process = nullptr, in_w = nullptr;
  std::mutex write_m;
  // http
  std::string session_header;
  HINTERNET http_session = nullptr;
  std::mutex init_m;
  ~Session() { Kill(); }
  void Kill() {
    std::lock_guard<std::mutex> lock(m);
    dead = true;
    if (in_w) { ::CloseHandle(in_w); in_w = nullptr; }
    if (job) { ::CloseHandle(job); job = nullptr; }  // KILL_ON_JOB_CLOSE
    if (process) { ::CloseHandle(process); process = nullptr; }
    if (http_session) { ::WinHttpCloseHandle(http_session); http_session = nullptr; }
    cv.notify_all();
  }
};

std::mutex g_sessions_mutex;
std::map<std::string, std::shared_ptr<Session>> g_sessions;
std::atomic<bool> g_shutdown{false};

std::string Quote(const std::wstring& arg) {
  if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos) return U(arg);
  std::wstring out = L"\"";
  size_t slashes = 0;
  for (wchar_t c : arg) {
    if (c == L'\\') { ++slashes; continue; }
    if (c == L'"') out.append(slashes * 2 + 1, L'\\');
    else out.append(slashes, L'\\');
    slashes = 0;
    out += c;
  }
  out.append(slashes * 2, L'\\');
  out += L"\"";
  return U(out);
}

// Installer (docs/INSTALLER-PLAN.md): a private Node.js ships in
// {app}\runtime\node. node/npx/npm resolve there first, then via PATH, so MCP
// presets work without a system Node install.
std::wstring BundledNodeDir() {
  wchar_t exe[MAX_PATH] = {};
  if (!::GetModuleFileNameW(nullptr, exe, MAX_PATH)) return L"";
  const std::filesystem::path dir = std::filesystem::path(exe).parent_path() / L"runtime" / L"node";
  std::error_code ec;
  return std::filesystem::is_regular_file(dir / L"node.exe", ec) ? dir.wstring() : L"";
}

std::wstring Resolve(const std::wstring& command) {
  if (command.find_first_of(L"\\/") != std::wstring::npos) return command;
  std::wstring lower = command;
  std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
  if (lower == L"node" || lower == L"npx" || lower == L"npm" || lower == L"node.exe" || lower == L"npx.cmd" || lower == L"npm.cmd") {
    const std::wstring bundled = BundledNodeDir();
    if (!bundled.empty()) {
      const std::wstring base = lower.find(L'.') == std::wstring::npos ? lower : lower.substr(0, lower.find(L'.'));
      const std::filesystem::path candidate = std::filesystem::path(bundled) / (base == L"node" ? L"node.exe" : base + L".cmd");
      std::error_code ec;
      if (std::filesystem::is_regular_file(candidate, ec)) return candidate.wstring();
    }
  }
  for (const wchar_t* ext : {L".exe", L".cmd", L".bat", L".com"}) {
    wchar_t found[MAX_PATH] = {};
    if (::SearchPathW(nullptr, command.c_str(), ext, MAX_PATH, found, nullptr)) return found;
  }
  return L"";
}

void HandleLine(const std::shared_ptr<Session>& s, const std::string& line);

void WriteLine(const std::shared_ptr<Session>& s, const std::string& json) {
  std::lock_guard<std::mutex> lock(s->write_m);
  HANDLE h = nullptr;
  { std::lock_guard<std::mutex> l2(s->m); h = s->in_w; }
  if (!h) return;
  const std::string line = json + "\n";
  DWORD written = 0;
  ::WriteFile(h, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
}

bool StartProcess(const std::shared_ptr<Session>& s, std::string* error) {
  auto c = s->config;
  const std::wstring command = W(Expand(c->GetString("command").ToString()));
  std::wstring exe = Resolve(command);
  if (exe.empty()) {
    *error = "Команда не найдена: " + U(command) + (command == L"npx" || command == L"node" ? ". Установите Node.js (https://nodejs.org) и перезапустите браузер." : "");
    return false;
  }
  std::string args;
  bool unsafe_for_cmd = false;
  if (auto list = c->GetList("args"))
    for (size_t i = 0; i < list->GetSize(); ++i) {
      const std::wstring a = W(Expand(list->GetString(i).ToString()));
      if (a.find_first_of(L"&|<>^%\r\n") != std::wstring::npos) unsafe_for_cmd = true;
      args += " " + Quote(a);
    }
  std::wstring lower = exe;
  std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
  const bool batch = lower.size() > 4 && (lower.compare(lower.size() - 4, 4, L".cmd") == 0 || lower.compare(lower.size() - 4, 4, L".bat") == 0);
  std::wstring cmdline;
  if (batch) {
    if (unsafe_for_cmd) { *error = "Аргументы содержат символы оболочки (& | < > ^ %), запуск через .cmd запрещён."; return false; }
    wchar_t comspec[MAX_PATH] = L"cmd.exe";
    ::GetEnvironmentVariableW(L"ComSpec", comspec, MAX_PATH);
    cmdline = L"\"" + std::wstring(comspec) + L"\" /d /s /c \"" + W(Quote(exe)) + W(args) + L"\"";
  } else {
    cmdline = W(Quote(exe)) + W(args);
  }
  // Environment: inherited + config env + secret env.
  std::map<std::wstring, std::wstring, bool (*)(const std::wstring&, const std::wstring&)> env(
      [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
  if (wchar_t* block = ::GetEnvironmentStringsW()) {
    for (const wchar_t* p = block; *p; p += wcslen(p) + 1) {
      std::wstring entry = p;
      const size_t eq = entry.find(L'=', 1);
      if (eq != std::wstring::npos) env[entry.substr(0, eq)] = entry.substr(eq + 1);
    }
    ::FreeEnvironmentStringsW(block);
  }
  // Bundled Node first on PATH (npx spawns node itself) and a cache inside the
  // profile, so packages never land in the install directory.
  if (const std::wstring bundled = BundledNodeDir(); !bundled.empty()) {
    const std::wstring path = env.count(L"PATH") ? env[L"PATH"] : L"";
    env[L"PATH"] = bundled + (path.empty() ? L"" : L";" + path);
  }
  if (!env.count(L"npm_config_cache")) env[L"npm_config_cache"] = RootedStorage::DataDir() + L"\\mcp\\npm-cache";
  auto apply = [&](CefRefPtr<CefDictionaryValue> d) {
    if (!d) return;
    CefDictionaryValue::KeyList keys;
    d->GetKeys(keys);
    for (const auto& k : keys) env[k.ToWString()] = W(Expand(d->GetString(k).ToString()));
  };
  apply(c->GetDictionary("env"));
  apply(c->GetDictionary("secretEnv"));
  std::wstring env_block;
  for (const auto& [k, v] : env) { env_block += k + L"=" + v; env_block.push_back(L'\0'); }
  env_block.push_back(L'\0');

  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE in_r = nullptr, in_w = nullptr, out_r = nullptr, out_w = nullptr, err_r = nullptr, err_w = nullptr;
  if (!::CreatePipe(&in_r, &in_w, &sa, 0) || !::CreatePipe(&out_r, &out_w, &sa, 0) || !::CreatePipe(&err_r, &err_w, &sa, 0)) {
    *error = "Не удалось создать каналы процесса";
    for (HANDLE h : {in_r, in_w, out_r, out_w, err_r, err_w}) if (h) ::CloseHandle(h);
    return false;
  }
  ::SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);
  ::SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
  ::SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si{sizeof(si)};
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdInput = in_r; si.hStdOutput = out_w; si.hStdError = err_w;
  PROCESS_INFORMATION pi{};
  const std::wstring cwd = RootedStorage::DataDir() + L"\\mcp\\" + W(s->id);
  std::error_code ec;
  std::filesystem::create_directories(cwd, ec);
  std::filesystem::create_directories(std::filesystem::path(RootedStorage::DataDir()) / L"mcp" / L"telegram", ec);
  std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
  mutable_cmd.push_back(L'\0');
  const BOOL ok = ::CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, TRUE,
      CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED, env_block.data(), cwd.c_str(), &si, &pi);
  ::CloseHandle(in_r); ::CloseHandle(out_w); ::CloseHandle(err_w);
  if (!ok) {
    *error = "Не удалось запустить " + U(exe) + " (код " + std::to_string(::GetLastError()) + ")";
    ::CloseHandle(in_w); ::CloseHandle(out_r); ::CloseHandle(err_r);
    return false;
  }
  HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
  if (job) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    ::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    ::AssignProcessToJobObject(job, pi.hProcess);
  }
  ::ResumeThread(pi.hThread);
  ::CloseHandle(pi.hThread);
  {
    std::lock_guard<std::mutex> lock(s->m);
    s->job = job; s->process = pi.hProcess; s->in_w = in_w;
  }
  std::weak_ptr<Session> weak = s;
  std::thread([weak, out_r] {
    std::string buffer;
    char chunk[16384];
    DWORD n = 0;
    while (::ReadFile(out_r, chunk, sizeof(chunk), &n, nullptr) && n) {
      buffer.append(chunk, n);
      for (size_t nl = buffer.find('\n'); nl != std::string::npos; nl = buffer.find('\n')) {
        std::string line = buffer.substr(0, nl);
        buffer.erase(0, nl + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (auto s = weak.lock(); s && !line.empty()) HandleLine(s, line);
      }
      if (buffer.size() > 64 * 1024 * 1024) buffer.clear();
    }
    ::CloseHandle(out_r);
    if (auto s = weak.lock()) {
      // The reason of an early exit is on stderr (npm errors, missing
      // credentials…): let the stderr reader drain and read the exit code
      // before reporting, otherwise the user only sees «завершился».
      HANDLE process = nullptr;
      {
        std::unique_lock<std::mutex> lock(s->m);
        s->cv.wait_for(lock, std::chrono::milliseconds(2000), [&] { return s->err_done; });
        if (s->process) ::DuplicateHandle(::GetCurrentProcess(), s->process, ::GetCurrentProcess(), &process, 0, FALSE, DUPLICATE_SAME_ACCESS);
      }
      DWORD code = STILL_ACTIVE;
      if (process) { ::WaitForSingleObject(process, 1500); ::GetExitCodeProcess(process, &code); ::CloseHandle(process); }
      std::lock_guard<std::mutex> lock(s->m);
      s->dead = true;
      if (s->error.empty()) {
        s->error = "Процесс MCP-сервера завершился" + (code != STILL_ACTIVE ? " (код " + std::to_string(code) + ")" : std::string());
        const std::string& e = s->stderr_tail;
        auto has = [&](const char* needle) { return e.find(needle) != std::string::npos; };
        if (has("Missing TELEGRAM_API_ID")) s->error += ". Не переданы api_id/api_hash — откройте настройки сервера и введите их заново";
        else if (has("is not recognized") || has("не является внутренней")) s->error += ". Node.js не найден в PATH — установите Node.js LTS и перезапустите браузер";
        else if (has("E404") || has("404 Not Found")) s->error += ". npm не нашёл пакет";
        else if (has("ENOTFOUND") || has("ETIMEDOUT") || has("ECONNRESET") || has("EAI_AGAIN")) s->error += ". npm не смог скачать пакет (нет сети/прокси)";
        else if (has("EBADENGINE") || has("Unsupported engine") || has("SyntaxError")) s->error += ". Слишком старая версия Node.js — нужна 20 LTS или новее";
        else if (e.empty()) s->error += ". Сервер ничего не написал в stderr";
        s->error += ". Журнал: " + U(RootedStorage::DataDir() + L"\\mcp\\" + W(s->id) + L"\\stderr.log");
      }
      s->cv.notify_all();
    }
  }).detach();
  // Full stderr also goes to <data>\mcp\<id>\stderr.log for diagnosis.
  HANDLE log = ::CreateFileW((cwd + L"\\stderr.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  std::thread([weak, err_r, log] {
    char chunk[4096];
    DWORD n = 0;
    size_t logged = 0;
    while (::ReadFile(err_r, chunk, sizeof(chunk), &n, nullptr) && n) {
      if (log != INVALID_HANDLE_VALUE && logged < 4 * 1024 * 1024) { DWORD w = 0; ::WriteFile(log, chunk, n, &w, nullptr); logged += n; }
      if (auto s = weak.lock()) {
        std::lock_guard<std::mutex> lock(s->m);
        s->stderr_tail.append(chunk, n);
        if (s->stderr_tail.size() > 4000) s->stderr_tail.erase(0, s->stderr_tail.size() - 4000);
      } else break;
    }
    if (log != INVALID_HANDLE_VALUE) ::CloseHandle(log);
    ::CloseHandle(err_r);
    if (auto s = weak.lock()) {
      std::lock_guard<std::mutex> lock(s->m);
      s->err_done = true;
      s->cv.notify_all();
    }
  }).detach();
  return true;
}

int64_t IdOf(CefRefPtr<CefDictionaryValue> d) {
  if (!d->HasKey("id")) return -1;
  if (d->GetType("id") == VTYPE_INT) return d->GetInt("id");
  if (d->GetType("id") == VTYPE_DOUBLE) return static_cast<int64_t>(d->GetDouble("id"));
  if (d->GetType("id") == VTYPE_STRING) { try { return std::stoll(d->GetString("id").ToString()); } catch (...) {} }
  return -1;
}

std::string Reply(CefRefPtr<CefValue> id, const std::string& body) {
  return "{\"jsonrpc\":\"2.0\",\"id\":" + JsonValue(id) + "," + body + "}";
}

// Server → client requests: answer the harmless ones, refuse sampling.
std::string AnswerServerRequest(CefRefPtr<CefDictionaryValue> d) {
  const std::string method = d->GetString("method");
  auto id = d->GetValue("id");
  if (method == "ping") return Reply(id, "\"result\":{}");
  if (method == "roots/list") return Reply(id, "\"result\":{\"roots\":[]}");
  if (method == "elicitation/create") return Reply(id, "\"result\":{\"action\":\"decline\"}");
  return Reply(id, "\"error\":{\"code\":-32601,\"message\":\"Not supported by ROOTED\"}");
}

void HandleLine(const std::shared_ptr<Session>& s, const std::string& line) {
  auto v = CefParseJSON(line, JSON_PARSER_RFC);
  if (!v || v->GetType() != VTYPE_DICTIONARY) return;  // logs on stdout are ignored
  auto d = v->GetDictionary();
  if (d->HasKey("method")) {
    if (d->HasKey("id")) WriteLine(s, AnswerServerRequest(d));
    else if (d->GetString("method").ToString() == "notifications/tools/list_changed") {
      std::lock_guard<std::mutex> lock(s->m);
      s->tools_json.clear();
    }
    return;
  }
  const int64_t id = IdOf(d);
  if (id < 0) return;
  std::lock_guard<std::mutex> lock(s->m);
  s->responses[id] = line;
  s->cv.notify_all();
}

// ---------------------------------------------------------------- HTTP
struct HttpResult { DWORD status = 0; std::string body, content_type, session; std::string error; };

bool HttpPost(const std::shared_ptr<Session>& s, const std::string& payload, int64_t want_id, HttpResult* out, int timeout_ms) {
  const std::wstring url = W(Expand(s->config->GetString("url").ToString()));
  URL_COMPONENTS parts{sizeof(parts)};
  wchar_t host[256] = {}, path[2048] = {};
  parts.lpszHostName = host; parts.dwHostNameLength = 256;
  parts.lpszUrlPath = path; parts.dwUrlPathLength = 2048;
  wchar_t extra[2048] = {};
  parts.lpszExtraInfo = extra; parts.dwExtraInfoLength = 2048;
  if (!::WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) { out->error = "Некорректный URL сервера"; return false; }
  const bool https = parts.nScheme == INTERNET_SCHEME_HTTPS;
  if (!https && wcscmp(host, L"localhost") != 0 && wcscmp(host, L"127.0.0.1") != 0) { out->error = "Удалённый MCP только по HTTPS (http разрешён для localhost)"; return false; }
  HINTERNET session = nullptr;
  {
    std::lock_guard<std::mutex> lock(s->m);
    if (s->dead) { out->error = "Остановлено"; return false; }
    if (!s->http_session) s->http_session = ::WinHttpOpen(L"ROOTED-MCP/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    session = s->http_session;
  }
  if (!session) { out->error = "WinHTTP недоступен"; return false; }
  ::WinHttpSetTimeouts(session, 15000, 15000, 30000, timeout_ms);
  HINTERNET connect = ::WinHttpConnect(session, host, parts.nPort, 0);
  if (!connect) { out->error = "Нет соединения с сервером"; return false; }
  const std::wstring full = std::wstring(path) + extra;
  HINTERNET request = ::WinHttpOpenRequest(connect, L"POST", full.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0);
  if (!request) { ::WinHttpCloseHandle(connect); out->error = "Не удалось создать запрос"; return false; }
  std::wstring headers = L"Content-Type: application/json\r\nAccept: application/json, text/event-stream\r\nMCP-Protocol-Version: " + W(kProtocol) + L"\r\n";
  {
    std::lock_guard<std::mutex> lock(s->m);
    if (!s->session_header.empty()) headers += L"Mcp-Session-Id: " + W(s->session_header) + L"\r\n";
  }
  auto add = [&](CefRefPtr<CefDictionaryValue> d) {
    if (!d) return;
    CefDictionaryValue::KeyList keys;
    d->GetKeys(keys);
    for (const auto& k : keys) {
      const std::string value = Expand(d->GetString(k).ToString());
      if (value.find_first_of("\r\n") != std::string::npos || k.ToString().find_first_of("\r\n:") != std::string::npos) continue;
      headers += k.ToWString() + L": " + W(value) + L"\r\n";
    }
  };
  add(s->config->GetDictionary("headers"));
  add(s->config->GetDictionary("secretHeaders"));
  bool ok = ::WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(-1L), const_cast<char*>(payload.data()), static_cast<DWORD>(payload.size()), static_cast<DWORD>(payload.size()), 0) &&
            ::WinHttpReceiveResponse(request, nullptr);
  if (ok) {
    DWORD status = 0, size = sizeof(status);
    ::WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    out->status = status;
    auto header = [&](const wchar_t* name) {
      DWORD bytes = 0;
      ::WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, name, WINHTTP_NO_OUTPUT_BUFFER, &bytes, WINHTTP_NO_HEADER_INDEX);
      if (!bytes) return std::string();
      std::wstring value(bytes / sizeof(wchar_t), L'\0');
      if (!::WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, name, value.data(), &bytes, WINHTTP_NO_HEADER_INDEX)) return std::string();
      value.resize(bytes / sizeof(wchar_t));
      return U(value);
    };
    out->content_type = header(L"Content-Type");
    out->session = header(L"Mcp-Session-Id");
    const bool sse = out->content_type.find("text/event-stream") != std::string::npos;
    std::string pending;
    for (;;) {
      DWORD available = 0;
      if (!::WinHttpQueryDataAvailable(request, &available) || !available) break;
      std::string chunk(available, '\0');
      DWORD read = 0;
      if (!::WinHttpReadData(request, chunk.data(), available, &read) || !read) break;
      chunk.resize(read);
      if (!sse) { out->body += chunk; if (out->body.size() > 32 * 1024 * 1024) break; continue; }
      // SSE: events are separated by a blank line; "data:" lines concatenate.
      pending += chunk;
      bool found = false;
      for (size_t end = pending.find("\n\n"); end != std::string::npos; end = pending.find("\n\n")) {
        std::string event = pending.substr(0, end);
        pending.erase(0, end + 2);
        std::string data;
        size_t at = 0;
        while (at <= event.size()) {
          size_t nl = event.find('\n', at);
          std::string line = event.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
          if (!line.empty() && line.back() == '\r') line.pop_back();
          if (line.rfind("data:", 0) == 0) { if (!data.empty()) data += "\n"; data += line.substr(line.size() > 5 && line[5] == ' ' ? 6 : 5); }
          if (nl == std::string::npos) break;
          at = nl + 1;
        }
        if (data.empty()) continue;
        auto v = CefParseJSON(data, JSON_PARSER_RFC);
        if (v && v->GetType() == VTYPE_DICTIONARY && !v->GetDictionary()->HasKey("method") && IdOf(v->GetDictionary()) == want_id) {
          out->body = data;
          found = true;
          break;
        }
      }
      // Normalise CRLF event separators.
      for (size_t crlf = pending.find("\r\n\r\n"); crlf != std::string::npos; crlf = pending.find("\r\n\r\n")) pending.replace(crlf, 4, "\n\n");
      if (found) break;
    }
  } else {
    out->error = "Сервер не отвечает (WinHTTP " + std::to_string(::GetLastError()) + ")";
  }
  ::WinHttpCloseHandle(request);
  ::WinHttpCloseHandle(connect);
  return ok;
}

// ---------------------------------------------------------------- JSON-RPC
std::string Request(const std::shared_ptr<Session>& s, const std::string& method, const std::string& params, int timeout_ms, std::string* error) {
  const int64_t id = s->next_id++;
  const std::string payload = "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) + ",\"method\":\"" + method + "\",\"params\":" + (params.empty() ? "{}" : params) + "}";
  std::string raw;
  if (s->config->GetString("transport").ToString() == "http") {
    HttpResult r;
    if (!HttpPost(s, payload, id, &r, timeout_ms)) { *error = r.error; return ""; }
    if (!r.session.empty()) { std::lock_guard<std::mutex> lock(s->m); s->session_header = r.session; }
    if (r.status == 401 || r.status == 403) { *error = "Сервер отклонил авторизацию (HTTP " + std::to_string(r.status) + "): проверьте токен"; return ""; }
    if (r.status == 404 && method != "initialize") { std::lock_guard<std::mutex> lock(s->m); s->initialized = false; s->session_header.clear(); *error = "Сессия MCP истекла, повторите"; return ""; }
    if (r.status >= 400) { *error = "HTTP " + std::to_string(r.status) + ": " + r.body.substr(0, 300); return ""; }
    raw = r.body;
    // A JSON batch answer: pick ours.
    if (!raw.empty() && raw[0] == '[') {
      auto v = CefParseJSON(raw, JSON_PARSER_RFC);
      raw.clear();
      if (v && v->GetType() == VTYPE_LIST)
        for (size_t i = 0; i < v->GetList()->GetSize(); ++i)
          if (auto d = v->GetList()->GetDictionary(i); d && IdOf(d) == id) { auto one = CefValue::Create(); one->SetDictionary(d->Copy(false)); raw = JsonValue(one); }
    }
    if (raw.empty()) { *error = "Пустой ответ сервера"; return ""; }
  } else {
    WriteLine(s, payload);
    std::unique_lock<std::mutex> lock(s->m);
    const bool done = s->cv.wait_for(lock, std::chrono::milliseconds(timeout_ms), [&] { return s->dead || s->responses.count(id); });
    if (s->responses.count(id)) { raw = s->responses[id]; s->responses.erase(id); }
    else {
      std::string tail = s->stderr_tail.size() > 600 ? s->stderr_tail.substr(s->stderr_tail.size() - 600) : s->stderr_tail;
      *error = (done ? (s->error.empty() ? std::string("Процесс MCP-сервера завершился") : s->error) : "Таймаут ответа MCP (" + std::to_string(timeout_ms / 1000) + " с)") + (tail.empty() ? "" : ". stderr: " + tail);
      return "";
    }
  }
  auto v = CefParseJSON(raw, JSON_PARSER_RFC);
  if (!v || v->GetType() != VTYPE_DICTIONARY) { *error = "Некорректный JSON-RPC ответ"; return ""; }
  auto d = v->GetDictionary();
  if (auto e = d->GetDictionary("error")) { *error = "MCP " + std::to_string(e->GetInt("code")) + ": " + e->GetString("message").ToString(); return ""; }
  auto result = d->GetValue("result");
  return result ? JsonValue(result) : "{}";
}

void Notify(const std::shared_ptr<Session>& s, const std::string& method) {
  const std::string payload = "{\"jsonrpc\":\"2.0\",\"method\":\"" + method + "\"}";
  if (s->config->GetString("transport").ToString() == "http") { HttpResult r; HttpPost(s, payload, -2, &r, 15000); }
  else WriteLine(s, payload);
}

// Runtime copy: config + secrets mapped onto env / headers.
CefRefPtr<CefDictionaryValue> Runtime(CefRefPtr<CefDictionaryValue> server) {
  // Multi-account: overlay the active extra account (secrets, plain values,
  // env/headers) over the server definition. Primary = top-level fields.
  const std::string active_account = server->GetString("activeAccount");
  if (auto acc = FindAccount(server, active_account)) {
    auto merged = server->Copy(false);
    auto env = merged->GetDictionary("env") ? merged->GetDictionary("env")->Copy(false) : CefDictionaryValue::Create();
    auto headers = merged->GetDictionary("headers") ? merged->GetDictionary("headers")->Copy(false) : CefDictionaryValue::Create();
    // The primary account's plain field values must not leak into another
    // account — except shared app-level fields the account left empty.
    auto acc_values = acc->GetDictionary("values");
    if (auto fields = FieldsOf(merged))
      for (size_t i = 0; i < fields->GetSize(); ++i)
        if (auto f = fields->GetDictionary(i); f && !f->GetBool("secret")) {
          if (f->GetBool("shared") && !(acc_values && !acc_values->GetString(f->GetString("key")).ToString().empty())) continue;
          if (f->HasKey("env")) env->Remove(f->GetString("env"));
          if (f->HasKey("header")) headers->Remove(f->GetString("header"));
        }
    // Per-account state (e.g. the Telegram session file) lives next to the
    // primary one: "{dataDir}\mcp\telegram\session-<account>".
    {
      CefDictionaryValue::KeyList keys;
      env->GetKeys(keys);
      for (const auto& k : keys) {
        const std::string v = env->GetString(k);
        if (v.find("{dataDir}") != std::string::npos) env->SetString(k, v + "-" + active_account);
      }
    }
    for (const char* kind : {"env", "headers"})
      if (auto plain = acc->GetDictionary(kind)) {
        CefDictionaryValue::KeyList keys;
        plain->GetKeys(keys);
        for (const auto& k : keys) (std::string(kind) == "env" ? env : headers)->SetString(k, plain->GetString(k));
      }
    merged->SetDictionary("env", env);
    merged->SetDictionary("headers", headers);
    auto acc_secrets = acc->GetDictionary("secrets") ? acc->GetDictionary("secrets")->Copy(false) : CefDictionaryValue::Create();
    auto merged_values = acc_values ? acc_values->Copy(false) : CefDictionaryValue::Create();
    // Shared fields the account did not override come from the primary account.
    if (auto fields = FieldsOf(server))
      for (size_t i = 0; i < fields->GetSize(); ++i)
        if (auto f = fields->GetDictionary(i); f && f->GetBool("shared") && PrimaryHas(server, f)) {
          const std::string key = f->GetString("key");
          auto target = f->GetBool("secret") ? acc_secrets : merged_values;
          if (target->GetString(key).ToString().empty())
            target->SetString(key, server->GetDictionary(f->GetBool("secret") ? "secrets" : "values")->GetString(key));
        }
    merged->SetDictionary("secrets", acc_secrets);
    merged->SetDictionary("values", merged_values);
    merged->SetString("accountName", acc->GetString("label"));
    server = merged;
  }
  auto c = server->Copy(false);
  // Built-in presets always launch the target shipped with this browser
  // (e.g. Steam moved from a third-party npm package to mcp\steam-mcp.mjs).
  if (auto preset = Preset(server->GetString("preset"))) {
    if (preset->HasKey("command")) c->SetString("command", preset->GetString("command"));
    if (auto a = preset->GetList("args")) c->SetList("args", a->Copy()); else c->Remove("args");
    if (auto f = preset->GetList("fields")) c->SetList("fields", f->Copy());
    if (auto b = preset->GetList("browserCookies")) c->SetList("browserCookies", b->Copy());
  }
  auto secrets = server->GetDictionary("secrets");
  auto secret_env = CefDictionaryValue::Create(), secret_headers = CefDictionaryValue::Create();
  auto fields = server->GetList("fields");
  if (secrets && fields)
    for (size_t i = 0; i < fields->GetSize(); ++i) {
      auto f = fields->GetDictionary(i);
      if (!f) continue;
      const std::string key = f->GetString("key"), value = secrets->GetString(key);
      if (value.empty()) continue;
      std::string tpl = f->GetString("template");
      std::string final_value = value;
      if (!tpl.empty()) { const size_t at = tpl.find("{value}"); final_value = at == std::string::npos ? tpl : tpl.replace(at, 7, value); }
      if (f->HasKey("env")) secret_env->SetString(f->GetString("env"), final_value);
      if (f->HasKey("header")) secret_headers->SetString(f->GetString("header"), final_value);
    }
  // Custom servers: secrets keyed "env:NAME" / "header:NAME".
  if (secrets) {
    CefDictionaryValue::KeyList keys;
    secrets->GetKeys(keys);
    for (const auto& k : keys) {
      const std::string key = k;
      if (key.rfind("env:", 0) == 0) secret_env->SetString(key.substr(4), secrets->GetString(k));
      if (key.rfind("header:", 0) == 0) secret_headers->SetString(key.substr(7), secrets->GetString(k));
    }
  }
  c->SetDictionary("secretEnv", secret_env);
  c->SetDictionary("secretHeaders", secret_headers);
  c->Remove("secrets");
  return c;
}

// Cookie header of the user's ROOTED login for a site (presets with
// "browserCookies"). Runs on an MCP worker thread; the visitor runs on UI.
struct CookieWait { std::mutex m; std::condition_variable cv; bool done = false; std::string header; };
class CookieGrab : public CefCookieVisitor {
 public:
  explicit CookieGrab(std::shared_ptr<CookieWait> w) : w_(std::move(w)) {}
  ~CookieGrab() override { std::lock_guard<std::mutex> l(w_->m); w_->done = true; w_->cv.notify_all(); }
  bool Visit(const CefCookie& c, int, int, bool&) override {
    std::lock_guard<std::mutex> l(w_->m);
    if (w_->header.size() < 16384) {
      if (!w_->header.empty()) w_->header += "; ";
      w_->header += CefString(&c.name).ToString() + "=" + CefString(&c.value).ToString();
    }
    return true;
  }
 private:
  std::shared_ptr<CookieWait> w_;
  IMPLEMENT_REFCOUNTING(CookieGrab);
};
std::string BrowserCookieHeader(const std::string& url) {
  if (CefCurrentlyOn(TID_UI)) return "";  // would deadlock: the visitor needs the UI thread
  auto manager = CefCookieManager::GetGlobalManager(nullptr);
  if (!manager) return "";
  auto wait = std::make_shared<CookieWait>();
  if (!manager->VisitUrlCookies(url, true, new CookieGrab(wait))) return "";
  std::unique_lock<std::mutex> lock(wait->m);
  wait->cv.wait_for(lock, std::chrono::seconds(3), [&] { return wait->done; });
  return wait->header;
}

std::shared_ptr<Session> Connect(const std::string& id, std::string* error) {
  std::shared_ptr<Session> s;
  {
    std::lock_guard<std::mutex> lock(g_sessions_mutex);
    if (g_shutdown) { *error = "Браузер закрывается"; return nullptr; }
    auto it = g_sessions.find(id);
    if (it != g_sessions.end() && !it->second->dead) s = it->second;
    if (!s) {
      CefRefPtr<CefDictionaryValue> server;
      { std::lock_guard<std::mutex> c(g_config_mutex); server = FindServer(id); if (server) server = Runtime(server); }
      if (!server) { *error = "MCP-сервер не найден: " + id; return nullptr; }
      if (!server->GetBool("enabled")) { *error = "MCP-сервер выключен: " + id + ". Пользователь должен включить его (кнопка в чате или Настройки → MCP)."; return nullptr; }
      s = std::make_shared<Session>();
      s->id = id;
      s->config = server;
      s->server_name = server->GetString("name");
      g_sessions[id] = s;
    }
  }
  std::lock_guard<std::mutex> init(s->init_m);
  if (s->initialized) return s;
  if (s->config->GetString("transport").ToString() != "http" && !s->process) {
    if (auto cookies = s->config->GetList("browserCookies")) {
      auto env = s->config->GetDictionary("secretEnv") ? s->config->GetDictionary("secretEnv")->Copy(false) : CefDictionaryValue::Create();
      for (size_t i = 0; i < cookies->GetSize(); ++i) {
        auto c = cookies->GetDictionary(i);
        if (!c) continue;
        const std::string header = BrowserCookieHeader(c->GetString("url"));
        if (!header.empty() && header.find_first_of("\r\n") == std::string::npos) env->SetString(c->GetString("env"), header);
      }
      s->config->SetDictionary("secretEnv", env);
    }
    if (!StartProcess(s, error)) { s->Kill(); return nullptr; }
  }
  // First npx start downloads the package: allow a long first handshake.
  const std::string result = Request(s, "initialize",
      std::string("{\"protocolVersion\":\"") + kProtocol + "\",\"capabilities\":{},\"clientInfo\":{\"name\":\"ROOTED Browser\",\"version\":\"1.0\"}}", 180000, error);
  if (result.empty()) { s->Kill(); return nullptr; }
  Notify(s, "notifications/initialized");
  s->initialized = true;
  return s;
}

std::string ListTools(const std::shared_ptr<Session>& s, std::string* error) {
  { std::lock_guard<std::mutex> lock(s->m); if (!s->tools_json.empty()) return s->tools_json; }
  auto all = CefListValue::Create();
  std::string cursor;
  for (int page = 0; page < 10; ++page) {
    const std::string params = cursor.empty() ? "{}" : "{\"cursor\":" + JsonValue([&] { auto v = CefValue::Create(); v->SetString(cursor); return v; }()) + "}";
    const std::string raw = Request(s, "tools/list", params, 60000, error);
    if (raw.empty()) return "";
    auto v = CefParseJSON(raw, JSON_PARSER_RFC);
    if (!v || v->GetType() != VTYPE_DICTIONARY) break;
    auto tools = v->GetDictionary()->GetList("tools");
    for (size_t i = 0; tools && i < tools->GetSize() && all->GetSize() < 256; ++i) all->SetDictionary(all->GetSize(), tools->GetDictionary(i)->Copy(false));
    cursor = v->GetDictionary()->GetString("nextCursor");
    if (cursor.empty()) break;
  }
  auto v = CefValue::Create();
  v->SetList(all);
  const std::string json = JsonValue(v);
  std::lock_guard<std::mutex> lock(s->m);
  s->tools_json = json;
  return json;
}

void Drop(const std::string& id) {
  std::shared_ptr<Session> s;
  {
    std::lock_guard<std::mutex> lock(g_sessions_mutex);
    auto it = g_sessions.find(id);
    if (it != g_sessions.end()) { s = it->second; g_sessions.erase(it); }
  }
  if (s) s->Kill();
}

void Fail(CefRefPtr<Callback> cb, const std::string& message) { cb->Failure(-1, message); }

void Worker(std::function<void()> work) {
  std::thread([work = std::move(work)] { try { work(); } catch (...) {} }).detach();
}

// ---------------------------------------------------------------- commands
CefRefPtr<CefDictionaryValue> ListPayload() {
  auto out = CefDictionaryValue::Create();
  auto servers = CefListValue::Create();
  {
    std::lock_guard<std::mutex> lock(g_config_mutex);
    auto list = Config()->GetList("servers");
    for (size_t i = 0; list && i < list->GetSize(); ++i) {
      auto masked = Masked(list->GetDictionary(i));
      const std::string id = masked->GetString("id");
      std::lock_guard<std::mutex> s(g_sessions_mutex);
      auto it = g_sessions.find(id);
      masked->SetString("status", it == g_sessions.end() ? "idle" : it->second->dead ? "stopped" : it->second->initialized ? "connected" : "starting");
      servers->SetDictionary(servers->GetSize(), masked);
    }
  }
  out->SetList("servers", servers);
  out->SetList("presets", Presets()->Copy());
  out->SetBool("node", !Resolve(L"npx").empty());
  return out;
}

bool SaveServer(CefRefPtr<CefDictionaryValue> d, std::string* id_out, std::string* error) {
  auto in = d->GetDictionary("server");
  if (!in) { *error = "Нет данных сервера"; return false; }
  const bool consent = d->GetBool("consent");
  std::string preset_id = in->GetString("preset");
  auto preset = preset_id.empty() ? nullptr : Preset(preset_id);
  if (!preset_id.empty() && !preset) { *error = "Неизвестный пресет"; return false; }
  std::string id = in->GetString("id");
  if (id.empty()) id = preset ? preset_id : "custom-" + std::to_string(::GetTickCount64() % 1000000);
  if (!ValidId(id)) { *error = "Некорректный id (латиница, цифры, - и _)"; return false; }
  std::lock_guard<std::mutex> lock(g_config_mutex);
  size_t index = 0;
  auto existing = FindServer(id, &index);
  auto server = CefDictionaryValue::Create();
  server->SetString("id", id);
  if (preset) {
    server->SetString("preset", preset_id);
    server->SetString("name", preset->GetString("name"));
    server->SetString("transport", preset->GetString("transport"));
    for (const char* k : {"command", "url"}) if (preset->HasKey(k)) server->SetString(k, preset->GetString(k));
    if (auto a = preset->GetList("args")) server->SetList("args", a->Copy());
    server->SetList("fields", preset->GetList("fields")->Copy());
    auto env = preset->GetDictionary("env") ? preset->GetDictionary("env")->Copy(false) : CefDictionaryValue::Create();
    auto values = in->GetDictionary("values");
    auto fields = preset->GetList("fields");
    auto secrets = existing && existing->GetDictionary("secrets") ? existing->GetDictionary("secrets")->Copy(false) : CefDictionaryValue::Create();
    for (size_t i = 0; fields && i < fields->GetSize(); ++i) {
      auto f = fields->GetDictionary(i);
      const std::string key = f->GetString("key");
      std::string value = values ? values->GetString(key).ToString() : "";
      if (value.size() > 8192 || value.find_first_of("\r\n") != std::string::npos) { *error = "Слишком длинное или многострочное значение: " + key; return false; }
      if (f->GetBool("secret")) {
        if (value == kKeep) continue;
        if (value.empty()) secrets->Remove(key); else secrets->SetString(key, value);
        if (f->GetBool("required") && !secrets->HasKey(key)) { *error = "Заполните поле «" + f->GetString("label").ToString() + "»"; return false; }
      } else {
        if (f->GetBool("required") && value.empty()) { *error = "Заполните поле «" + f->GetString("label").ToString() + "»"; return false; }
        if (f->HasKey("env") && !value.empty()) env->SetString(f->GetString("env"), value);
        if (f->HasKey("header") && !value.empty()) {
          auto h = server->GetDictionary("headers") ? server->GetDictionary("headers") : CefDictionaryValue::Create();
          h->SetString(f->GetString("header"), value); server->SetDictionary("headers", h);
        }
      }
    }
    // Non-secret values are echoed back to the form on edit.
    auto plain = CefDictionaryValue::Create();
    for (size_t i = 0; fields && i < fields->GetSize(); ++i) {
      auto f = fields->GetDictionary(i);
      if (!f->GetBool("secret") && values && values->HasKey(f->GetString("key"))) plain->SetString(f->GetString("key"), values->GetString(f->GetString("key")));
    }
    server->SetDictionary("values", plain);
    server->SetDictionary("env", env);
    server->SetDictionary("secrets", secrets);
    server->SetList("permissions", preset->GetList("permissions") ? preset->GetList("permissions")->Copy() : CefListValue::Create());
  } else {
    const std::string transport = in->GetString("transport") == "http" ? "http" : "stdio";
    std::string name = in->GetString("name");
    if (name.empty() || name.size() > 80) { *error = "Укажите имя сервера (до 80 символов)"; return false; }
    server->SetString("name", name);
    server->SetString("transport", transport);
    if (transport == "http") {
      const std::string url = in->GetString("url");
      if (url.rfind("https://", 0) != 0 && url.rfind("http://localhost", 0) != 0 && url.rfind("http://127.0.0.1", 0) != 0) { *error = "URL должен начинаться с https:// (http — только localhost)"; return false; }
      server->SetString("url", url);
    } else {
      const std::string command = in->GetString("command");
      if (command.empty() || command.size() > 1024) { *error = "Укажите команду запуска"; return false; }
      server->SetString("command", command);
      auto args = CefListValue::Create();
      if (auto a = in->GetList("args")) for (size_t i = 0; i < a->GetSize() && i < 64; ++i) args->SetString(i, a->GetString(i));
      server->SetList("args", args);
    }
    // env/headers: {NAME:{value, secret}}; secret values go to the DPAPI map.
    auto secrets = existing && existing->GetDictionary("secrets") ? existing->GetDictionary("secrets")->Copy(false) : CefDictionaryValue::Create();
    for (const char* kind : {"env", "headers"}) {
      auto plain = CefDictionaryValue::Create();
      const std::string prefix = std::string(kind) == "env" ? "env:" : "header:";
      std::set<std::string> keep;
      if (auto m = in->GetDictionary(kind)) {
        CefDictionaryValue::KeyList keys;
        m->GetKeys(keys);
        for (const auto& k : keys) {
          auto item = m->GetDictionary(k);
          if (!item) continue;
          const std::string name_k = k, value = item->GetString("value");
          if (name_k.empty() || name_k.size() > 128 || name_k.find_first_of("=\r\n:") != std::string::npos) { *error = "Некорректное имя: " + name_k; return false; }
          if (value.find_first_of("\r\n") != std::string::npos) { *error = "Многострочное значение: " + name_k; return false; }
          if (item->GetBool("secret")) {
            keep.insert(prefix + name_k);
            if (value != kKeep) secrets->SetString(prefix + name_k, value);
          } else plain->SetString(name_k, value);
        }
      }
      // Removed secret rows disappear from the store.
      CefDictionaryValue::KeyList all;
      secrets->GetKeys(all);
      for (const auto& k : all) if (k.ToString().rfind(prefix, 0) == 0 && !keep.count(k)) secrets->Remove(k);
      server->SetDictionary(kind, plain);
    }
    server->SetDictionary("secrets", secrets);
  }
  const std::string confirm = in->GetString("confirm");
  server->SetString("confirm", confirm == "all" || confirm == "none" ? confirm : (preset && preset->HasKey("confirm") ? preset->GetString("confirm").ToString() : "writes"));
  // Launch target changed (or new server): explicit consent is mandatory.
  const bool target_changed = !existing || existing->GetString("command") != server->GetString("command") || existing->GetString("url") != server->GetString("url") ||
      JsonValue([&] { auto v = CefValue::Create(); v->SetList(existing ? (existing->GetList("args") ? existing->GetList("args")->Copy() : CefListValue::Create()) : CefListValue::Create()); return v; }()) !=
      JsonValue([&] { auto v = CefValue::Create(); v->SetList(server->GetList("args") ? server->GetList("args")->Copy() : CefListValue::Create()); return v; }());
  if (target_changed && !consent) { *error = "Нужно явное согласие пользователя на запуск этого MCP-сервера"; return false; }
  // Multi-account: editing the primary account keeps the extra accounts,
  // the active selection and the AI-switch option.
  if (existing) {
    if (auto accounts = existing->GetList("accounts")) server->SetList("accounts", accounts->Copy());
    for (const char* k : {"activeAccount", "accountLabel"}) if (existing->HasKey(k)) server->SetString(k, existing->GetString(k));
    if (existing->HasKey("aiSwitch")) server->SetBool("aiSwitch", existing->GetBool("aiSwitch"));
  }
  server->SetBool("enabled", consent ? true : existing && existing->GetBool("enabled"));
  server->SetDouble("consentAt", consent ? static_cast<double>(std::time(nullptr)) : existing ? existing->GetDouble("consentAt") : 0);
  auto list = Config()->GetList("servers");
  if (existing) list->SetDictionary(index, server); else list->SetDictionary(list->GetSize(), server);
  if (!SaveConfig()) { *error = "Не удалось сохранить (DPAPI)"; return false; }
  *id_out = id;
  return true;
}

// Multi-account: add or edit one extra account of an existing server. The
// launch target does not change, so the server's consent stays valid.
bool SaveAccount(CefRefPtr<CefDictionaryValue> d, std::string* error) {
  const std::string id = d->GetString("id");
  auto in = d->GetDictionary("account");
  if (!in) { *error = "Нет данных аккаунта"; return false; }
  std::string label = in->GetString("label");
  if (label.empty() || label.size() > 120) { *error = "Укажите название аккаунта (до 120 символов)"; return false; }
  if (label.find_first_of("\r\n") != std::string::npos) { *error = "Название аккаунта в одну строку"; return false; }
  std::lock_guard<std::mutex> lock(g_config_mutex);
  auto server = FindServer(id);
  if (!server) { *error = "Сервер не найден"; return false; }
  std::string account = in->GetString("id");
  if (account == "main") { server->SetString("accountLabel", label); if (!SaveConfig()) { *error = "Не удалось сохранить (DPAPI)"; return false; } return true; }
  if (account.empty()) account = "acc" + std::to_string(::GetTickCount64() % 100000000);
  if (!ValidId(account)) { *error = "Некорректный id аккаунта"; return false; }
  auto list = server->GetList("accounts") ? server->GetList("accounts")->Copy() : CefListValue::Create();
  size_t index = 0;
  auto existing = FindAccount(server, account, &index);
  if (!existing && list->GetSize() >= 32) { *error = "Не больше 32 аккаунтов на сервер"; return false; }
  auto acc = CefDictionaryValue::Create();
  acc->SetString("id", account);
  acc->SetString("label", label);
  auto secrets = existing && existing->GetDictionary("secrets") ? existing->GetDictionary("secrets")->Copy(false) : CefDictionaryValue::Create();
  auto env = CefDictionaryValue::Create(), headers = CefDictionaryValue::Create(), plain = CefDictionaryValue::Create();
  auto fields = FieldsOf(server);
  if (!server->GetString("preset").empty() && fields) {
    auto values = in->GetDictionary("values");
    for (size_t i = 0; i < fields->GetSize(); ++i) {
      auto f = fields->GetDictionary(i);
      if (!f) continue;
      const std::string key = f->GetString("key");
      const std::string value = values ? values->GetString(key).ToString() : "";
      if (value.size() > 8192 || value.find_first_of("\r\n") != std::string::npos) { *error = "Слишком длинное или многострочное значение: " + key; return false; }
      const bool inherited = f->GetBool("shared") && PrimaryHas(server, f);
      if (f->GetBool("secret")) {
        if (value == kKeep) continue;
        if (value.empty()) secrets->Remove(key); else secrets->SetString(key, value);
        if (f->GetBool("required") && !secrets->HasKey(key) && !inherited) { *error = "Заполните поле «" + f->GetString("label").ToString() + "»"; return false; }
      } else {
        if (f->GetBool("required") && value.empty() && !inherited) { *error = "Заполните поле «" + f->GetString("label").ToString() + "»"; return false; }
        if (!value.empty()) {
          plain->SetString(key, value);
          if (f->HasKey("env")) env->SetString(f->GetString("env"), value);
          if (f->HasKey("header")) headers->SetString(f->GetString("header"), value);
        }
      }
    }
  } else {
    for (const char* kind : {"env", "headers"}) {
      const std::string prefix = std::string(kind) == "env" ? "env:" : "header:";
      std::set<std::string> keep;
      auto target = std::string(kind) == "env" ? env : headers;
      if (auto m = in->GetDictionary(kind)) {
        CefDictionaryValue::KeyList keys;
        m->GetKeys(keys);
        for (const auto& k : keys) {
          auto item = m->GetDictionary(k);
          if (!item) continue;
          const std::string name_k = k, value = item->GetString("value");
          if (name_k.empty() || name_k.size() > 128 || name_k.find_first_of("=\r\n:") != std::string::npos) { *error = "Некорректное имя: " + name_k; return false; }
          if (value.find_first_of("\r\n") != std::string::npos) { *error = "Многострочное значение: " + name_k; return false; }
          if (item->GetBool("secret")) { keep.insert(prefix + name_k); if (value != kKeep) secrets->SetString(prefix + name_k, value); }
          else target->SetString(name_k, value);
        }
      }
      CefDictionaryValue::KeyList all;
      secrets->GetKeys(all);
      for (const auto& k : all) if (k.ToString().rfind(prefix, 0) == 0 && !keep.count(k)) secrets->Remove(k);
    }
  }
  acc->SetDictionary("secrets", secrets);
  acc->SetDictionary("env", env);
  acc->SetDictionary("headers", headers);
  acc->SetDictionary("values", plain);
  if (existing) list->SetDictionary(index, acc); else list->SetDictionary(list->GetSize(), acc);
  server->SetList("accounts", list);
  if (d->GetBool("activate")) server->SetString("activeAccount", account);
  if (!SaveConfig()) { *error = "Не удалось сохранить (DPAPI)"; return false; }
  return true;
}

// Account list for the model: labels and plain values only, never secrets.
CefRefPtr<CefDictionaryValue> AccountsPayload(const std::string& only) {
  auto out = CefDictionaryValue::Create();
  auto servers = CefListValue::Create();
  std::lock_guard<std::mutex> lock(g_config_mutex);
  auto list = Config()->GetList("servers");
  for (size_t i = 0; list && i < list->GetSize(); ++i) {
    auto s = list->GetDictionary(i);
    if (!s || (!only.empty() && s->GetString("id").ToString() != only)) continue;
    auto item = CefDictionaryValue::Create();
    item->SetString("server", s->GetString("id"));
    item->SetString("name", s->GetString("name"));
    item->SetBool("enabled", s->GetBool("enabled"));
    item->SetBool("aiCanSwitch", s->GetBool("aiSwitch"));
    const std::string active = FindAccount(s, s->GetString("activeAccount")) ? s->GetString("activeAccount").ToString() : "main";
    item->SetString("active", active);
    auto accounts = CefListValue::Create();
    auto primary = CefDictionaryValue::Create();
    primary->SetString("id", "main");
    primary->SetString("label", s->HasKey("accountLabel") ? s->GetString("accountLabel").ToString() : "Основной");
    if (auto v = s->GetDictionary("values")) primary->SetDictionary("values", v->Copy(false));
    primary->SetBool("active", active == "main");
    accounts->SetDictionary(0, primary);
    if (auto extra = s->GetList("accounts"))
      for (size_t j = 0; j < extra->GetSize(); ++j)
        if (auto a = extra->GetDictionary(j)) {
          auto m = CefDictionaryValue::Create();
          m->SetString("id", a->GetString("id"));
          m->SetString("label", a->GetString("label"));
          if (auto v = a->GetDictionary("values")) m->SetDictionary("values", v->Copy(false));
          m->SetBool("active", active == a->GetString("id").ToString());
          accounts->SetDictionary(accounts->GetSize(), m);
        }
    item->SetList("accounts", accounts);
    servers->SetDictionary(servers->GetSize(), item);
  }
  out->SetList("servers", servers);
  return out;
}

void ToolsCommand(CefRefPtr<Callback> cb) {
  std::vector<std::string> ids;
  {
    std::lock_guard<std::mutex> lock(g_config_mutex);
    auto list = Config()->GetList("servers");
    for (size_t i = 0; list && i < list->GetSize(); ++i)
      if (auto s = list->GetDictionary(i); s && s->GetBool("enabled")) ids.push_back(s->GetString("id"));
  }
  Worker([cb, ids] {
    auto tools = CefListValue::Create(), errors = CefListValue::Create();
    std::vector<std::thread> threads;
    std::mutex out_m;
    for (const auto& id : ids)
      threads.emplace_back([&, id] {
        std::string error;
        auto s = Connect(id, &error);
        std::string list = s ? ListTools(s, &error) : "";
        std::lock_guard<std::mutex> lock(out_m);
        if (list.empty()) {
          auto e = CefDictionaryValue::Create(); e->SetString("server", id); e->SetString("error", error); errors->SetDictionary(errors->GetSize(), e);
          return;
        }
        std::string confirm;
        { std::lock_guard<std::mutex> c(g_config_mutex); if (auto cfg = FindServer(id)) confirm = cfg->GetString("confirm"); }
        auto v = CefParseJSON(list, JSON_PARSER_RFC);
        for (size_t i = 0; v && v->GetType() == VTYPE_LIST && i < v->GetList()->GetSize(); ++i) {
          auto t = v->GetList()->GetDictionary(i);
          auto item = CefDictionaryValue::Create();
          item->SetString("server", id);
          item->SetString("serverName", s->server_name);
          item->SetString("confirm", confirm);
          item->SetString("name", t->GetString("name"));
          item->SetString("description", t->GetString("description").ToString().substr(0, 2000));
          if (auto schema = t->GetDictionary("inputSchema")) item->SetDictionary("inputSchema", schema->Copy(false));
          auto ann = t->GetDictionary("annotations");
          item->SetBool("readOnly", ann && ann->GetBool("readOnlyHint"));
          item->SetBool("destructive", ann && ann->HasKey("destructiveHint") ? ann->GetBool("destructiveHint") : !(ann && ann->GetBool("readOnlyHint")));
          tools->SetDictionary(tools->GetSize(), item);
        }
      });
    for (auto& t : threads) t.join();
    auto out = CefDictionaryValue::Create();
    out->SetList("tools", tools);
    out->SetList("errors", errors);
    cb->Success(Json(out));
  });
}

void CallCommand(CefRefPtr<CefDictionaryValue> d, CefRefPtr<Callback> cb) {
  const std::string id = d->GetString("server"), tool = d->GetString("tool");
  auto args = d->GetDictionary("args");
  const std::string args_json = Json(args ? args->Copy(false) : CefDictionaryValue::Create());
  Worker([cb, id, tool, args_json] {
    std::string error;
    auto s = Connect(id, &error);
    if (!s) { Fail(cb, error); return; }
    auto name = CefValue::Create();
    name->SetString(tool);
    const std::string result = Request(s, "tools/call", "{\"name\":" + JsonValue(name) + ",\"arguments\":" + args_json + "}", 600000, &error);
    if (result.empty()) { Fail(cb, error); return; }
    if (result.size() > 24 * 1024 * 1024) { Fail(cb, "Ответ MCP слишком большой"); return; }
    cb->Success(result);
  });
}


// ---------------------------------------------------------------- files
// Owner: media and archives from MCP services (Telegram downloads, mail
// attachments). The AI may read/list/extract only inside the MCP workspace
// (<profile>\mcp\files) and the user's Downloads folder; it may write only in
// the workspace. Archives go through Windows' own tar.exe (libarchive: zip,
// rar/rar5, 7z, tar.*), which refuses absolute and ".." member paths.
namespace fs = std::filesystem;
fs::path FilesRoot() {
  fs::path p = fs::path(RootedStorage::DataDir()) / L"mcp" / L"files";
  std::error_code ec;
  fs::create_directories(p, ec);
  return p;
}
fs::path DownloadsRoot() {
  PWSTR raw = nullptr;
  fs::path out;
  if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &raw)) && raw) out = raw;
  if (raw) ::CoTaskMemFree(raw);
  return out;
}
std::wstring Lower(std::wstring v) { std::transform(v.begin(), v.end(), v.begin(), ::towlower); return v; }
bool Within(const fs::path& p, const fs::path& root) {
  if (root.empty()) return false;
  std::error_code ec;
  const std::wstring a = Lower(fs::weakly_canonical(p, ec).wstring()), b = Lower(fs::weakly_canonical(root, ec).wstring());
  if (b.empty() || a.compare(0, b.size(), b) != 0) return false;
  return a.size() == b.size() || a[b.size()] == L'\\' || a[b.size()] == L'/';
}
// Resolves a model-supplied path; relative paths are inside the workspace.
bool SafePath(const std::string& raw, bool write, fs::path* out, std::string* error) {
  fs::path p = raw.empty() ? FilesRoot() : fs::path(W(raw));
  if (p.is_relative()) p = FilesRoot() / p;
  std::error_code ec;
  p = fs::weakly_canonical(p, ec);
  if (ec) { *error = "Некорректный путь"; return false; }
  const bool ok = Within(p, FilesRoot()) || (!write && Within(p, DownloadsRoot()));
  if (!ok) { *error = write ? "Запись разрешена только в рабочей папке MCP: " + U(FilesRoot().wstring()) : "Доступны только рабочая папка MCP (" + U(FilesRoot().wstring()) + ") и папка «Загрузки»"; return false; }
  *out = p;
  return true;
}
// Replaces invalid UTF-8 so the JSON reply stays valid.
std::string CleanUtf8(const std::string& in) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size();) {
    const unsigned char c = in[i];
    size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    bool valid = n && i + n <= in.size();
    for (size_t k = 1; valid && k < n; ++k) valid = (static_cast<unsigned char>(in[i + k]) >> 6) == 2;
    if (valid && n == 1 && c < 0x20 && c != '\n' && c != '\r' && c != '\t') valid = false;
    if (valid) { out.append(in, i, n); i += n; } else { out += '?'; ++i; }
  }
  return out;
}
std::string MimeOf(const fs::path& p) {
  const std::wstring e = Lower(p.extension().wstring());
  static const std::map<std::wstring, std::string> m = {
      {L".png", "image/png"}, {L".jpg", "image/jpeg"}, {L".jpeg", "image/jpeg"}, {L".webp", "image/webp"}, {L".gif", "image/gif"}, {L".bmp", "image/bmp"},
      {L".mp4", "video/mp4"}, {L".webm", "video/webm"}, {L".mov", "video/quicktime"}, {L".mp3", "audio/mpeg"}, {L".ogg", "audio/ogg"}, {L".oga", "audio/ogg"}, {L".wav", "audio/wav"},
      {L".pdf", "application/pdf"}, {L".zip", "application/zip"}, {L".rar", "application/vnd.rar"}, {L".7z", "application/x-7z-compressed"},
      {L".tar", "application/x-tar"}, {L".gz", "application/gzip"}, {L".tgz", "application/gzip"}, {L".xz", "application/x-xz"}, {L".bz2", "application/x-bzip2"},
      {L".ipa", "application/zip"}, {L".apk", "application/zip"}, {L".jar", "application/zip"}, {L".docx", "application/zip"}, {L".xlsx", "application/zip"}};
  auto it = m.find(e);
  return it == m.end() ? "" : it->second;
}
// Runs a process (no shell), captures stdout+stderr, kills it on timeout.
bool RunCapture(const std::wstring& cmdline, DWORD timeout_ms, std::string* output, DWORD* code) {
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE r = nullptr, w = nullptr;
  if (!::CreatePipe(&r, &w, &sa, 0)) return false;
  ::SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si{sizeof(si)};
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdOutput = w; si.hStdError = w; si.hStdInput = nullptr;
  PROCESS_INFORMATION pi{};
  std::vector<wchar_t> buf(cmdline.begin(), cmdline.end());
  buf.push_back(0);
  const BOOL ok = ::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, FilesRoot().c_str(), &si, &pi);
  ::CloseHandle(w);
  if (!ok) { ::CloseHandle(r); return false; }
  std::thread reader([r, output] {
    char chunk[8192]; DWORD n = 0;
    while (::ReadFile(r, chunk, sizeof(chunk), &n, nullptr) && n) if (output->size() < 2 * 1024 * 1024) output->append(chunk, n);
    ::CloseHandle(r);
  });
  if (::WaitForSingleObject(pi.hProcess, timeout_ms) == WAIT_TIMEOUT) { ::TerminateProcess(pi.hProcess, 1); *output += "\n[таймаут]"; }
  ::GetExitCodeProcess(pi.hProcess, code);
  reader.join();
  ::CloseHandle(pi.hThread); ::CloseHandle(pi.hProcess);
  return true;
}
std::wstring TarExe() {
  wchar_t dir[MAX_PATH] = {};
  ::GetSystemDirectoryW(dir, MAX_PATH);
  return std::wstring(dir) + L"\\tar.exe";
}
std::wstring QuoteW(const std::wstring& a) { return W(Quote(a)); }
CefRefPtr<CefListValue> Walk(const fs::path& dir, size_t limit) {
  auto list = CefListValue::Create();
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator() && list->GetSize() < limit; it.increment(ec)) {
    if (!it->is_regular_file(ec)) continue;
    auto item = CefDictionaryValue::Create();
    item->SetString("path", U(it->path().wstring()));
    item->SetDouble("size", static_cast<double>(it->file_size(ec)));
    list->SetDictionary(list->GetSize(), item);
  }
  return list;
}
void FilesCommand(CefRefPtr<CefDictionaryValue> d, CefRefPtr<Callback> cb) {
  const std::string op = d->GetString("op");
  const std::string path = d->GetString("path");
  auto num = [&](const char* k) -> double { const auto t = d->GetType(k); return t == VTYPE_INT ? d->GetInt(k) : t == VTYPE_DOUBLE ? d->GetDouble(k) : 0; };
  const int64_t offset = static_cast<int64_t>((std::max)(0.0, num("offset")));
  const int64_t max = static_cast<int64_t>((std::clamp)(num("maxBytes") > 0 ? num("maxBytes") : 100000.0, 1000.0, 1000000.0));
  const std::string dest = d->GetString("dest"), text = d->GetString("text");
  std::vector<std::string> members;
  if (auto l = d->GetList("files")) for (size_t i = 0; i < l->GetSize() && i < 500; ++i) members.push_back(l->GetString(i));
  Worker([cb, op, path, offset, max, dest, text, members] {
    auto out = CefDictionaryValue::Create();
    std::string error;
    std::error_code ec;
    if (op == "roots") {
      out->SetString("workspace", U(FilesRoot().wstring()));
      out->SetString("downloads", U(DownloadsRoot().wstring()));
      cb->Success(Json(out)); return;
    }
    fs::path p;
    const bool write = op == "writeText" || op == "archiveCreate" || op == "delete";
    if (!SafePath(path, write, &p, &error)) { Fail(cb, error); return; }
    if (op == "list") {
      auto list = CefListValue::Create();
      for (auto it = fs::directory_iterator(p, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::directory_iterator() && list->GetSize() < 500; it.increment(ec)) {
        auto item = CefDictionaryValue::Create();
        item->SetString("name", U(it->path().filename().wstring()));
        const bool dir = it->is_directory(ec);
        item->SetBool("dir", dir);
        if (!dir) { item->SetDouble("size", static_cast<double>(it->file_size(ec))); const std::string mime = MimeOf(it->path()); if (!mime.empty()) item->SetString("mime", mime); }
        list->SetDictionary(list->GetSize(), item);
      }
      if (ec) { Fail(cb, "Не удалось открыть папку: " + U(p.wstring())); return; }
      out->SetString("path", U(p.wstring()));
      out->SetList("entries", list);
      cb->Success(Json(out)); return;
    }
    if (op == "read") {
      const auto size = fs::file_size(p, ec);
      if (ec) { Fail(cb, "Файл не найден: " + U(p.wstring())); return; }
      const std::string mime = MimeOf(p);
      out->SetString("path", U(p.wstring()));
      out->SetDouble("size", static_cast<double>(size));
      if (!mime.empty()) out->SetString("mime", mime);
      FILE* f = _wfopen(p.c_str(), L"rb");
      if (!f) { Fail(cb, "Не удалось открыть файл"); return; }
      const bool image = mime.rfind("image/", 0) == 0;
      if (image && size <= 8 * 1024 * 1024) {
        std::string bytes(static_cast<size_t>(size), '\0');
        const size_t n = fread(bytes.data(), 1, bytes.size(), f);
        fclose(f);
        out->SetString("image", CefBase64Encode(bytes.data(), n).ToString());
        cb->Success(Json(out)); return;
      }
      _fseeki64(f, offset, SEEK_SET);
      std::string bytes(static_cast<size_t>(max), '\0');
      const size_t n = fread(bytes.data(), 1, bytes.size(), f);
      fclose(f);
      bytes.resize(n);
      const bool binary = bytes.find('\0') != std::string::npos || (!mime.empty() && mime.rfind("text/", 0) != 0);
      if (binary) {
        out->SetBool("binary", true);
        out->SetString("hint", mime.find("zip") != std::string::npos || mime.find("rar") != std::string::npos || mime.find("7z") != std::string::npos || mime.find("tar") != std::string::npos || mime.find("gzip") != std::string::npos
            ? "Архив: используй fileArchive op=list/extract" : "Двоичный файл: содержимое не показывается");
      } else {
        out->SetString("text", CleanUtf8(bytes));
        out->SetDouble("offset", static_cast<double>(offset));
        out->SetBool("truncated", offset + static_cast<int64_t>(n) < static_cast<int64_t>(size));
      }
      cb->Success(Json(out)); return;
    }
    if (op == "writeText") {
      if (text.size() > 4 * 1024 * 1024) { Fail(cb, "Слишком большой текст"); return; }
      fs::create_directories(p.parent_path(), ec);
      FILE* f = _wfopen(p.c_str(), L"wb");
      if (!f) { Fail(cb, "Не удалось записать файл"); return; }
      fwrite(text.data(), 1, text.size(), f);
      fclose(f);
      out->SetString("path", U(p.wstring()));
      out->SetDouble("size", static_cast<double>(text.size()));
      cb->Success(Json(out)); return;
    }
    if (op == "delete") {
      if (Lower(p.wstring()) == Lower(fs::weakly_canonical(FilesRoot(), ec).wstring())) { Fail(cb, "Рабочую папку целиком удалить нельзя"); return; }
      const auto removed = fs::remove_all(p, ec);
      out->SetDouble("removed", static_cast<double>(removed));
      cb->Success(Json(out)); return;
    }
    if (op == "archiveList" || op == "archiveExtract" || op == "archiveCreate") {
      const std::wstring tar = TarExe();
      if (::GetFileAttributesW(tar.c_str()) == INVALID_FILE_ATTRIBUTES) { Fail(cb, "tar.exe не найден (нужна Windows 10 1803+)"); return; }
      std::wstring cmd;
      fs::path target;
      if (op == "archiveList") cmd = QuoteW(tar) + L" -tvf " + QuoteW(p.wstring());
      else if (op == "archiveExtract") {
        if (!SafePath(dest.empty() ? U((FilesRoot() / (p.stem().wstring() + L"_files")).wstring()) : dest, true, &target, &error)) { Fail(cb, error); return; }
        fs::create_directories(target, ec);
        cmd = QuoteW(tar) + L" -xf " + QuoteW(p.wstring()) + L" -C " + QuoteW(target.wstring());
      } else {
        // archiveCreate: path = output (.zip/.7z/.tar.gz by suffix), files = inputs.
        if (members.empty()) { Fail(cb, "Укажите files — что упаковать"); return; }
        cmd = QuoteW(tar) + L" -a -cf " + QuoteW(p.wstring());
        for (const auto& m : members) {
          fs::path in;
          if (!SafePath(m, false, &in, &error)) { Fail(cb, error); return; }
          cmd += L" -C " + QuoteW(in.parent_path().wstring()) + L" " + QuoteW(in.filename().wstring());
        }
      }
      std::string output;
      DWORD code = 0;
      if (!RunCapture(cmd, 180000, &output, &code)) { Fail(cb, "Не удалось запустить tar.exe"); return; }
      output = CleanUtf8(output);
      if (output.size() > 60000) output = output.substr(0, 60000) + "\n…(обрезано)";
      out->SetInt("exitCode", static_cast<int>(code));
      out->SetString(op == "archiveList" ? "listing" : "log", output);
      if (op == "archiveExtract") { out->SetString("dest", U(target.wstring())); out->SetList("files", Walk(target, 500)); }
      if (op == "archiveCreate") { out->SetString("path", U(p.wstring())); out->SetDouble("size", static_cast<double>(fs::file_size(p, ec))); }
      if (code != 0) out->SetString("error", "tar.exe завершился с кодом " + std::to_string(code) + (op == "archiveCreate" ? "" : " (повреждённый/зашифрованный архив или неподдерживаемый формат)"));
      cb->Success(Json(out)); return;
    }
    Fail(cb, "Неизвестная операция: " + op);
  });
}
}  // namespace

// Chat code folder (chat_store.cc): list an archive without unpacking it.
bool RootedArchiveListing(const std::wstring& archive, std::string* listing, std::string* error) {
  const std::wstring tar = TarExe();
  if (::GetFileAttributesW(tar.c_str()) == INVALID_FILE_ATTRIBUTES) { *error = "tar.exe не найден (нужна Windows 10 1803+)"; return false; }
  std::string output;
  DWORD code = 0;
  if (!RunCapture(QuoteW(tar) + L" -tvf " + QuoteW(archive), 60000, &output, &code)) { *error = "Не удалось запустить tar.exe"; return false; }
  *listing = output;
  if (code != 0) *error = "tar.exe завершился с кодом " + std::to_string(code) + " (повреждённый/зашифрованный архив или неподдерживаемый формат)";
  return true;
}
std::string RootedCleanUtf8(const std::string& text) { return CleanUtf8(text); }

bool RootedMcpQuery(const std::string& cmd, CefRefPtr<CefDictionaryValue> d, CefRefPtr<Callback> cb, bool from_ai, bool from_settings) {
  if (cmd.rfind("mcp", 0) != 0) return false;
  if (!from_ai && !from_settings) { cb->Failure(-3, "MCP is available to the AI panel and settings only"); return true; }
  if (cmd == "mcpList") { cb->Success(Json(ListPayload())); return true; }
  if (cmd == "mcpTools") { ToolsCommand(cb); return true; }
  if (cmd == "mcpCall") { if (!from_ai) { cb->Failure(-3, "Tools run from the AI chat"); return true; } CallCommand(d, cb); return true; }
  if (cmd == "mcpFiles") { if (!from_ai) { cb->Failure(-3, "Files are for the AI chat"); return true; } FilesCommand(d, cb); return true; }
  if (cmd == "mcpNotify") {
    if (!from_ai) { cb->Failure(-3, "AI only"); return true; }
    RootedNotifyBackground(d->GetString("title").ToString().substr(0, 200), d->GetString("text").ToString().substr(0, 2000));
    cb->Success("{}");
    return true;
  }
  if (cmd == "mcpSave") {
    // ai.html sends this only from the user's own setup card (never from a
    // model tool call); consent is the user's checkbox.
    std::string id, error;
    if (!SaveServer(d, &id, &error)) { cb->Failure(-1, error); return true; }
    Drop(id);
    auto out = ListPayload(); out->SetString("id", id);
    cb->Success(Json(out));
    return true;
  }
  if (cmd == "mcpEnable") {
    const std::string id = d->GetString("id");
    const bool enabled = d->GetBool("enabled");
    {
      std::lock_guard<std::mutex> lock(g_config_mutex);
      auto s = FindServer(id);
      if (!s) { cb->Failure(-1, "Сервер не найден"); return true; }
      if (enabled && !d->GetBool("consent") && !s->GetDouble("consentAt")) { cb->Failure(-1, "Нужно согласие пользователя"); return true; }
      s->SetBool("enabled", enabled);
      if (enabled && d->GetBool("consent")) s->SetDouble("consentAt", static_cast<double>(std::time(nullptr)));
      SaveConfig();
    }
    if (!enabled) Drop(id);
    cb->Success(Json(ListPayload()));
    return true;
  }
  // Multi-account commands. Editing accounts and the AI-switch option is
  // user-only (settings page); switching is allowed to the AI chat only when
  // the user enabled "ИИ может переключать аккаунты" for that server.
  if (cmd == "mcpAccounts") { cb->Success(Json(AccountsPayload(d->GetString("id")))); return true; }
  if (cmd == "mcpAccountSave") {
    if (!from_settings) { cb->Failure(-3, "Аккаунты MCP добавляет пользователь в Настройки → MCP"); return true; }
    std::string error;
    if (!SaveAccount(d, &error)) { cb->Failure(-1, error); return true; }
    const std::string id = d->GetString("id");
    Drop(id);
    cb->Success(Json(ListPayload()));
    return true;
  }
  if (cmd == "mcpAccountRemove") {
    if (!from_settings) { cb->Failure(-3, "Аккаунты MCP удаляет пользователь"); return true; }
    const std::string id = d->GetString("id"), account = d->GetString("account");
    bool dropped = false;
    {
      std::lock_guard<std::mutex> lock(g_config_mutex);
      auto s = FindServer(id);
      size_t index = 0;
      if (!s || !FindAccount(s, account, &index)) { cb->Failure(-1, "Аккаунт не найден (основной удалить нельзя — удалите сервер)"); return true; }
      s->GetList("accounts")->Remove(index);
      if (s->GetString("activeAccount").ToString() == account) { s->SetString("activeAccount", "main"); dropped = true; }
      SaveConfig();
    }
    if (dropped) Drop(id);
    cb->Success(Json(ListPayload()));
    return true;
  }
  if (cmd == "mcpAccountUse") {
    const std::string id = d->GetString("id"), account = d->GetString("account").ToString().empty() ? "main" : d->GetString("account").ToString();
    std::string label;
    {
      std::lock_guard<std::mutex> lock(g_config_mutex);
      auto s = FindServer(id);
      if (!s) { cb->Failure(-1, "Сервер не найден: " + id); return true; }
      if (!from_settings && !s->GetBool("aiSwitch")) { cb->Failure(-3, "Пользователь не разрешил ИИ переключать аккаунты этого сервера (Настройки → MCP → «ИИ может переключать аккаунты»)"); return true; }
      auto acc = FindAccount(s, account);
      if (account != "main" && !acc) { cb->Failure(-1, "Аккаунт не найден: " + account + ". Список — mcpAccounts"); return true; }
      label = acc ? acc->GetString("label").ToString() : (s->HasKey("accountLabel") ? s->GetString("accountLabel").ToString() : "Основной");
      s->SetString("activeAccount", account);
      SaveConfig();
    }
    Drop(id);  // the next tool call starts the server with the new account
    auto out = AccountsPayload(id);
    out->SetBool("changed", true);
    out->SetString("label", label);
    cb->Success(Json(out));
    return true;
  }
  // Settings: QR sign-in for presets with a login tool (Telegram), so an
  // account is added right in settings, without the AI chat. Switches the
  // server to that account first; "op":"status" polls the status tool.
  if (cmd == "mcpLogin") {
    if (!from_settings) { cb->Failure(-3, "Вход запускается из настроек"); return true; }
    const std::string id = d->GetString("id"), account = d->GetString("account").ToString().empty() ? "main" : d->GetString("account").ToString();
    const bool status = d->GetString("op").ToString() == "status";
    std::string tool;
    bool switched = false;
    {
      std::lock_guard<std::mutex> lock(g_config_mutex);
      auto s = FindServer(id);
      if (!s) { cb->Failure(-1, "Сервер не найден"); return true; }
      auto preset = Preset(s->GetString("preset"));
      tool = preset ? preset->GetString(status ? "loginStatus" : "login").ToString() : "";
      if (tool.empty()) { cb->Failure(-1, "У этого сервера нет входа по QR-коду"); return true; }
      if (account != "main" && !FindAccount(s, account)) { cb->Failure(-1, "Аккаунт не найден"); return true; }
      const std::string current = FindAccount(s, s->GetString("activeAccount")) ? s->GetString("activeAccount").ToString() : "main";
      if (current != account) { s->SetString("activeAccount", account); SaveConfig(); switched = true; }
    }
    if (switched) Drop(id);  // restart the server with this account's session
    Worker([cb, id, tool] {
      std::string error;
      auto s = Connect(id, &error);
      if (!s) { Fail(cb, error); return; }
      auto name = CefValue::Create();
      name->SetString(tool);
      const std::string result = Request(s, "tools/call", "{\"name\":" + JsonValue(name) + ",\"arguments\":{}}", 180000, &error);
      if (result.empty()) { Fail(cb, error); return; }
      cb->Success(result);
    });
    return true;
  }
  if (cmd == "mcpServerOptions") {
    if (!from_settings) { cb->Failure(-3, "Настройку меняет пользователь"); return true; }
    const std::string id = d->GetString("id");
    {
      std::lock_guard<std::mutex> lock(g_config_mutex);
      auto s = FindServer(id);
      if (!s) { cb->Failure(-1, "Сервер не найден"); return true; }
      if (d->HasKey("aiSwitch")) s->SetBool("aiSwitch", d->GetBool("aiSwitch"));
      SaveConfig();
    }
    cb->Success(Json(ListPayload()));
    return true;
  }
  if (cmd == "mcpRemove") {
    const std::string id = d->GetString("id");
    Drop(id);
    std::lock_guard<std::mutex> lock(g_config_mutex);
    size_t index = 0;
    if (FindServer(id, &index)) { Config()->GetList("servers")->Remove(index); SaveConfig(); }
    cb->Success(Json(ListPayload()));
    return true;
  }
  if (cmd == "mcpTest") {
    const std::string id = d->GetString("id");
    Drop(id);  // fresh start: picks up the saved config
    Worker([cb, id] {
      std::string error;
      auto s = Connect(id, &error);
      std::string list = s ? ListTools(s, &error) : "";
      auto out = CefDictionaryValue::Create();
      out->SetBool("ok", !list.empty());
      out->SetString("error", error);
      if (!list.empty()) {
        auto names = CefListValue::Create();
        auto v = CefParseJSON(list, JSON_PARSER_RFC);
        for (size_t i = 0; v && v->GetType() == VTYPE_LIST && i < v->GetList()->GetSize(); ++i) {
          auto t = v->GetList()->GetDictionary(i);
          auto item = CefDictionaryValue::Create();
          item->SetString("name", t->GetString("name"));
          item->SetString("description", t->GetString("description").ToString().substr(0, 300));
          names->SetDictionary(names->GetSize(), item);
        }
        out->SetList("tools", names);
      }
      cb->Success(Json(out));
    });
    return true;
  }
  cb->Failure(-1, "Unknown MCP command");
  return true;
}

void RootedMcpShutdown() {
  g_shutdown = true;
  std::map<std::string, std::shared_ptr<Session>> sessions;
  {
    std::lock_guard<std::mutex> lock(g_sessions_mutex);
    sessions.swap(g_sessions);
  }
  for (auto& [id, s] : sessions) s->Kill();
}
