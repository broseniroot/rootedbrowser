#include "automation.h"

#include "automation_catalog.generated.h"
#include "api_contract.generated.h"
#include "modules.h"
#include "storage.h"
#include "hotkeys.h"

// Defined in modules.cc; used for automation-v2 external call logging.
void RootedModulesLog(const std::string& level, const std::string& module_id,
                      const std::string& message);
#include "module_api_v2.h"
#include "scheme.h"
#include "ai.h"
#include "shell.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <wincrypt.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "include/base/cef_bind.h"
#include "include/base/cef_logging.h"
#include "include/cef_parser.h"
#include "include/cef_task.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")

namespace {
constexpr int kApiVersion = 2;
constexpr int kDefaultPort = 19377;
constexpr int kDefaultCdpPort = 9222;
constexpr size_t kMaxMessage = 8 * 1024 * 1024;
constexpr int kMaxExternalClients = 4;
constexpr int kAuthTimeoutMs = 3000;
constexpr int kFrameTimeoutMs = 10000;
constexpr char kWsGuid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

struct Config {
  int revision = 0;
  bool enabled = false;
  bool external_v2 = false;
  int preferred_port = kDefaultPort;
  int actual_port = 0;
  bool cdp_enabled = false;
  int cdp_preferred_port = kDefaultCdpPort;
  int cdp_actual_port = 0;
  std::string token;
};

struct Pending {
  std::mutex mutex;
  std::condition_variable condition;
  bool done = false;
  bool ok = false;
  int code = -32000;
  std::string result = "{}";
  std::string error;
};

struct Client {
  std::atomic<SOCKET> socket{INVALID_SOCKET};
  std::mutex send_mutex;
  std::atomic<bool> closed{false};
  std::atomic<bool> internal{false};
  std::atomic<bool> authenticated{false};
  std::atomic<bool> counted_external{false};
  std::mutex state_mutex;
  std::set<std::string> events;
  int filter_tab_id = 0;
  std::string filter_host;
  std::string filter_module;
};

Config g_config;
std::atomic<bool> g_external_enabled{false};
std::atomic<bool> g_external_v2_enabled{false};
std::atomic<bool> g_stop{false};
std::atomic<SOCKET> g_listener{INVALID_SOCKET};
std::atomic<int> g_external_clients{0};
std::atomic<int> g_handshakes{0};
std::thread g_server_thread;
std::mutex g_clients_mutex;
std::vector<std::weak_ptr<Client>> g_clients;
std::vector<std::thread> g_client_threads;
std::weak_ptr<Client> g_internal_client;
std::mutex g_token_mutex;
std::string g_token;
std::string g_nonce;
std::mutex g_start_mutex;
std::condition_variable g_start_cv;
bool g_start_ready = false;
int g_bound_port = 0;
int g_runtime_preferred_port = kDefaultPort;
bool g_runtime_cdp_enabled = false;
int g_runtime_cdp_preferred_port = kDefaultCdpPort;
std::wstring g_profile_dir;

std::wstring ProfileDir() {
  if (!g_profile_dir.empty()) return g_profile_dir;
  wchar_t path[MAX_PATH] = {};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr,
                              SHGFP_TYPE_CURRENT, path)))
    return L"";
  return std::wstring(path) + L"\\Rooted";
}
std::wstring ConfigPath() { return ProfileDir() + L"\\automation.json"; }

std::string Json(CefRefPtr<CefDictionaryValue> dictionary) {
  auto value = CefValue::Create();
  value->SetDictionary(dictionary);
  return CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString();
}
CefRefPtr<CefDictionaryValue> ParseObject(const std::string& text) {
  auto value = CefParseJSON(text, JSON_PARSER_RFC);
  return value && value->GetType() == VTYPE_DICTIONARY
             ? value->GetDictionary()->Copy(false)
             : nullptr;
}
std::string JsonString(const std::string& text) {
  auto value = CefValue::Create();
  value->SetString(text);
  return CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString();
}

std::string RandomHex(size_t bytes) {
  std::vector<unsigned char> data(bytes);
  if (BCryptGenRandom(nullptr, data.data(), static_cast<ULONG>(data.size()),
                      BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
    return "";
  static constexpr char hex[] = "0123456789abcdef";
  std::string out;
  out.reserve(bytes * 2);
  for (unsigned char c : data) {
    out.push_back(hex[c >> 4]);
    out.push_back(hex[c & 15]);
  }
  SecureZeroMemory(data.data(), data.size());
  return out;
}

bool WriteAtomic(const std::wstring& path, const void* data, size_t size) {
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
  const std::wstring temporary = path + L".tmp";
  std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
  out.flush();
  const bool ok = static_cast<bool>(out);
  out.close();
  if (!ok) {
    DeleteFileW(temporary.c_str());
    return false;
  }
  if (!MoveFileExW(temporary.c_str(), path.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(temporary.c_str());
    return false;
  }
  return true;
}

CefRefPtr<CefDictionaryValue> ConfigDictionary(const Config& config,
                                               bool secret) {
  auto out = CefDictionaryValue::Create();
  out->SetInt("revision", config.revision);
  out->SetBool("enabled", config.enabled);
  out->SetBool("externalV2", config.external_v2);
  out->SetInt("preferredPort", config.preferred_port);
  out->SetInt("port", config.actual_port);
  out->SetBool("cdpEnabled", config.cdp_enabled);
  out->SetInt("cdpPreferredPort", config.cdp_preferred_port);
  out->SetInt("cdpPort", config.cdp_actual_port);
  if (secret) out->SetString("token", config.token);
  return out;
}

bool SaveConfigFile(const Config& config) {
  std::string plain = Json(ConfigDictionary(config, true));
  DATA_BLOB input{static_cast<DWORD>(plain.size()),
                  reinterpret_cast<BYTE*>(plain.data())};
  DATA_BLOB protected_data{};
  if (!CryptProtectData(&input, L"ROOTED Automation v1", nullptr, nullptr,
                        nullptr, CRYPTPROTECT_UI_FORBIDDEN, &protected_data)) {
    SecureZeroMemory(plain.data(), plain.size());
    return false;
  }
  const bool ok = WriteAtomic(ConfigPath(), protected_data.pbData,
                              protected_data.cbData);
  SecureZeroMemory(protected_data.pbData, protected_data.cbData);
  LocalFree(protected_data.pbData);
  SecureZeroMemory(plain.data(), plain.size());
  return ok;
}

Config LoadConfigFile() {
  Config config;
  std::ifstream in(ConfigPath(), std::ios::binary);
  std::string cipher((std::istreambuf_iterator<char>(in)), {});
  if (!cipher.empty() && cipher.size() <= 1024 * 1024) {
    DATA_BLOB input{static_cast<DWORD>(cipher.size()),
                    reinterpret_cast<BYTE*>(cipher.data())};
    DATA_BLOB plain{};
    if (CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
                           CRYPTPROTECT_UI_FORBIDDEN, &plain)) {
      auto parsed = ParseObject(std::string(
          reinterpret_cast<const char*>(plain.pbData), plain.cbData));
      SecureZeroMemory(plain.pbData, plain.cbData);
      LocalFree(plain.pbData);
      if (parsed) {
        config.revision = (std::max)(0, parsed->GetInt("revision"));
        config.enabled = parsed->GetBool("enabled");
        config.external_v2 = parsed->GetBool("externalV2");
        config.preferred_port = parsed->GetInt("preferredPort");
        config.actual_port = parsed->GetInt("port");
        config.cdp_enabled = parsed->GetBool("cdpEnabled");
        config.cdp_preferred_port = parsed->GetInt("cdpPreferredPort");
        config.cdp_actual_port = parsed->GetInt("cdpPort");
        config.token = parsed->GetString("token").ToString();
      }
    }
  }
  SecureZeroMemory(cipher.data(), cipher.size());
  if (config.preferred_port < 1024 || config.preferred_port > 65535)
    config.preferred_port = kDefaultPort;
  if (config.cdp_preferred_port < 1024 || config.cdp_preferred_port > 65535)
    config.cdp_preferred_port = kDefaultCdpPort;
  if (config.token.size() != 64) {
    config.token = RandomHex(32);
    ++config.revision;
  }
  return config;
}

bool PortAvailable(int port) {
  WSADATA data{};
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
  SOCKET socket_value = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (socket_value == INVALID_SOCKET) {
    WSACleanup();
    return false;
  }
  BOOL exclusive = TRUE;
  setsockopt(socket_value, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
             reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = htons(static_cast<unsigned short>(port));
  const bool available = bind(socket_value, reinterpret_cast<sockaddr*>(&address),
                              sizeof(address)) == 0;
  closesocket(socket_value);
  WSACleanup();
  return available;
}

int FreePortAtOrAbove(int preferred) {
  for (int offset = 0; offset < 100; ++offset) {
    int port = preferred + offset;
    if (port > 65535) port = 1024 + (port - 65536);
    if (PortAvailable(port)) return port;
  }
  return 0;
}

bool ConstantTimeEqual(const std::string& a, const std::string& b) {
  size_t different = a.size() ^ b.size();
  const size_t count = (std::max)(a.size(), b.size());
  for (size_t i = 0; i < count; ++i) {
    const unsigned char av = i < a.size() ? a[i] : 0;
    const unsigned char bv = i < b.size() ? b[i] : 0;
    different |= av ^ bv;
  }
  return different == 0;
}
std::pair<std::string, std::string> CurrentCredentials() {
  std::lock_guard<std::mutex> lock(g_token_mutex);
  return {g_token, g_nonce};
}

std::string Lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}
std::string Trim(std::string value) {
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())))
    value.erase(value.begin());
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
    value.pop_back();
  return value;
}
bool HeaderToken(const std::string& value, const std::string& token) {
  const std::string lower = Lower(value);
  size_t start = 0;
  while (start < lower.size()) {
    size_t comma = lower.find(',', start);
    std::string part = Trim(lower.substr(start, comma == std::string::npos
                                                   ? std::string::npos
                                                   : comma - start));
    if (part == Lower(token)) return true;
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return false;
}

std::string Base64(const unsigned char* data, DWORD size) {
  DWORD output_size = 0;
  if (!CryptBinaryToStringA(data, size,
                            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr,
                            &output_size))
    return "";
  std::string output(output_size, '\0');
  if (!CryptBinaryToStringA(data, size,
                            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                            output.data(), &output_size))
    return "";
  if (!output.empty() && output.back() == '\0') output.pop_back();
  return output;
}
std::string Sha1Base64(const std::string& input) {
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  DWORD object_size = 0, hash_size = 0, bytes = 0;
  std::vector<unsigned char> object, digest;
  if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA1_ALGORITHM, nullptr, 0) ||
      BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
                        reinterpret_cast<PUCHAR>(&object_size), sizeof(object_size),
                        &bytes, 0) ||
      BCryptGetProperty(algorithm, BCRYPT_HASH_LENGTH,
                        reinterpret_cast<PUCHAR>(&hash_size), sizeof(hash_size),
                        &bytes, 0)) {
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    return "";
  }
  object.resize(object_size);
  digest.resize(hash_size);
  bool ok = BCryptCreateHash(algorithm, &hash, object.data(), object_size, nullptr,
                             0, 0) == 0 &&
            BCryptHashData(hash,
                           reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
                           static_cast<ULONG>(input.size()), 0) == 0 &&
            BCryptFinishHash(hash, digest.data(), hash_size, 0) == 0;
  if (hash) BCryptDestroyHash(hash);
  BCryptCloseAlgorithmProvider(algorithm, 0);
  const std::string output = ok ? Base64(digest.data(), hash_size) : "";
  SecureZeroMemory(object.data(), object.size());
  SecureZeroMemory(digest.data(), digest.size());
  return output;
}

bool WaitReadable(SOCKET socket_value,
                  const std::chrono::steady_clock::time_point& deadline) {
  const auto now = std::chrono::steady_clock::now();
  if (now >= deadline) return false;
  auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(deadline - now);
  timeval timeout{static_cast<long>(remaining.count() / 1000000),
                  static_cast<long>(remaining.count() % 1000000)};
  fd_set reads;
  FD_ZERO(&reads);
  FD_SET(socket_value, &reads);
  return select(0, &reads, nullptr, nullptr, &timeout) > 0;
}
bool ReceiveExact(SOCKET socket_value, void* data, size_t size,
                  const std::chrono::steady_clock::time_point& deadline) {
  char* output = static_cast<char*>(data);
  size_t offset = 0;
  while (offset < size) {
    if (!WaitReadable(socket_value, deadline)) return false;
    const int received = recv(socket_value, output + offset,
                              static_cast<int>((std::min)(size - offset,
                                                         static_cast<size_t>(INT_MAX))),
                              0);
    if (received <= 0) return false;
    offset += static_cast<size_t>(received);
  }
  return true;
}
bool SendAll(SOCKET socket_value, const void* data, size_t size) {
  const char* input = static_cast<const char*>(data);
  size_t offset = 0;
  while (offset < size) {
    const int sent = send(socket_value, input + offset,
                          static_cast<int>((std::min)(size - offset,
                                                     static_cast<size_t>(INT_MAX))),
                          0);
    if (sent <= 0) return false;
    offset += static_cast<size_t>(sent);
  }
  return true;
}

void CloseClient(const std::shared_ptr<Client>& client, unsigned short code,
                 const std::string& reason) {
  if (!client || client->closed.exchange(true)) return;
  const SOCKET socket_value = client->socket.exchange(INVALID_SOCKET);
  if (socket_value != INVALID_SOCKET) {
    std::string payload;
    payload.push_back(static_cast<char>((code >> 8) & 255));
    payload.push_back(static_cast<char>(code & 255));
    payload += reason.substr(0, 100);
    std::vector<unsigned char> frame{0x88,
                                     static_cast<unsigned char>(payload.size())};
    frame.insert(frame.end(), payload.begin(), payload.end());
    {
      std::lock_guard<std::mutex> lock(client->send_mutex);
      SendAll(socket_value, frame.data(), frame.size());
    }
    shutdown(socket_value, SD_BOTH);
    closesocket(socket_value);
  }
  if (client->counted_external.exchange(false)) {
    --g_external_clients;
  }
}

bool SendFrame(const std::shared_ptr<Client>& client, unsigned char opcode,
               const std::string& payload) {
  if (!client || client->closed || payload.size() > kMaxMessage) return false;
  std::vector<unsigned char> frame;
  frame.reserve(payload.size() + 10);
  frame.push_back(static_cast<unsigned char>(0x80 | opcode));
  if (payload.size() < 126) {
    frame.push_back(static_cast<unsigned char>(payload.size()));
  } else if (payload.size() <= 65535) {
    frame.push_back(126);
    frame.push_back(static_cast<unsigned char>((payload.size() >> 8) & 255));
    frame.push_back(static_cast<unsigned char>(payload.size() & 255));
  } else {
    frame.push_back(127);
    const uint64_t length = payload.size();
    for (int shift = 56; shift >= 0; shift -= 8)
      frame.push_back(static_cast<unsigned char>((length >> shift) & 255));
  }
  frame.insert(frame.end(), payload.begin(), payload.end());
  std::lock_guard<std::mutex> lock(client->send_mutex);
  const SOCKET socket_value = client->socket.load();
  if (socket_value == INVALID_SOCKET ||
      !SendAll(socket_value, frame.data(), frame.size())) {
    return false;
  }
  return true;
}
bool SendText(const std::shared_ptr<Client>& client, const std::string& payload) {
  if (SendFrame(client, 0x1, payload)) return true;
  CloseClient(client, 1011, "send failed");
  return false;
}

bool ReadFrame(const std::shared_ptr<Client>& client, unsigned char* opcode,
               std::string* payload, int timeout_ms) {
  const SOCKET socket_value = client->socket.load();
  if (socket_value == INVALID_SOCKET) return false;
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(timeout_ms);
  unsigned char header[2]{};
  if (!ReceiveExact(socket_value, header, sizeof(header), deadline)) return false;
  if ((header[0] & 0x80) == 0 || (header[0] & 0x70) != 0 ||
      (header[1] & 0x80) == 0)
    return false;
  *opcode = header[0] & 0x0f;
  if (*opcode == 0 || (*opcode >= 0x3 && *opcode < 0x8) || *opcode > 0xA)
    return false;
  uint64_t length = header[1] & 0x7f;
  if (length == 126) {
    unsigned char bytes[2]{};
    if (!ReceiveExact(socket_value, bytes, sizeof(bytes), deadline)) return false;
    length = (static_cast<uint64_t>(bytes[0]) << 8) | bytes[1];
    if (length < 126) return false;
  } else if (length == 127) {
    unsigned char bytes[8]{};
    if (!ReceiveExact(socket_value, bytes, sizeof(bytes), deadline)) return false;
    if (bytes[0] & 0x80) return false;
    length = 0;
    for (unsigned char byte : bytes) length = (length << 8) | byte;
    if (length <= 65535) return false;
  }
  if (length > kMaxMessage || (*opcode >= 0x8 && length > 125)) return false;
  unsigned char mask[4]{};
  if (!ReceiveExact(socket_value, mask, sizeof(mask), deadline)) return false;
  payload->assign(static_cast<size_t>(length), '\0');
  if (length && !ReceiveExact(socket_value, payload->data(),
                              static_cast<size_t>(length), deadline))
    return false;
  for (size_t i = 0; i < payload->size(); ++i)
    (*payload)[i] = static_cast<char>(
        static_cast<unsigned char>((*payload)[i]) ^ mask[i % 4]);
  return true;
}

bool ReadHandshake(SOCKET socket_value, std::string* request) {
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(kAuthTimeoutMs);
  request->clear();
  while (request->find("\r\n\r\n") == std::string::npos &&
         request->size() < 32768) {
    char byte = 0;
    if (!ReceiveExact(socket_value, &byte, 1, deadline)) return false;
    request->push_back(byte);
  }
  return request->find("\r\n\r\n") != std::string::npos;
}
std::map<std::string, std::string> ParseHeaders(const std::string& request,
                                                std::string* target) {
  std::istringstream input(request);
  std::string line;
  std::getline(input, line);
  if (!line.empty() && line.back() == '\r') line.pop_back();
  std::istringstream first(line);
  std::string verb, version;
  first >> verb >> *target >> version;
  std::map<std::string, std::string> headers;
  while (std::getline(input, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) break;
    const size_t colon = line.find(':');
    if (colon == std::string::npos) continue;
    const std::string key = Lower(Trim(line.substr(0, colon)));
    const std::string value = Trim(line.substr(colon + 1));
    if (!headers[key].empty()) headers[key] += ",";
    headers[key] += value;
  }
  if (verb != "GET" || version != "HTTP/1.1") headers.clear();
  return headers;
}
void HttpFailure(SOCKET socket_value, int status, const char* text) {
  const std::string body = text;
  const std::string response = "HTTP/1.1 " + std::to_string(status) + " " + text +
      "\r\nConnection: close\r\nContent-Type: text/plain\r\nContent-Length: " +
      std::to_string(body.size()) + "\r\n\r\n" + body;
  SendAll(socket_value, response.data(), response.size());
}

bool Upgrade(const std::shared_ptr<Client>& client) {
  const SOCKET socket_value = client->socket.load();
  std::string request, target;
  if (!ReadHandshake(socket_value, &request)) return false;
  auto headers = ParseHeaders(request, &target);
  if (headers.empty() || target != "/" ||
      !HeaderToken(headers["upgrade"], "websocket") ||
      !HeaderToken(headers["connection"], "upgrade") ||
      Trim(headers["sec-websocket-version"]) != "13" ||
      headers["sec-websocket-key"].empty()) {
    HttpFailure(socket_value, 400, "Bad Request");
    return false;
  }
  const auto credentials = CurrentCredentials();
  const bool has_token = !headers["x-rooted-token"].empty();
  const bool token_ok = has_token &&
                        ConstantTimeEqual(headers["x-rooted-token"], credentials.first);
  const bool internal =
      token_ok && !headers["x-rooted-module-nonce"].empty() &&
      ConstantTimeEqual(headers["x-rooted-module-nonce"], credentials.second);
  if (has_token && !token_ok) {
    HttpFailure(socket_value, 401, "Unauthorized");
    return false;
  }
  if (!internal && !g_external_enabled.load()) {
    HttpFailure(socket_value, 403, "Automation disabled");
    return false;
  }
  if (!internal) {
    if (client->closed) return false;
    if (g_external_clients.fetch_add(1) >= kMaxExternalClients) {
      --g_external_clients;
      HttpFailure(socket_value, 429, "Too Many Requests");
      return false;
    }
    client->counted_external = true;
    if (client->closed) {
      if (client->counted_external.exchange(false)) --g_external_clients;
      return false;
    }
  }
  const std::string accept = Sha1Base64(Trim(headers["sec-websocket-key"]) + kWsGuid);
  if (accept.empty()) return false;
  const std::string response =
      "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
      "Connection: Upgrade\r\nSec-WebSocket-Accept: " + accept + "\r\n\r\n";
  if (!SendAll(socket_value, response.data(), response.size())) return false;
  client->internal = internal;
  client->authenticated = token_ok;
  if (internal) {
    std::lock_guard<std::mutex> lock(g_clients_mutex);
    g_internal_client = client;
  }
  return true;
}

std::string IdJson(CefRefPtr<CefDictionaryValue> request) {
  auto id = request->GetValue("id");
  if (!id) return "null";
  auto copy = id->Copy();
  return CefWriteJSON(copy, JSON_WRITER_DEFAULT).ToString();
}
std::string RpcResult(const std::string& id, const std::string& result) {
  return "{\"jsonrpc\":\"2.0\",\"id\":" + id + ",\"result\":" +
         (result.empty() ? "{}" : result) + "}";
}
std::string RpcError(const std::string& id, int code, const std::string& message) {
  return "{\"jsonrpc\":\"2.0\",\"id\":" + id +
         ",\"error\":{\"code\":" + std::to_string(code) +
         ",\"message\":" + JsonString(message.substr(0, 2000)) + "}}";
}

void Complete(const std::shared_ptr<Pending>& pending, bool ok, int code,
              const std::string& value) {
  std::lock_guard<std::mutex> lock(pending->mutex);
  if (pending->done) return;
  pending->done = true;
  pending->ok = ok;
  pending->code = code;
  if (ok) pending->result = value.empty() ? "{}" : value;
  else pending->error = value;
  pending->condition.notify_all();
}
class PendingCallback : public AiCallback {
 public:
  explicit PendingCallback(std::shared_ptr<Pending> pending)
      : pending_(std::move(pending)) {}
  void Success(const CefString& response) override {
    std::string value = response.ToString();
    if (value.empty()) value = "{}";
    auto parsed = CefParseJSON(value, JSON_PARSER_RFC);
    if (!parsed) value = JsonString(value);
    Complete(pending_, true, 0, value);
  }
  void Success(const void* data, size_t data_size) override {
    const std::string encoded = Base64(static_cast<const unsigned char*>(data),
                                       static_cast<DWORD>((std::min)(data_size,
                                           static_cast<size_t>(MAXDWORD))));
    Complete(pending_, true, 0,
             "{\"base64\":" + JsonString(encoded) + "}");
  }
  void Failure(int error_code, const CefString& error_message) override {
    const int code = error_code == -32601 ? -32601
                   : error_code == -2 ? -32602
                   : error_code == -3 ? -32001
                                      : -32000;
    Complete(pending_, false, code, error_message.ToString());
  }
 private:
  std::shared_ptr<Pending> pending_;
  IMPLEMENT_REFCOUNTING(PendingCallback);
};

double SchemaNumber(CefRefPtr<CefDictionaryValue> schema,
                    const CefString& key) {
  auto value = schema ? schema->GetValue(key) : nullptr;
  if (!value) return 0;
  if (value->GetType() == VTYPE_INT) return value->GetInt();
  return value->GetType() == VTYPE_DOUBLE ? value->GetDouble() : 0;
}
bool ValueMatchesSchema(CefRefPtr<CefValue> value,
                        CefRefPtr<CefDictionaryValue> schema,
                        std::string* error) {
  if (!schema) return true;
  auto alternatives = schema->GetList("oneOf");
  if (alternatives) {
    size_t matches = 0;
    for (size_t i = 0; i < alternatives->GetSize(); ++i) {
      std::string ignored;
      if (ValueMatchesSchema(value, alternatives->GetDictionary(i), &ignored))
        ++matches;
    }
    if (matches != 1) {
      *error = "does not match exactly one allowed shape";
      return false;
    }
    return true;
  }
  CefDictionaryValue::KeyList keys;
  schema->GetKeys(keys);
  if (keys.empty()) return true;
  const std::string type = schema->GetString("type");
  const cef_value_type_t actual = value ? value->GetType() : VTYPE_INVALID;
  bool type_ok = type.empty();
  if (type == "string") type_ok = actual == VTYPE_STRING;
  else if (type == "integer")
    type_ok = actual == VTYPE_INT ||
              (actual == VTYPE_DOUBLE && std::isfinite(value->GetDouble()) &&
               std::floor(value->GetDouble()) == value->GetDouble());
  else if (type == "number")
    type_ok = actual == VTYPE_INT || actual == VTYPE_DOUBLE;
  else if (type == "boolean") type_ok = actual == VTYPE_BOOL;
  else if (type == "object") type_ok = actual == VTYPE_DICTIONARY;
  else if (type == "array") type_ok = actual == VTYPE_LIST;
  if (!type_ok) {
    *error = "has the wrong JSON type";
    return false;
  }
  if (actual == VTYPE_STRING) {
    const std::string text = value->GetString().ToString();
    if (schema->HasKey("minLength") &&
        text.size() < static_cast<size_t>(schema->GetInt("minLength"))) {
      *error = "is shorter than minLength";
      return false;
    }
    if (schema->HasKey("maxLength") &&
        text.size() > static_cast<size_t>(schema->GetInt("maxLength"))) {
      *error = "exceeds maxLength";
      return false;
    }
    auto options = schema->GetList("enum");
    if (options) {
      bool found = false;
      for (size_t i = 0; i < options->GetSize(); ++i)
        found = found || options->GetString(i) == text;
      if (!found) {
        *error = "is not an allowed enum value";
        return false;
      }
    }
    if (schema->HasKey("pattern")) {
      try {
        if (!std::regex_search(text,
                               std::regex(schema->GetString("pattern").ToString()))) {
          *error = "does not match pattern";
          return false;
        }
      } catch (const std::regex_error&) {
        *error = "uses an invalid generated pattern";
        return false;
      }
    }
  }
  if (actual == VTYPE_INT || actual == VTYPE_DOUBLE) {
    const double number = actual == VTYPE_INT ? value->GetInt() : value->GetDouble();
    if (!std::isfinite(number) ||
        (schema->HasKey("minimum") &&
         number < SchemaNumber(schema, "minimum")) ||
        (schema->HasKey("maximum") &&
         number > SchemaNumber(schema, "maximum"))) {
      *error = "is outside the allowed range";
      return false;
    }
  }
  if (actual == VTYPE_LIST) {
    auto list = value->GetList();
    if ((schema->HasKey("minItems") &&
         list->GetSize() < static_cast<size_t>(schema->GetInt("minItems"))) ||
        (schema->HasKey("maxItems") &&
         list->GetSize() > static_cast<size_t>(schema->GetInt("maxItems")))) {
      *error = "has an invalid item count";
      return false;
    }
    auto item_schema = schema->GetDictionary("items");
    for (size_t i = 0; item_schema && i < list->GetSize(); ++i) {
      std::string item_error;
      if (!ValueMatchesSchema(list->GetValue(i), item_schema, &item_error)) {
        *error = "contains an item that " + item_error;
        return false;
      }
    }
  }
  if (actual == VTYPE_DICTIONARY) {
    auto object = value->GetDictionary();
    auto properties = schema->GetDictionary("properties");
    CefDictionaryValue::KeyList object_keys, property_keys;
    object->GetKeys(object_keys);
    if (properties) properties->GetKeys(property_keys);
    std::set<std::string> allowed;
    for (const auto& key : property_keys) allowed.insert(key.ToString());
    auto additional_schema = schema->GetDictionary("additionalProperties");
    const bool additional = !schema->HasKey("additionalProperties") ||
                            additional_schema || schema->GetBool("additionalProperties");
    if (schema->HasKey("maxProperties") &&
        object_keys.size() > static_cast<size_t>(schema->GetInt("maxProperties"))) {
      *error = "contains too many properties";
      return false;
    }
    for (const auto& key : object_keys) {
      if (allowed.count(key.ToString())) continue;
      if (!additional) {
        *error = "contains an unknown property: " + key.ToString();
        return false;
      }
      if (additional_schema && !ValueMatchesSchema(object->GetValue(key), additional_schema, error))
        return false;
    }
    auto required = schema->GetList("required");
    for (size_t i = 0; required && i < required->GetSize(); ++i) {
      const std::string name = required->GetString(i).ToString();
      if (!object->HasKey(name)) {
        *error = "is missing required property: " + name;
        return false;
      }
    }
    for (const auto& key : property_keys) {
      if (!object->HasKey(key)) continue;
      std::string nested_error;
      if (!ValueMatchesSchema(object->GetValue(key),
                              properties->GetDictionary(key), &nested_error)) {
        *error = "property " + key.ToString() + " " + nested_error;
        return false;
      }
    }
  }
  return true;
}

bool ValidateParams(const std::string& method,
                    CefRefPtr<CefDictionaryValue> params, bool internal,
                    std::string* error) {
  CEF_REQUIRE_UI_THREAD();
  static CefRefPtr<CefDictionaryValue> catalog =
      ParseObject(RootedAutomationCatalogJson());
  if (!catalog) {
    *error = "generated API catalog is unavailable";
    return false;
  }
  CefRefPtr<CefDictionaryValue> schema;
  const std::vector<std::string> lists = internal
      ? std::vector<std::string>{"moduleMethods", "methods", "hostMethods"}
      : std::vector<std::string>{"methods"};
  for (const auto& list_name : lists) {
    auto list = catalog->GetList(list_name);
    for (size_t i = 0; list && i < list->GetSize(); ++i) {
      auto candidate = list->GetDictionary(i);
      if (candidate && candidate->GetString("name") == method) {
        schema = candidate->GetDictionary("params");
        break;
      }
    }
    if (schema) break;
  }
  if (!schema) { *error = "Unknown method in compiled API schema: " + method; return false; }
  auto properties = schema->GetDictionary("properties");
  CefDictionaryValue::KeyList property_keys, parameter_keys;
  if (properties) properties->GetKeys(property_keys);
  params->GetKeys(parameter_keys);
  std::set<std::string> allowed;
  for (const auto& key : property_keys) allowed.insert(key.ToString());
  for (const auto& key : parameter_keys) {
    if (!allowed.count(key.ToString())) {
      *error = "unknown parameter: " + key.ToString();
      return false;
    }
  }
  auto required = schema->GetList("required");
  for (size_t i = 0; required && i < required->GetSize(); ++i) {
    const std::string name = required->GetString(i).ToString();
    if (!params->HasKey(name)) {
      *error = "missing required parameter: " + name;
      return false;
    }
  }
  for (const auto& key : property_keys) {
    if (!params->HasKey(key)) continue;
    std::string value_error;
    if (!ValueMatchesSchema(params->GetValue(key),
                            properties->GetDictionary(key), &value_error)) {
      *error = "parameter " + key.ToString() + " " + value_error;
      return false;
    }
  }
  return true;
}

void DispatchOnUi(std::shared_ptr<Pending> pending, std::string method,
                  std::string params_json, std::string module_id,
                  bool internal) {
  CEF_REQUIRE_UI_THREAD();
  auto params = ParseObject(params_json);
  if (!params) params = CefDictionaryValue::Create();
  CefRefPtr<PendingCallback> callback = new PendingCallback(pending);
  RootedShell* shell = RootedShell::Primary();
  if (!shell) {
    callback->Failure(-1, "No ROOTED window");
    return;
  }
  if (method == "tabs.open" && !params->HasKey("background"))
    params->SetBool("background", true);
  // Validate before v2/module handlers, not only the automation fallback.
  std::string validation_error;
  if (!ValidateParams(method, params, internal, &validation_error)) {
    callback->Failure(-32602, validation_error);
    return;
  }
  if (!internal && (method.rfind("system.",0)==0 || method.rfind("media.",0)==0 || method.rfind("browser.chrome.",0)==0 || method.rfind("browser.window.",0)==0 || method.rfind("design.",0)==0)) {
    if(!g_external_v2_enabled.load()){callback->Failure(-32001,"Advanced external-client rights are disabled");return;}
    std::string value,failure;RootedModulesLog("info","automation-v2","external read call "+method);
    if(RootedModuleV2ExternalRpc(method,params,&value,&failure)){if(failure.empty())callback->Success(value);else callback->Failure(-32602,failure);return;}
    callback->Failure(-32001,"External v2 clients have read/observe access only");return;
  }
  if (internal) {
    std::string module_result, module_error, reason;
    int module_code = 0;
    if (RootedModulesRpc(module_id, method, params, &module_result,
                         &module_code, &module_error)) {
      if (module_code)
        Complete(pending, false, module_code, module_error);
      else
        callback->Success(module_result);
      return;
    }
    if (!RootedModulesAuthorize(module_id, method, &reason)) {
      callback->Failure(-3, reason.empty()
                                ? "Module is disabled, untrusted or crashed"
                                : reason);
      return;
    }
  }
  if (method == "app.apiSchema") {
    const std::string surface = params->HasKey("surface") ? params->GetString("surface").ToString() : "automation";
    callback->Success(RootedApiSchemaJson(surface));
    return;
  }

  if (method == "hotkeys.list") { callback->Success(RootedHotkeysJson()); return; }
  if (method == "hotkeys.add") { std::string e;if(!RootedHotkeysAdd(params->GetString("action"),params->GetString("keys"),&e))callback->Failure(-2,e);else callback->Success(RootedHotkeysJson());return; }
  if (method == "hotkeys.rebind") { std::string e; if(!RootedHotkeysRebind(params->GetString("action"),params->GetString("keys"),&e)) callback->Failure(-2,e); else callback->Success(RootedHotkeysJson()); return; }
  if (method == "hotkeys.reset") { std::string e; const std::string action=params->GetString("action"); if(action.empty())RootedHotkeysResetAll();else if(!RootedHotkeysReset(action,&e)){callback->Failure(-2,e);return;}callback->Success(RootedHotkeysJson());return; }
  if (method == "hotkeys.trigger") { std::string e;if(!RootedHotkeysTrigger(shell,params->GetString("action"),&e))callback->Failure(-2,e);else callback->Success("{\"triggered\":true}");return; }
  if (method == "downloads.list") { callback->Success(shell->AllDownloadsJson()); return; }
  if (method == "downloads.cancel") { if(shell->DownloadControl(params->GetInt("id"),"cancel"))callback->Success("{\"cancelled\":true}");else callback->Failure(-2,"Download is no longer active");return; }
  if (method == "downloads.open") { shell->OpenDownload(params->GetInt("id"));callback->Success("{\"opened\":true}");return; }
  if (method == "downloads.remove") { const int result=RootedShell::RemoveDownloadRow(params->GetInt("id"),params->GetBool("deleteFile"));callback->Success(result>0?"{\"removed\":true}":result<0?"{\"removed\":false,\"active\":true}":"{\"removed\":false}");return; }
  if (method == "tabs.list") {
    callback->Success(shell->TabsForAI());
    return;
  }
  if (method == "tabs.open") {
    const int64_t id = shell->NewTab(params->GetString("url"),
                                     !params->GetBool("background"));
    if (!id) callback->Failure(-1, "Could not create tab");
    else callback->Success("{\"tabId\":" + std::to_string(id) +
                           ",\"background\":" +
                           (params->GetBool("background") ? "true" : "false") + "}");
    return;
  }
  const int tab = params->GetInt("tabId");
  RootedShell* owner = tab ? RootedShell::OwnerForTab(tab) : shell;
  if (method == "tabs.close") {
    if (!owner) callback->Failure(-1, "Tab missing");
    else { owner->CloseTab(tab); callback->Success("{\"closed\":true}"); }
    return;
  }
  if (method == "tabs.activate") {
    if (!owner) callback->Failure(-1, "Tab missing");
    else { owner->ActivateTab(tab); callback->Success("{\"activated\":true}"); }
    return;
  }
  if (method == "nav.forward") {
    if (!owner || !owner->ForwardTab(tab)) callback->Failure(-1, "Tab cannot go forward");
    else callback->Success("{\"navigationStarted\":true}");
    return;
  }
  if (method == "devtools.attach" && internal) {
    auto target_owner = RootedShell::OwnerForTab(tab);
    auto browser = target_owner ? target_owner->BrowserForAI(tab) : nullptr;
    const std::string url = browser && browser->GetMainFrame()
                                ? browser->GetMainFrame()->GetURL().ToString()
                                : "";
    if (!browser || (url.rfind("http://", 0) != 0 &&
                     url.rfind("https://", 0) != 0)) {
      callback->Failure(-3, "devtools.attach requires a live HTTP(S) tab");
    } else {
      RootedModulesSetAttachedTab(module_id, tab);
      callback->Success("{\"attached\":true,\"tabId\":" +
                        std::to_string(tab) + "}");
    }
    return;
  }
  if (method == "ai.chat") {
    shell->ComposeAI(params->GetString("text"));
    callback->Success("{\"composed\":true,\"sent\":false}");
    return;
  }
  if (method == "ai.status") {
    callback->Success(shell->AutomationAIStatus());
    return;
  }
  if (method == "app.info") {
    auto output = CefDictionaryValue::Create();
    output->SetString("name", "ROOTED");
    output->SetInt("apiVersion", kApiVersion);
    output->SetString("apiRevision", kRootedApiRevision);
    output->SetInt("port", g_config.actual_port);
    output->SetString("endpoint", "ws://127.0.0.1:" +
                                  std::to_string(g_config.actual_port));
    output->SetBool("automationEnabled", g_external_enabled.load());
    output->SetBool("cdpEnabled", g_config.cdp_enabled);
    output->SetInt("cdpPort", g_config.cdp_actual_port);
    callback->Success(Json(output));
    return;
  }
  if (method == "ping") {
    auto output = CefDictionaryValue::Create();
    output->SetBool("pong", true);
    if (params->HasKey("echo"))
      output->SetValue("echo", params->GetValue("echo")->Copy());
    callback->Success(Json(output));
    return;
  }

  static const std::map<std::string, std::string> operations = {
      {"nav.navigate", "navigate"}, {"nav.back", "back"},
      {"nav.reload", "reload"}, {"dom.snapshot", "snapshot"},
      {"dom.query", "query"}, {"dom.inspect", "inspect"},
      {"dom.findText", "findText"}, {"dom.click", "click"},
      {"dom.fill", "fill"}, {"dom.select", "select"},
      {"dom.scroll", "scroll"}, {"dom.waitFor", "waitFor"},
      {"page.extract", "extract"}, {"page.screenshot", "screenshot"},
      {"page.source", "source"}, {"net.start", "networkStart"},
      {"net.log", "networkLog"}, {"net.responseBody", "responseBody"},
      {"cookies.list", "cookies"}, {"cookies.set", "setCookie"},
      {"cookies.delete", "deleteCookie"}};
  auto operation = operations.find(method);
  if (operation == operations.end() &&
      (method != "devtools.send" || !internal)) {
    callback->Failure(-32601, "METHOD_NOT_FOUND");
    return;
  }
  auto command = CefDictionaryValue::Create();
  command->SetString("cmd", "aiTool");
  command->SetString("op", operation == operations.end() ? "cdp" : operation->second);
  auto args = params->Copy(false);
  args->Remove("tabId");
  int target_tab = tab;
  if (method == "devtools.send") {
    target_tab = RootedModulesAttachedTab(module_id);
    auto cdp = CefDictionaryValue::Create();
    cdp->SetString("method", params->GetString("method"));
    auto cdp_params = params->GetDictionary("params");
    cdp->SetDictionary("params", cdp_params ? cdp_params->Copy(false)
                                             : CefDictionaryValue::Create());
    args = cdp;
  }
  command->SetInt("tabId", target_tab);
  command->SetDictionary("args", args);
  AiDispatchAutomation(shell, command, callback);
}

std::shared_ptr<Pending> Dispatch(const std::string& method,
                                  CefRefPtr<CefDictionaryValue> params,
                                  const std::string& module_id, bool internal) {
  auto pending = std::make_shared<Pending>();
  const std::string serialized = Json(params);
  CefPostTask(TID_UI, base::BindOnce(&DispatchOnUi, pending, method, serialized,
                                    module_id, internal));
  return pending;
}

bool IsKnownEvent(const std::string& name) {
  return RootedApiIsKnownEvent(name);
}

void HandleRequest(const std::shared_ptr<Client>& client,
                   const std::string& message) {
  auto request = ParseObject(message);
  auto method_value = request ? request->GetValue("method") : nullptr;
  auto id_value = request ? request->GetValue("id") : nullptr;
  const bool id_valid = !id_value || id_value->GetType() == VTYPE_NULL ||
                        id_value->GetType() == VTYPE_STRING ||
                        id_value->GetType() == VTYPE_INT ||
                        id_value->GetType() == VTYPE_DOUBLE;
  if (!request || request->GetString("jsonrpc") != "2.0" ||
      !method_value || method_value->GetType() != VTYPE_STRING ||
      request->GetString("method").empty() || !id_valid) {
    SendText(client, RpcError("null", -32600, "Invalid JSON-RPC request"));
    return;
  }
  const std::string id = IdJson(request);
  const bool notification = !request->HasKey("id");
  const std::string method = request->GetString("method").ToString();
  auto params = request->GetDictionary("params");
  if (!params) {
    if (request->HasKey("params")) {
      if (!notification) SendText(client, RpcError(id, -32602, "params must be an object"));
      return;
    }
    params = CefDictionaryValue::Create();
  }

  if (!client->authenticated) {
    if (method != "auth") {
      if (!notification) SendText(client, RpcError(id, -32002, "Authentication required"));
      CloseClient(client, 1008, "authentication required");
      return;
    }
    const auto credentials = CurrentCredentials();
    if (!ConstantTimeEqual(params->GetString("token").ToString(), credentials.first)) {
      if (!notification) SendText(client, RpcError(id, -32002, "Invalid token"));
      CloseClient(client, 1008, "invalid token");
      return;
    }
    client->authenticated = true;
    if (!notification) SendText(client, RpcResult(id, "{\"authenticated\":true}"));
    return;
  }
  if (method == "auth") {
    if (!notification) SendText(client, RpcResult(id, "{\"authenticated\":true}"));
    return;
  }
  if (!client->internal && !g_external_enabled.load()) {
    if (!notification) SendText(client, RpcError(id, -32001, "Automation disabled"));
    CloseClient(client, 1008, "automation disabled");
    return;
  }
  if (method == "events.subscribe") {
    auto events = params->GetList("events");
    auto filters = params->GetDictionary("filters");
    CefDictionaryValue::KeyList parameter_keys;
    params->GetKeys(parameter_keys);
    bool invalid = !events || events->GetSize() == 0 || events->GetSize() > 32 ||
                   (params->HasKey("filters") && !filters);
    for (const auto& key : parameter_keys)
      invalid = invalid || (key != "events" && key != "filters");
    if (invalid) {
      if (!notification) SendText(client, RpcError(id, -32602, "Invalid events subscription"));
      return;
    }
    std::set<std::string> selected;
    for (size_t i = 0; i < events->GetSize(); ++i) {
      auto value = events->GetValue(i);
      const std::string name = events->GetString(i).ToString();
      if (!value || value->GetType() != VTYPE_STRING || !IsKnownEvent(name)) {
        if (!notification) SendText(client, RpcError(id, -32602, "Unknown event: " + name));
        return;
      }
      selected.insert(name);
    }
    int filter_tab = 0;
    std::string filter_host, filter_module;
    if (filters) {
      CefDictionaryValue::KeyList keys;
      filters->GetKeys(keys);
      for (const auto& key : keys) {
        auto value = filters->GetValue(key);
        const std::string name = key.ToString();
        if ((name != "tabId" && name != "host" && name != "moduleId") ||
            (name == "tabId" &&
             (!value || value->GetType() != VTYPE_INT || value->GetInt() <= 0)) ||
            (name != "tabId" &&
             (!value || value->GetType() != VTYPE_STRING ||
              value->GetString().ToString().size() > 255))) {
          if (!notification) SendText(client, RpcError(id, -32602, "Invalid event filter"));
          return;
        }
      }
      filter_tab = filters->GetInt("tabId");
      filter_host = Lower(filters->GetString("host").ToString());
      filter_module = filters->GetString("moduleId").ToString();
    }
    {
      std::lock_guard<std::mutex> lock(client->state_mutex);
      client->events = std::move(selected);
      client->filter_tab_id = filter_tab;
      client->filter_host = filter_host;
      client->filter_module = filter_module;
    }
    if (!notification) {
      auto output = CefDictionaryValue::Create();
      auto list = CefListValue::Create();
      size_t i = 0;
      std::lock_guard<std::mutex> lock(client->state_mutex);
      for (const auto& name : client->events) list->SetString(i++, name);
      output->SetList("subscribed", list);
      SendText(client, RpcResult(id, Json(output)));
    }
    return;
  }
  if (method == "events.unsubscribe") {
    CefDictionaryValue::KeyList keys;
    params->GetKeys(keys);
    if (!keys.empty()) {
      if (!notification) SendText(client, RpcError(id, -32602, "params must be empty"));
      return;
    }
    {
      std::lock_guard<std::mutex> lock(client->state_mutex);
      client->events.clear();
      client->filter_tab_id = 0;
      client->filter_host.clear();
      client->filter_module.clear();
    }
    if (!notification) SendText(client, RpcResult(id, "{\"subscribed\":[]}"));
    return;
  }

  const std::string module_id = client->internal
      ? request->GetString("moduleId").ToString() : "";
  auto pending = Dispatch(method, params, module_id, client->internal);
  std::unique_lock<std::mutex> lock(pending->mutex);
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::seconds(60);
  while (!pending->done && !g_stop && !client->closed &&
         std::chrono::steady_clock::now() < deadline)
    pending->condition.wait_for(lock, std::chrono::milliseconds(100));
  if (g_stop || client->closed || notification) return;
  if (!pending->done)
    SendText(client, RpcError(id, -32000, "Method callback timeout"));
  else if (pending->ok)
    SendText(client, RpcResult(id, pending->result));
  else
    SendText(client, RpcError(id, pending->code, pending->error));
}

void ClientLoop(SOCKET socket_value) {
  auto client = std::make_shared<Client>();
  client->socket = socket_value;
  DWORD timeout = kFrameTimeoutMs;
  setsockopt(socket_value, SOL_SOCKET, SO_RCVTIMEO,
             reinterpret_cast<const char*>(&timeout), sizeof(timeout));
  setsockopt(socket_value, SOL_SOCKET, SO_SNDTIMEO,
             reinterpret_cast<const char*>(&timeout), sizeof(timeout));
  {
    std::lock_guard<std::mutex> lock(g_clients_mutex);
    g_clients.erase(std::remove_if(g_clients.begin(), g_clients.end(),
                                   [](const std::weak_ptr<Client>& item) {
                                     return item.expired();
                                   }),
                    g_clients.end());
    g_clients.push_back(client);
  }
  const auto auth_deadline = std::chrono::steady_clock::now() +
                             std::chrono::milliseconds(kAuthTimeoutMs);
  const bool upgraded = Upgrade(client);
  --g_handshakes;
  if (!upgraded) {
    CloseClient(client, 1002, "handshake failed");
    return;
  }
  while (!g_stop && !client->closed) {
    const auto first_byte_deadline = client->authenticated
        ? std::chrono::steady_clock::now() + std::chrono::seconds(1)
        : auth_deadline;
    if (!WaitReadable(socket_value, first_byte_deadline)) {
      if (client->authenticated) continue;
      CloseClient(client, 1008, "auth timeout");
      break;
    }
    int timeout_ms = client->authenticated
        ? kFrameTimeoutMs
        : static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
              auth_deadline - std::chrono::steady_clock::now()).count());
    if (timeout_ms <= 0) {
      CloseClient(client, 1008, "auth timeout");
      break;
    }
    unsigned char opcode = 0;
    std::string payload;
    if (!ReadFrame(client, &opcode, &payload, timeout_ms)) {
      CloseClient(client, client->authenticated ? 1002 : 1008,
                  client->authenticated ? "invalid or timed out frame" : "auth timeout");
      break;
    }
    if (opcode == 0x8) {
      CloseClient(client, 1000, "bye");
      break;
    }
    if (opcode == 0x9) {
      if (!SendFrame(client, 0xA, payload)) CloseClient(client, 1011, "pong failed");
      continue;
    }
    if (opcode == 0xA) continue;
    if (opcode != 0x1) {
      CloseClient(client, 1003, "text only");
      break;
    }
    HandleRequest(client, payload);
  }
}

void ServerMain(int preferred_port) {
  WSADATA data{};
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
    std::lock_guard<std::mutex> lock(g_start_mutex);
    g_start_ready = true;
    g_start_cv.notify_all();
    return;
  }
  SOCKET listener = INVALID_SOCKET;
  int selected = 0;
  for (int offset = 0; offset < 100 && !g_stop; ++offset) {
    int port = preferred_port + offset;
    if (port > 65535) port = 1024 + (port - 65536);
    SOCKET candidate = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (candidate == INVALID_SOCKET) continue;
    BOOL exclusive = TRUE;
    setsockopt(candidate, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
               reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<unsigned short>(port));
    if (bind(candidate, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 &&
        listen(candidate, SOMAXCONN) == 0) {
      listener = candidate;
      selected = port;
      break;
    }
    closesocket(candidate);
  }
  g_listener = listener;
  {
    std::lock_guard<std::mutex> lock(g_start_mutex);
    g_bound_port = selected;
    g_start_ready = true;
  }
  g_start_cv.notify_all();
  if (listener == INVALID_SOCKET) {
    WSACleanup();
    return;
  }
  while (!g_stop) {
    fd_set reads;
    FD_ZERO(&reads);
    FD_SET(listener, &reads);
    timeval timeout{0, 100000};
    const int ready = select(0, &reads, nullptr, nullptr, &timeout);
    if (ready <= 0) continue;
    SOCKET incoming = accept(listener, nullptr, nullptr);
    if (incoming == INVALID_SOCKET) continue;
    if (g_handshakes.fetch_add(1) >= 8) {
      --g_handshakes;
      closesocket(incoming);
      continue;
    }
    std::lock_guard<std::mutex> lock(g_clients_mutex);
    g_client_threads.emplace_back(&ClientLoop, incoming);
  }
  closesocket(listener);
  g_listener = INVALID_SOCKET;
  WSACleanup();
}

void CloseExternalClients() {
  std::vector<std::shared_ptr<Client>> clients;
  {
    std::lock_guard<std::mutex> lock(g_clients_mutex);
    for (auto& weak : g_clients)
      if (auto client = weak.lock(); client && !client->internal)
        clients.push_back(client);
  }
  for (const auto& client : clients) CloseClient(client, 1008, "token/config changed");
}

std::string PublicConfigJson(bool include_token = false) {
  auto out = ConfigDictionary(g_config, include_token);
  out->SetString("endpoint", "ws://127.0.0.1:" +
                             std::to_string(g_config.actual_port));
  out->SetInt("clients", g_external_clients.load());
  out->SetBool("restartRequired",
               g_config.preferred_port != g_runtime_preferred_port ||
               g_config.cdp_enabled != g_runtime_cdp_enabled ||
               g_config.cdp_preferred_port != g_runtime_cdp_preferred_port);
  return Json(out);
}

void RestartNow(HWND owner) {
  wchar_t executable[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, executable, MAX_PATH);
  STARTUPINFOW startup{sizeof(startup)};
  PROCESS_INFORMATION process{};
  std::wstring command = L"\"" + std::wstring(executable) + L"\"";
  if (CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                     nullptr, &startup, &process)) {
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    const DWORD current = GetCurrentProcessId();
    EnumWindows([](HWND window, LPARAM parameter) -> BOOL {
      DWORD process_id = 0;
      GetWindowThreadProcessId(window, &process_id);
      if (process_id == static_cast<DWORD>(parameter)) PostMessageW(window, WM_CLOSE, 0, 0);
      return TRUE;
    }, static_cast<LPARAM>(current));
  } else if (owner) {
    MessageBoxW(owner, L"Не удалось запустить новый процесс ROOTED.",
                L"ROOTED Automation", MB_OK | MB_ICONERROR);
  }
}
}  // namespace

void RootedAutomationConfigureCommandLine(CefRefPtr<CefCommandLine> command) {
  Config config = LoadConfigFile();
  config.actual_port = 0;
  config.cdp_actual_port = 0;
  if (config.cdp_enabled) {
    const int port = FreePortAtOrAbove(config.cdp_preferred_port);
    if (port) {
      command->AppendSwitchWithValue("remote-debugging-address", "127.0.0.1");
      command->AppendSwitchWithValue("remote-debugging-port", std::to_string(port));
      config.cdp_actual_port = port;
    }
  }
  SaveConfigFile(config);
}

bool RootedAutomationInitialize() {
  const std::wstring profile_dir=RootedStorage::DataDir();
  CEF_REQUIRE_UI_THREAD();
  g_profile_dir = profile_dir;
  g_config = LoadConfigFile();
  g_runtime_preferred_port = g_config.preferred_port;
  g_runtime_cdp_enabled = g_config.cdp_enabled;
  g_runtime_cdp_preferred_port = g_config.cdp_preferred_port;
  g_external_enabled = g_config.enabled;
  g_external_v2_enabled = g_config.external_v2;
  {
    std::lock_guard<std::mutex> lock(g_token_mutex);
    g_token = g_config.token;
    g_nonce = RandomHex(32);
  }
  g_stop = false;
  g_start_ready = false;
  g_bound_port = 0;
  g_server_thread = std::thread(&ServerMain, g_config.preferred_port);
  {
    std::unique_lock<std::mutex> lock(g_start_mutex);
    g_start_cv.wait_for(lock, std::chrono::seconds(3), [] { return g_start_ready; });
  }
  g_config.actual_port = g_bound_port;
  SaveConfigFile(g_config);
  if (!g_bound_port)
    LOG(ERROR) << "rooted automation: could not bind loopback listener";
  return g_bound_port != 0;
}
void RootedAutomationShutdown() {
  g_stop = true;
  const SOCKET listener = g_listener.load();
  if (listener != INVALID_SOCKET) shutdown(listener, SD_BOTH);
  std::vector<std::shared_ptr<Client>> clients;
  {
    std::lock_guard<std::mutex> lock(g_clients_mutex);
    for (auto& weak : g_clients) if (auto client = weak.lock()) clients.push_back(client);
  }
  for (const auto& client : clients) CloseClient(client, 1001, "browser shutdown");
  if (g_server_thread.joinable()) g_server_thread.join();
  std::vector<std::thread> threads;
  {
    std::lock_guard<std::mutex> lock(g_clients_mutex);
    threads.swap(g_client_threads);
    g_clients.clear();
    g_internal_client.reset();
  }
  for (auto& thread : threads) if (thread.joinable()) thread.join();
  {
    std::lock_guard<std::mutex> lock(g_token_mutex);
    SecureZeroMemory(g_token.data(), g_token.size());
    SecureZeroMemory(g_nonce.data(), g_nonce.size());
    g_token.clear();
    g_nonce.clear();
  }
}

bool RootedAutomationUiQuery(
    RootedShell* shell,
    CefRefPtr<CefDictionaryValue> request,
    CefRefPtr<CefMessageRouterBrowserSide::Callback> callback) {
  CEF_REQUIRE_UI_THREAD();
  const std::string command = request->GetString("cmd").ToString();
  if (command == "automationGet") {
    callback->Success(PublicConfigJson());
    return true;
  }
  if (command == "automationCatalog") {
    callback->Success(RootedAutomationCatalogJson());
    return true;
  }
  if (command == "automationReveal") {
    auto out = CefDictionaryValue::Create();
    const auto credentials = CurrentCredentials();
    out->SetString("token", credentials.first);
    callback->Success(Json(out));
    return true;
  }
  if (command == "automationSave") {
    auto incoming = request->GetDictionary("config");
    if (!incoming || incoming->GetInt("revision") != g_config.revision) {
      callback->Failure(-9, "Настройки изменены в другом окне. Обновите страницу.");
      return true;
    }
    const int preferred = incoming->GetInt("preferredPort");
    const int cdp_preferred = incoming->GetInt("cdpPreferredPort");
    if (preferred < 1024 || preferred > 65535 || cdp_preferred < 1024 ||
        cdp_preferred > 65535) {
      callback->Failure(-2, "Порт должен быть целым числом 1024–65535");
      return true;
    }
    const bool was_enabled = g_config.enabled;
    Config next = g_config;
    next.enabled = incoming->GetBool("enabled");
    next.external_v2 = incoming->GetBool("externalV2");
    next.preferred_port = preferred;
    next.cdp_enabled = incoming->GetBool("cdpEnabled");
    next.cdp_preferred_port = cdp_preferred;
    ++next.revision;
    if (!SaveConfigFile(next)) {
      callback->Failure(-1, "Не удалось сохранить DPAPI-конфигурацию");
      return true;
    }
    g_config = std::move(next);
    g_external_enabled = g_config.enabled;
    g_external_v2_enabled = g_config.external_v2;
    if (was_enabled && !g_config.enabled) CloseExternalClients();
    callback->Success(PublicConfigJson());
    return true;
  }
  if (command == "automationRotateToken") {
    const std::string token = RandomHex(32);
    if (token.empty()) {
      callback->Failure(-1, "Не удалось создать токен");
      return true;
    }
    Config next = g_config;
    next.token = token;
    ++next.revision;
    if (!SaveConfigFile(next)) {
      callback->Failure(-1, "Не удалось сохранить токен");
      return true;
    }
    g_config = std::move(next);
    {
      std::lock_guard<std::mutex> lock(g_token_mutex);
      SecureZeroMemory(g_token.data(), g_token.size());
      g_token = token;
      g_nonce = RandomHex(32);
    }
    CloseExternalClients();
    auto out = ParseObject(PublicConfigJson());
    out->SetString("token", token);
    callback->Success(Json(out));
    return true;
  }
  if (command == "automationRestart") {
    callback->Success("{}");
    CefPostDelayedTask(TID_UI, base::BindOnce(&RestartNow,
                                              shell ? shell->NativeWindow() : nullptr),
                       150);
    return true;
  }
  return false;
}

void RootedAutomationEmit(const std::string& name,
                          const std::string& payload_json) {
  if (!IsKnownEvent(name)) return;
  auto payload = ParseObject(payload_json);
  if (!payload) payload = CefDictionaryValue::Create();
  const int tab_id = payload->GetInt("tabId");
  const std::string module_id = payload->GetString("moduleId").ToString();
  std::string host = payload->GetString("host").ToString();
  if (host.empty()) {
    const std::string url = payload->GetString("url").ToString();
    CefURLParts parts;
    if (CefParseURL(url, parts)) host = CefString(&parts.host).ToString();
  }
  host = Lower(host);
  const std::string event = "{\"jsonrpc\":\"2.0\",\"method\":\"event\","
      "\"params\":{\"name\":" + JsonString(name) + ",\"payload\":" +
      Json(payload) + "}}";
  std::vector<std::shared_ptr<Client>> recipients;
  {
    std::lock_guard<std::mutex> lock(g_clients_mutex);
    auto output = g_clients.begin();
    for (auto current = g_clients.begin(); current != g_clients.end(); ++current) {
      if (auto client = current->lock()) {
        *output++ = *current;
        bool subscribed = false;
        {
          std::lock_guard<std::mutex> state_lock(client->state_mutex);
          subscribed = client->events.count(name) &&
              (!client->filter_tab_id || client->filter_tab_id == tab_id) &&
              (client->filter_host.empty() || client->filter_host == host) &&
              (client->filter_module.empty() ||
               client->filter_module == module_id);
        }
        if (!client->closed && client->authenticated && subscribed)
          recipients.push_back(client);
      }
    }
    g_clients.erase(output, g_clients.end());
  }
  for (const auto& client : recipients) SendText(client, event);
}

bool RootedAutomationRestart(std::string* error) {
  RestartNow(RootedShell::Primary() ? RootedShell::Primary()->NativeWindow()
                                    : nullptr);
  if (error) error->clear();
  return true;
}
int RootedAutomationPort() { return g_config.actual_port; }
int RootedAutomationCdpPort() { return g_config.cdp_actual_port; }
bool RootedAutomationExternalEnabled() { return g_external_enabled.load(); }
bool RootedAutomationExternalV2Enabled() { return g_external_v2_enabled.load(); }
int RootedAutomationClientCount() { return g_external_clients.load(); }
std::string RootedAutomationTokenForHost() {
  return CurrentCredentials().first;
}
std::string RootedAutomationModuleNonce() {
  return CurrentCredentials().second;
}
std::wstring RootedAutomationProfileDir() { return ProfileDir(); }
std::string RootedAutomationSettingsJson(bool include_token) {
  return PublicConfigJson(include_token);
}
void RootedAutomationRequestHostShutdown(){g_stop=true;if(g_listener.load()!=INVALID_SOCKET)shutdown(g_listener.load(),SD_BOTH);}
