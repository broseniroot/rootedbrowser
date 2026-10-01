#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <activscp.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <condition_variable>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")

namespace {

constexpr size_t kMaxMessage = 8 * 1024 * 1024;
constexpr size_t kMaxModuleFile = 1024 * 1024;

std::string WideToUtf8(const std::wstring& value) {
  if (value.empty()) return "";
  const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                                       value.data(), static_cast<int>(value.size()),
                                       nullptr, 0, nullptr, nullptr);
  if (size <= 0) return "";
  std::string result(size, '\0');
  WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
                      static_cast<int>(value.size()), result.data(), size,
                      nullptr, nullptr);
  return result;
}

std::wstring Utf8ToWide(const std::string& value) {
  if (value.empty()) return L"";
  const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                       value.data(), static_cast<int>(value.size()),
                                       nullptr, 0);
  if (size <= 0) return L"";
  std::wstring result(size, L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                      static_cast<int>(value.size()), result.data(), size);
  return result;
}

struct Json {
  using Array = std::vector<Json>;
  using Object = std::map<std::string, Json>;
  using Value = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;
  Value value = nullptr;

  Json() = default;
  Json(std::nullptr_t) : value(nullptr) {}
  Json(bool input) : value(input) {}
  Json(double input) : value(input) {}
  Json(int input) : value(static_cast<double>(input)) {}
  Json(std::string input) : value(std::move(input)) {}
  Json(const char* input) : value(std::string(input)) {}
  Json(Array input) : value(std::move(input)) {}
  Json(Object input) : value(std::move(input)) {}

  bool is_object() const { return std::holds_alternative<Object>(value); }
  bool is_array() const { return std::holds_alternative<Array>(value); }
  bool is_string() const { return std::holds_alternative<std::string>(value); }
  const Object& object() const { static Object empty; return is_object() ? std::get<Object>(value) : empty; }
  const Array& array() const { static Array empty; return is_array() ? std::get<Array>(value) : empty; }
  std::string string(const std::string& fallback = "") const {
    return is_string() ? std::get<std::string>(value) : fallback;
  }
  int integer(int fallback = 0) const {
    return std::holds_alternative<double>(value)
               ? static_cast<int>(std::get<double>(value))
               : fallback;
  }
  bool boolean(bool fallback = false) const {
    return std::holds_alternative<bool>(value) ? std::get<bool>(value) : fallback;
  }
  const Json& get(const std::string& key) const {
    static Json none;
    if (!is_object()) return none;
    auto it = std::get<Object>(value).find(key);
    return it == std::get<Object>(value).end() ? none : it->second;
  }

  static std::string Escape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    const char* hex = "0123456789abcdef";
    for (unsigned char c : text) {
      switch (c) {
        case '\"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
          if (c < 0x20) {
            out += "\\u00";
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 15]);
          } else {
            out.push_back(static_cast<char>(c));
          }
      }
    }
    return out;
  }

  std::string dump() const {
    if (std::holds_alternative<std::nullptr_t>(value)) return "null";
    if (std::holds_alternative<bool>(value)) return std::get<bool>(value) ? "true" : "false";
    if (std::holds_alternative<double>(value)) {
      std::ostringstream out;
      out.precision(17);
      out << std::get<double>(value);
      return out.str();
    }
    if (is_string()) return "\"" + Escape(std::get<std::string>(value)) + "\"";
    if (is_array()) {
      std::string out = "[";
      bool first = true;
      for (const auto& item : std::get<Array>(value)) {
        if (!first) out += ',';
        first = false;
        out += item.dump();
      }
      return out + ']';
    }
    std::string out = "{";
    bool first = true;
    for (const auto& [key, item] : std::get<Object>(value)) {
      if (!first) out += ',';
      first = false;
      out += "\"" + Escape(key) + "\":" + item.dump();
    }
    return out + '}';
  }

  class Parser {
   public:
    explicit Parser(const std::string& input) : input_(input) {}
    bool Parse(Json* output) {
      Skip();
      if (!ValueOf(output)) return false;
      Skip();
      return at_ == input_.size();
    }
   private:
    void Skip() {
      while (at_ < input_.size() &&
             (input_[at_] == ' ' || input_[at_] == '\n' ||
              input_[at_] == '\r' || input_[at_] == '\t')) ++at_;
    }
    bool ValueOf(Json* output) {
      Skip();
      if (at_ >= input_.size()) return false;
      const char c = input_[at_];
      if (c == '{') return ObjectOf(output);
      if (c == '[') return ArrayOf(output);
      if (c == '\"') {
        std::string text;
        if (!StringOf(&text)) return false;
        *output = Json(std::move(text));
        return true;
      }
      if (input_.compare(at_, 4, "true") == 0) { at_ += 4; *output = Json(true); return true; }
      if (input_.compare(at_, 5, "false") == 0) { at_ += 5; *output = Json(false); return true; }
      if (input_.compare(at_, 4, "null") == 0) { at_ += 4; *output = Json(); return true; }
      return NumberOf(output);
    }
    bool Hex4(unsigned* output) {
      if (at_ + 4 > input_.size()) return false;
      unsigned value = 0;
      for (int i = 0; i < 4; ++i) {
        const char c = input_[at_++];
        const int n = c >= '0' && c <= '9' ? c - '0'
                    : c >= 'a' && c <= 'f' ? c - 'a' + 10
                    : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (n < 0) return false;
        value = value * 16 + n;
      }
      *output = value;
      return true;
    }
    static void AppendUtf8(std::string* out, unsigned value) {
      if (value <= 0x7f) out->push_back(static_cast<char>(value));
      else if (value <= 0x7ff) {
        out->push_back(static_cast<char>(0xc0 | (value >> 6)));
        out->push_back(static_cast<char>(0x80 | (value & 0x3f)));
      } else if (value <= 0xffff) {
        out->push_back(static_cast<char>(0xe0 | (value >> 12)));
        out->push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
        out->push_back(static_cast<char>(0x80 | (value & 0x3f)));
      } else {
        out->push_back(static_cast<char>(0xf0 | (value >> 18)));
        out->push_back(static_cast<char>(0x80 | ((value >> 12) & 0x3f)));
        out->push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
        out->push_back(static_cast<char>(0x80 | (value & 0x3f)));
      }
    }
    bool StringOf(std::string* output) {
      if (at_ >= input_.size() || input_[at_++] != '\"') return false;
      while (at_ < input_.size()) {
        unsigned char c = input_[at_++];
        if (c == '\"') return true;
        if (c < 0x20) return false;
        if (c != '\\') { output->push_back(static_cast<char>(c)); continue; }
        if (at_ >= input_.size()) return false;
        c = input_[at_++];
        switch (c) {
          case '\"': case '\\': case '/': output->push_back(static_cast<char>(c)); break;
          case 'b': output->push_back('\b'); break;
          case 'f': output->push_back('\f'); break;
          case 'n': output->push_back('\n'); break;
          case 'r': output->push_back('\r'); break;
          case 't': output->push_back('\t'); break;
          case 'u': {
            unsigned code = 0;
            if (!Hex4(&code)) return false;
            if (code >= 0xd800 && code <= 0xdbff && input_.compare(at_, 2, "\\u") == 0) {
              at_ += 2;
              unsigned low = 0;
              if (!Hex4(&low) || low < 0xdc00 || low > 0xdfff) return false;
              code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
            }
            AppendUtf8(output, code);
            break;
          }
          default: return false;
        }
      }
      return false;
    }
    bool NumberOf(Json* output) {
      const size_t start = at_;
      if (at_ < input_.size() && input_[at_] == '-') ++at_;
      if (at_ >= input_.size()) return false;
      if (input_[at_] == '0') ++at_;
      else {
        if (input_[at_] < '1' || input_[at_] > '9') return false;
        while (at_ < input_.size() && input_[at_] >= '0' && input_[at_] <= '9') ++at_;
      }
      if (at_ < input_.size() && input_[at_] == '.') {
        ++at_;
        if (at_ >= input_.size() || input_[at_] < '0' || input_[at_] > '9') return false;
        while (at_ < input_.size() && input_[at_] >= '0' && input_[at_] <= '9') ++at_;
      }
      if (at_ < input_.size() && (input_[at_] == 'e' || input_[at_] == 'E')) {
        ++at_;
        if (at_ < input_.size() && (input_[at_] == '+' || input_[at_] == '-')) ++at_;
        if (at_ >= input_.size() || input_[at_] < '0' || input_[at_] > '9') return false;
        while (at_ < input_.size() && input_[at_] >= '0' && input_[at_] <= '9') ++at_;
      }
      char* end = nullptr;
      const std::string number = input_.substr(start, at_ - start);
      const double value = std::strtod(number.c_str(), &end);
      if (!end || *end) return false;
      *output = Json(value);
      return true;
    }
    bool ObjectOf(Json* output) {
      ++at_;
      Object object;
      Skip();
      if (at_ < input_.size() && input_[at_] == '}') { ++at_; *output = Json(std::move(object)); return true; }
      while (at_ < input_.size()) {
        std::string key;
        if (!StringOf(&key)) return false;
        Skip();
        if (at_ >= input_.size() || input_[at_++] != ':') return false;
        Json value;
        if (!ValueOf(&value)) return false;
        object[key] = std::move(value);
        Skip();
        if (at_ < input_.size() && input_[at_] == '}') { ++at_; *output = Json(std::move(object)); return true; }
        if (at_ >= input_.size() || input_[at_++] != ',') return false;
        Skip();
      }
      return false;
    }
    bool ArrayOf(Json* output) {
      ++at_;
      Array array;
      Skip();
      if (at_ < input_.size() && input_[at_] == ']') { ++at_; *output = Json(std::move(array)); return true; }
      while (at_ < input_.size()) {
        Json value;
        if (!ValueOf(&value)) return false;
        array.push_back(std::move(value));
        Skip();
        if (at_ < input_.size() && input_[at_] == ']') { ++at_; *output = Json(std::move(array)); return true; }
        if (at_ >= input_.size() || input_[at_++] != ',') return false;
      }
      return false;
    }
    const std::string& input_;
    size_t at_ = 0;
  };

  static bool parse(const std::string& input, Json* output) {
    return input.size() <= kMaxMessage && Parser(input).Parse(output);
  }
};

bool ReadFile(const std::filesystem::path& path, size_t limit, std::string* out) {
  std::error_code ec;
  const auto size = std::filesystem::file_size(path, ec);
  if (ec || size > limit) return false;
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  out->assign((std::istreambuf_iterator<char>(file)), {});
  return !file.bad() && out->size() == size;
}

// Canonical string-prefix checks confuse `module` with `module-evil`.
// Compare complete Windows path components instead, including for junctions.
bool PathWithin(const std::filesystem::path& base,
                const std::filesystem::path& target) {
  auto target_part = target.begin();
  for (auto base_part = base.begin(); base_part != base.end();
       ++base_part, ++target_part) {
    if (target_part == target.end() ||
        _wcsicmp(base_part->c_str(), target_part->c_str()) != 0)
      return false;
  }
  return true;
}

bool ReadDpapi(const std::filesystem::path& path, Json* output) {
  std::string encrypted;
  if (!ReadFile(path, 32 * 1024 * 1024, &encrypted) || encrypted.empty()) return false;
  DATA_BLOB input{static_cast<DWORD>(encrypted.size()),
                  reinterpret_cast<BYTE*>(encrypted.data())};
  DATA_BLOB plain{};
  if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &plain)) return false;
  std::string text(reinterpret_cast<char*>(plain.pbData), plain.cbData);
  SecureZeroMemory(plain.pbData, plain.cbData);
  LocalFree(plain.pbData);
  const bool ok = Json::parse(text, output) && output->is_object();
  SecureZeroMemory(text.data(), text.size());
  return ok;
}

std::string Base64(const void* data, DWORD size) {
  DWORD length = 0;
  if (!CryptBinaryToStringA(static_cast<const BYTE*>(data), size,
                            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                            nullptr, &length)) return "";
  std::string out(length, '\0');
  if (!CryptBinaryToStringA(static_cast<const BYTE*>(data), size,
                            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                            out.data(), &length)) return "";
  if (!out.empty() && out.back() == '\0') out.pop_back();
  return out;
}

bool Random(void* data, size_t size) {
  return BCryptGenRandom(nullptr, static_cast<PUCHAR>(data),
                         static_cast<ULONG>(size),
                         BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

std::string TrimAscii(const std::string& text) {
  size_t first = 0;
  while (first < text.size() &&
         std::isspace(static_cast<unsigned char>(text[first])))
    ++first;
  size_t last = text.size();
  while (last > first &&
         std::isspace(static_cast<unsigned char>(text[last - 1])))
    --last;
  return text.substr(first, last - first);
}

std::string LowerAscii(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return text;
}

std::string WebSocketAccept(const std::string& key) {
  const std::string source =
      key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  DWORD object_size = 0;
  DWORD returned = 0;
  std::vector<unsigned char> object;
  unsigned char digest[20]{};
  bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA1_ALGORITHM,
                                        nullptr, 0) == 0;
  if (ok)
    ok = BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
                           reinterpret_cast<PUCHAR>(&object_size),
                           sizeof(object_size), &returned, 0) == 0;
  if (ok) object.resize(object_size);
  if (ok)
    ok = BCryptCreateHash(algorithm, &hash, object.data(), object_size,
                          nullptr, 0, 0) == 0;
  if (ok)
    ok = BCryptHashData(
             hash,
             reinterpret_cast<PUCHAR>(const_cast<char*>(source.data())),
             static_cast<ULONG>(source.size()), 0) == 0;
  if (ok) ok = BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0;
  if (hash) BCryptDestroyHash(hash);
  if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
  return ok ? Base64(digest, sizeof(digest)) : "";
}

bool SendAll(SOCKET socket_value, const char* data, size_t size) {
  while (size) {
    const int sent = send(socket_value, data,
                          static_cast<int>((std::min)(size, size_t{65536})), 0);
    if (sent <= 0) return false;
    data += sent;
    size -= sent;
  }
  return true;
}

bool RecvExact(SOCKET socket_value, unsigned char* data, size_t size) {
  size_t offset = 0;
  while (offset < size) {
    const int received = recv(socket_value,
                              reinterpret_cast<char*>(data + offset),
                              static_cast<int>((std::min)(size - offset, size_t{65536})), 0);
    if (received <= 0) return false;
    offset += received;
  }
  return true;
}

class WebSocket {
 public:
  ~WebSocket() { Close(); }

  bool Connect(int port, const std::string& token, const std::string& nonce,
               std::string* error) {
    WSADATA startup{};
    if (WSAStartup(MAKEWORD(2, 2), &startup) != 0) {
      *error = "WSAStartup failed";
      return false;
    }
    started_ = true;
    const SOCKET connected_socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    socket_ = connected_socket;
    if (connected_socket == INVALID_SOCKET) {
      *error = "socket failed";
      return false;
    }
    DWORD transport_timeout = 5000;
    setsockopt(connected_socket, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&transport_timeout),
               sizeof(transport_timeout));
    setsockopt(connected_socket, SOL_SOCKET, SO_SNDTIMEO,
               reinterpret_cast<const char*>(&transport_timeout),
               sizeof(transport_timeout));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<u_short>(port));
    if (connect(connected_socket, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)) != 0) {
      *error = "connect failed";
      return false;
    }
    unsigned char key_bytes[16]{};
    if (!Random(key_bytes, sizeof(key_bytes))) {
      *error = "random failed";
      return false;
    }
    const std::string key = Base64(key_bytes, sizeof(key_bytes));
    const std::string request =
        "GET / HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
        "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " + key +
        "\r\nX-Rooted-Token: " + token +
        "\r\nX-Rooted-Module-Nonce: " + nonce + "\r\n\r\n";
    if (!SendAll(connected_socket, request.data(), request.size())) {
      *error = "handshake send failed";
      return false;
    }
    std::string response;
    char byte = 0;
    while (response.size() < 16384 && response.find("\r\n\r\n") == std::string::npos) {
      if (recv(connected_socket, &byte, 1, 0) != 1) {
        *error = "handshake response failed";
        return false;
      }
      response.push_back(byte);
    }
    std::string accept;
    std::istringstream response_lines(response);
    std::string response_line;
    std::getline(response_lines, response_line);
    while (std::getline(response_lines, response_line)) {
      if (!response_line.empty() && response_line.back() == '\r')
        response_line.pop_back();
      const size_t colon = response_line.find(':');
      if (colon != std::string::npos &&
          LowerAscii(TrimAscii(response_line.substr(0, colon))) ==
              "sec-websocket-accept")
        accept = TrimAscii(response_line.substr(colon + 1));
    }
    const std::string expected_accept = WebSocketAccept(key);
    if (response.rfind("HTTP/1.1 101", 0) != 0 ||
        expected_accept.empty() || accept != expected_accept) {
      *error = "WebSocket upgrade rejected";
      return false;
    }
    return true;
  }

  bool Send(unsigned char opcode, const std::string& payload) {
    if (payload.size() > kMaxMessage) return false;
    std::vector<unsigned char> frame;
    frame.push_back(static_cast<unsigned char>(0x80 | opcode));
    if (payload.size() < 126) {
      frame.push_back(static_cast<unsigned char>(0x80 | payload.size()));
    } else if (payload.size() <= 0xffff) {
      frame.push_back(0x80 | 126);
      frame.push_back(static_cast<unsigned char>(payload.size() >> 8));
      frame.push_back(static_cast<unsigned char>(payload.size()));
    } else {
      frame.push_back(0x80 | 127);
      const uint64_t size = payload.size();
      for (int shift = 56; shift >= 0; shift -= 8)
        frame.push_back(static_cast<unsigned char>(size >> shift));
    }
    unsigned char mask[4]{};
    if (!Random(mask, sizeof(mask))) return false;
    frame.insert(frame.end(), mask, mask + 4);
    for (size_t i = 0; i < payload.size(); ++i)
      frame.push_back(static_cast<unsigned char>(payload[i]) ^ mask[i % 4]);
    std::lock_guard<std::mutex> lock(send_mutex_);
    const SOCKET socket_value = socket_.load();
    return socket_value != INVALID_SOCKET &&
           SendAll(socket_value, reinterpret_cast<const char*>(frame.data()),
                   frame.size());
  }

  bool SendText(const std::string& payload) { return Send(0x1, payload); }

  bool Receive(unsigned char* opcode, std::string* payload) {
    const SOCKET socket_value = socket_.load();
    if (socket_value == INVALID_SOCKET) return false;
    unsigned char header[2]{};
    if (!RecvExact(socket_value, header, sizeof(header))) return false;
    if ((header[0] & 0x80) == 0 || (header[0] & 0x70) != 0 ||
        (header[1] & 0x80) != 0)
      return false;
    *opcode = header[0] & 0x0f;
    if (*opcode == 0 || (*opcode >= 0x3 && *opcode < 0x8) || *opcode > 0xA)
      return false;
    uint64_t length = header[1] & 0x7f;
    if (length == 126) {
      unsigned char bytes[2]{};
      if (!RecvExact(socket_value, bytes, sizeof(bytes))) return false;
      length = (static_cast<uint64_t>(bytes[0]) << 8) | bytes[1];
    } else if (length == 127) {
      unsigned char bytes[8]{};
      if (!RecvExact(socket_value, bytes, sizeof(bytes))) return false;
      length = 0;
      for (unsigned char byte : bytes) length = (length << 8) | byte;
      if (length >> 63) return false;
    }
    if (length > kMaxMessage || (*opcode >= 0x8 && length > 125)) return false;
    payload->assign(static_cast<size_t>(length), '\0');
    return !length ||
           RecvExact(socket_value,
                     reinterpret_cast<unsigned char*>(payload->data()),
                     static_cast<size_t>(length));
  }

  void Close() {
    const SOCKET socket_value = socket_.exchange(INVALID_SOCKET);
    if (socket_value != INVALID_SOCKET) {
      shutdown(socket_value, SD_BOTH);
      closesocket(socket_value);
    }
    if (started_.exchange(false)) {
      WSACleanup();
    }
  }

 private:
  std::atomic<SOCKET> socket_{INVALID_SOCKET};
  std::atomic<bool> started_{false};
  std::mutex send_mutex_;
};

struct Pending {
  std::mutex mutex;
  std::condition_variable condition;
  bool done = false;
  bool ok = false;
  std::string result = "null";
  std::string error;
};

class Bridge {
 public:
  bool Connect(int port, const std::string& token, const std::string& nonce,
               std::string* error) {
    if (!socket_.Connect(port, token, nonce, error)) return false;
    running_ = true;
    reader_ = std::thread(&Bridge::ReadLoop, this);
    heartbeat_ = std::thread(&Bridge::HeartbeatLoop, this);
    return true;
  }

  std::string Call(const std::string& module_id, const std::string& method,
                   const std::string& params_json, std::string* error,
                   int timeout_ms = 30000) {
    Json params;
    if (!Json::parse(params_json.empty() ? "{}" : params_json, &params) ||
        !params.is_object()) {
      *error = method + ": params must be a JSON object such as {} or {\"page\":\"newtab\"}; received " +
               (params_json.empty() ? std::string("no argument at all")
                                    : std::string("`") + params_json.substr(0, 160) + "`");
      return "null";
    }
    std::unique_lock<std::mutex> subscription_update;
    std::map<std::string, std::set<std::string>> candidate_subscriptions;
    const bool subscription_change =
        method == "events.subscribe" && !module_id.empty();
    std::string wire_method = method;
    if (subscription_change) {
      subscription_update =
          std::unique_lock<std::mutex>(subscription_update_mutex_);
      {
        std::lock_guard<std::mutex> lock(subscription_mutex_);
        candidate_subscriptions = subscriptions_;
      }
      std::set<std::string>& own = candidate_subscriptions[module_id];
      own.clear();
      for (const auto& event : params.get("events").array())
        if (event.is_string()) own.insert(event.string());
      if (own.empty()) candidate_subscriptions.erase(module_id);
      Json::Array union_events;
      std::set<std::string> seen;
      for (const auto& [id, names] : candidate_subscriptions)
        for (const auto& name : names)
          if (seen.insert(name).second) union_events.emplace_back(name);
      if (union_events.empty()) {
        wire_method = "events.unsubscribe";
        params = Json::Object{};
      } else {
        params = Json::Object{{"events", Json(std::move(union_events))}};
      }
    }
    const uint64_t id = next_id_.fetch_add(1);
    auto pending = std::make_shared<Pending>();
    {
      std::lock_guard<std::mutex> lock(pending_mutex_);
      pending_[id] = pending;
    }
    Json::Object request{{"jsonrpc", "2.0"}, {"id", static_cast<double>(id)},
                         {"method", wire_method}, {"params", params}};
    if (!module_id.empty()) request["moduleId"] = module_id;
    if (!socket_.SendText(Json(std::move(request)).dump())) {
      std::lock_guard<std::mutex> lock(pending_mutex_);
      pending_.erase(id);
      *error = "WebSocket send failed";
      return "null";
    }
    std::unique_lock<std::mutex> lock(pending->mutex);
    if (!pending->condition.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                                     [&] { return pending->done; })) {
      std::lock_guard<std::mutex> map_lock(pending_mutex_);
      pending_.erase(id);
      *error = "RPC timeout";
      return "null";
    }
    if (!pending->ok) {
      *error = pending->error;
    } else if (subscription_change) {
      std::lock_guard<std::mutex> subscriptions_lock(subscription_mutex_);
      subscriptions_ = std::move(candidate_subscriptions);
    }
    return pending->result;
  }

  void SetEventHandler(std::function<void(const std::string&, const std::string&)> handler) {
    std::lock_guard<std::mutex> lock(event_handler_mutex_);
    event_handler_ = std::move(handler);
  }

  bool IsSubscribed(const std::string& module_id, const std::string& name) {
    std::lock_guard<std::mutex> lock(subscription_mutex_);
    auto module = subscriptions_.find(module_id);
    return module != subscriptions_.end() && module->second.count(name) != 0;
  }

  bool running() const { return running_; }

  void Stop() {
    running_ = false;
    socket_.Close();
    if (reader_.joinable()) reader_.join();
    if (heartbeat_.joinable()) heartbeat_.join();
    std::map<uint64_t, std::shared_ptr<Pending>> abandoned;
    {
      std::lock_guard<std::mutex> lock(pending_mutex_);
      abandoned.swap(pending_);
    }
    for (const auto& [id, pending] : abandoned) {
      std::lock_guard<std::mutex> lock(pending->mutex);
      pending->done = true;
      pending->error = "Module host transport stopped";
      pending->condition.notify_all();
    }
  }

  ~Bridge() { Stop(); }

 private:
  void HeartbeatLoop() {
    while (running_) {
      for (int i = 0; i < 20 && running_; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      if (running_ && !socket_.Send(0x9, "rooted-module-host")) {
        running_ = false;
        socket_.Close();
      }
    }
  }
  void ReadLoop() {
    while (running_) {
      unsigned char opcode = 0;
      std::string payload;
      if (!socket_.Receive(&opcode, &payload)) break;
      if (opcode == 0x9) { socket_.Send(0xA, payload); continue; }
      if (opcode == 0x8) break;
      if (opcode != 0x1) continue;
      Json root;
      if (!Json::parse(payload, &root) || !root.is_object()) continue;
      if (root.get("method").string() == "event") {
        const Json& params = root.get("params");
        std::function<void(const std::string&, const std::string&)> handler;
        {
          std::lock_guard<std::mutex> lock(event_handler_mutex_);
          handler = event_handler_;
        }
        if (handler)
          handler(params.get("name").string(), params.get("payload").dump());
        continue;
      }
      const uint64_t id = static_cast<uint64_t>(root.get("id").integer());
      std::shared_ptr<Pending> pending;
      {
        std::lock_guard<std::mutex> lock(pending_mutex_);
        auto it = pending_.find(id);
        if (it == pending_.end()) continue;
        pending = it->second;
        pending_.erase(it);
      }
      std::lock_guard<std::mutex> lock(pending->mutex);
      pending->done = true;
      if (root.object().count("result")) {
        pending->ok = true;
        pending->result = root.get("result").dump();
      } else {
        pending->ok = false;
        pending->error = root.get("error").get("message").string("RPC error");
      }
      pending->condition.notify_all();
    }
    running_ = false;
  }

  WebSocket socket_;
  std::atomic<bool> running_{false};
  std::thread reader_;
  std::thread heartbeat_;
  std::atomic<uint64_t> next_id_{1};
  std::mutex pending_mutex_;
  std::map<uint64_t, std::shared_ptr<Pending>> pending_;
  std::mutex subscription_mutex_;
  std::mutex subscription_update_mutex_;
  std::map<std::string, std::set<std::string>> subscriptions_;
  std::mutex event_handler_mutex_;
  std::function<void(const std::string&, const std::string&)> event_handler_;
};

DWORD g_memory_target_pid=0;
std::string MemoryCall(bool allowed,const std::string& method,const std::string& params,std::string* error){
 if(!allowed){*error="memory permission was not granted";return "";}Json p;if(!Json::parse(params,&p)||!p.is_object()){*error="invalid memory parameters";return "";}auto address=[&](){std::string a=p.get("address").string();return static_cast<uintptr_t>(_strtoui64(a.c_str(),nullptr,0));};HANDLE h=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ|PROCESS_VM_WRITE|PROCESS_VM_OPERATION,FALSE,g_memory_target_pid);if(!h){*error="OpenProcess failed";return "";}std::string out;
 if(method=="memory.modules"){HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,g_memory_target_pid);std::ostringstream o;o<<"{\"items\":[";MODULEENTRY32W me{};me.dwSize=sizeof(me);int count=0;if(snap!=INVALID_HANDLE_VALUE&&Module32FirstW(snap,&me)){do{if(count++)o<<',';o<<"{\"name\":"<<Json(WideToUtf8(me.szModule)).dump()<<",\"base\":\"0x"<<std::hex<<reinterpret_cast<uintptr_t>(me.modBaseAddr)<<"\",\"size\":"<<std::dec<<me.modBaseSize<<"}";}while(count<512&&Module32NextW(snap,&me));CloseHandle(snap);}o<<"]}";out=o.str();}
 else if(method=="memory.read"){size_t n=(std::min)(size_t(1048576),(std::max)(size_t(1),size_t(p.get("size").integer())));std::vector<unsigned char>b(n);SIZE_T got=0;if(!ReadProcessMemory(h,reinterpret_cast<LPCVOID>(address()),b.data(),n,&got))*error="ReadProcessMemory failed";else out="{\"data\":\""+Base64(b.data(),static_cast<DWORD>(got))+"\",\"size\":"+std::to_string(got)+"}";}
 else if(method=="memory.write"){std::string data=p.get("data").string();DWORD n=0;CryptStringToBinaryA(data.c_str(),0,CRYPT_STRING_BASE64,nullptr,&n,nullptr,nullptr);if(!n||n>1048576)*error="invalid base64 payload";else{std::vector<unsigned char>b(n);if(!CryptStringToBinaryA(data.c_str(),0,CRYPT_STRING_BASE64,b.data(),&n,nullptr,nullptr))*error="invalid base64 payload";else{SIZE_T wrote=0;DWORD old=0;LPVOID at=reinterpret_cast<LPVOID>(address());if(!VirtualProtectEx(h,at,n,PAGE_EXECUTE_READWRITE,&old))*error="VirtualProtectEx failed";else{bool ok=WriteProcessMemory(h,at,b.data(),n,&wrote)!=FALSE;DWORD ignored=0;VirtualProtectEx(h,at,n,old,&ignored);FlushInstructionCache(h,at,n);if(!ok)*error="WriteProcessMemory failed";else out="{\"written\":"+std::to_string(wrote)+"}";}}}}
 else if(method=="memory.scan"){uintptr_t start=address();size_t size=(std::min)(size_t(64*1024*1024),(std::max)(size_t(1),size_t(p.get("size").integer())));std::string pattern=p.get("pattern").string();if(pattern.empty()||pattern.size()%2||pattern.size()>512||pattern.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)*error="pattern must be even-length hexadecimal";else{std::vector<unsigned char>needle;for(size_t i=0;i<pattern.size();i+=2)needle.push_back(static_cast<unsigned char>(strtoul(pattern.substr(i,2).c_str(),nullptr,16)));std::vector<unsigned char>b(size);SIZE_T got=0;if(!ReadProcessMemory(h,reinterpret_cast<LPCVOID>(start),b.data(),size,&got))*error="ReadProcessMemory scan failed";else{std::ostringstream o;o<<"{\"addresses\":[";int count=0;for(size_t i=0;i+needle.size()<=got&&count<1024;i++)if(memcmp(b.data()+i,needle.data(),needle.size())==0){if(count++)o<<',';o<<'\"'<<"0x"<<std::hex<<(start+i)<<'\"';}o<<"]}";out=o.str();}}}
 else *error="unsupported local memory method";CloseHandle(h);return out;}

struct ScriptEvent {
  std::string name;
  std::string payload;
};

class Runtime;

class NativeDispatch : public IDispatch {
 public:
  NativeDispatch(Bridge* bridge, std::string module_id,
                 std::filesystem::path base_path,bool memory_allowed)
      : bridge_(bridge), module_id_(std::move(module_id)),
        base_path_(std::move(base_path)),memory_allowed_(memory_allowed) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
    if (!object) return E_POINTER;
    if (iid == IID_IUnknown || iid == IID_IDispatch) {
      *object = static_cast<IDispatch*>(this);
      AddRef();
      return S_OK;
    }
    *object = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG value = InterlockedDecrement(&refs_);
    if (!value) delete this;
    return value;
  }
  HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* count) override {
    if (count) *count = 0;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo**) override {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR* names, UINT count,
                                          LCID, DISPID* ids) override {
    if (!names || !ids) return E_POINTER;
    for (UINT i = 0; i < count; ++i) {
      if (_wcsicmp(names[i], L"call") == 0) ids[i] = 1;
      else if (_wcsicmp(names[i], L"log") == 0) ids[i] = 2;
      else if (_wcsicmp(names[i], L"readModule") == 0) ids[i] = 3;
      else if (_wcsicmp(names[i], L"memory") == 0) ids[i] = 4;
      else return DISP_E_UNKNOWNNAME;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE Invoke(DISPID id, REFIID, LCID, WORD flags,
                                   DISPPARAMS* args, VARIANT* result,
                                   EXCEPINFO* exception, UINT*) override {
    if (!(flags & DISPATCH_METHOD) || !args) return DISP_E_MEMBERNOTFOUND;
    if (result) VariantInit(result);
    auto bstr = [](VARIANTARG& value, std::wstring* out) {
      VARIANT converted;
      VariantInit(&converted);
      if (FAILED(VariantChangeType(&converted, &value, 0, VT_BSTR))) return false;
      out->assign(converted.bstrVal ? converted.bstrVal : L"");
      VariantClear(&converted);
      return true;
    };
    if (id == 1 && args->cArgs == 2) {
      std::wstring method_w, params_w;
      if (!bstr(args->rgvarg[1], &method_w) || !bstr(args->rgvarg[0], &params_w))
        return DISP_E_TYPEMISMATCH;
      std::string error;
      const std::string response = bridge_->Call(module_id_, WideToUtf8(method_w),
                                                  WideToUtf8(params_w), &error);
      if (!error.empty()) {
        if (exception) {
          std::memset(exception, 0, sizeof(*exception));
          exception->bstrDescription = SysAllocString(Utf8ToWide(error).c_str());
          exception->scode = E_FAIL;
        }
        return DISP_E_EXCEPTION;
      }
      if (result) {
        result->vt = VT_BSTR;
        result->bstrVal = SysAllocString(Utf8ToWide(response).c_str());
      }
      return S_OK;
    }
    if (id == 2 && (args->cArgs == 1 || args->cArgs == 2)) {
      std::wstring message_w, level_w = L"info";
      if (!bstr(args->rgvarg[0], &message_w)) return DISP_E_TYPEMISMATCH;
      if (args->cArgs == 2 && !bstr(args->rgvarg[1], &level_w)) return DISP_E_TYPEMISMATCH;
      Json params(Json::Object{{"id", module_id_}, {"level", WideToUtf8(level_w)},
                               {"message", WideToUtf8(message_w)}});
      std::string error;
      bridge_->Call("", "host.log", params.dump(), &error, 3000);
      return S_OK;
    }
    if (id == 3 && args->cArgs == 1) {
      std::wstring relative_w;
      if (!bstr(args->rgvarg[0], &relative_w)) return DISP_E_TYPEMISMATCH;
      std::filesystem::path relative(relative_w);
      if (relative.is_absolute()) return E_ACCESSDENIED;
      for (const auto& part : relative)
        if (part == L".." || part == L".") return E_ACCESSDENIED;
      if (relative.extension().empty()) relative += L".js";
      if (relative.extension() != L".js" && relative.extension() != L".json")
        return E_ACCESSDENIED;
      std::error_code ec;
      const auto base = std::filesystem::weakly_canonical(base_path_, ec);
      const auto target = std::filesystem::weakly_canonical(base_path_ / relative, ec);
      std::string text;
      if (ec || !PathWithin(base, target) ||
          !ReadFile(target, kMaxModuleFile, &text)) return E_ACCESSDENIED;
      if (result) {
        result->vt = VT_BSTR;
        result->bstrVal = SysAllocString(Utf8ToWide(text).c_str());
      }
      return S_OK;
    }
    if(id==4&&args->cArgs==2){std::wstring method_w,params_w;if(!bstr(args->rgvarg[1],&method_w)||!bstr(args->rgvarg[0],&params_w))return DISP_E_TYPEMISMATCH;std::string error,response=MemoryCall(memory_allowed_,WideToUtf8(method_w),WideToUtf8(params_w),&error);if(!error.empty()){if(exception){std::memset(exception,0,sizeof(*exception));exception->bstrDescription=SysAllocString(Utf8ToWide(error).c_str());exception->scode=E_FAIL;}return DISP_E_EXCEPTION;}if(result){result->vt=VT_BSTR;result->bstrVal=SysAllocString(Utf8ToWide(response).c_str());}return S_OK;}
    return DISP_E_MEMBERNOTFOUND;
  }

 private:
  ~NativeDispatch() = default;
  LONG refs_ = 1;
  Bridge* bridge_;
  std::string module_id_;
  std::filesystem::path base_path_;
  bool memory_allowed_=false;
};

class ScriptSite : public IActiveScriptSite, public IActiveScriptSiteWindow {
 public:
  ScriptSite(NativeDispatch* native, Bridge* bridge, std::string module_id)
      : native_(native), bridge_(bridge), module_id_(std::move(module_id)) {
    native_->AddRef();
  }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
    if (!object) return E_POINTER;
    if (iid == IID_IUnknown || iid == IID_IActiveScriptSite)
      *object = static_cast<IActiveScriptSite*>(this);
    else if (iid == IID_IActiveScriptSiteWindow)
      *object = static_cast<IActiveScriptSiteWindow*>(this);
    else {
      *object = nullptr;
      return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG value = InterlockedDecrement(&refs_);
    if (!value) delete this;
    return value;
  }
  HRESULT STDMETHODCALLTYPE GetLCID(LCID* lcid) override {
    if (lcid) *lcid = LOCALE_USER_DEFAULT;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetItemInfo(LPCOLESTR name, DWORD mask,
                                        IUnknown** item, ITypeInfo** type) override {
    if (item) *item = nullptr;
    if (type) *type = nullptr;
    if (_wcsicmp(name, L"rootedNative") != 0) return TYPE_E_ELEMENTNOTFOUND;
    if ((mask & SCRIPTINFO_IUNKNOWN) && item) {
      *item = native_;
      native_->AddRef();
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetDocVersionString(BSTR* version) override {
    if (!version) return E_POINTER;
    *version = SysAllocString(L"rooted.module/v2");
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE OnScriptTerminate(const VARIANT*, const EXCEPINFO*) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE OnStateChange(SCRIPTSTATE) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE OnScriptError(IActiveScriptError* error) override {
    had_error_ = true;
    EXCEPINFO info{};
    DWORD context = 0;
    ULONG line = 0;
    LONG character = 0;
    BSTR source = nullptr;
    if (error) {
      error->GetExceptionInfo(&info);
      error->GetSourcePosition(&context, &line, &character);
      error->GetSourceLineText(&source);
    }
    std::wstring description = info.bstrDescription ? info.bstrDescription : L"Script error";
    std::wstring source_text = source ? source : L"";
    if (source) SysFreeString(source);
    if (info.bstrSource) SysFreeString(info.bstrSource);
    if (info.bstrDescription) SysFreeString(info.bstrDescription);
    if (info.bstrHelpFile) SysFreeString(info.bstrHelpFile);
    Json params(Json::Object{{"id", module_id_}, {"state", "error"},
                             {"detail", WideToUtf8(description) + " at line " +
                                            std::to_string(line + 1) + ": " +
                                            WideToUtf8(source_text).substr(0, 500)}});
    std::string ignored;
    bridge_->Call("", "host.moduleState", params.dump(), &ignored, 3000);
    return S_OK;
  }
  bool had_error() const { return had_error_; }
  HRESULT STDMETHODCALLTYPE OnEnterScript() override { return S_OK; }
  HRESULT STDMETHODCALLTYPE OnLeaveScript() override { return S_OK; }
  HRESULT STDMETHODCALLTYPE GetWindow(HWND* window) override {
    if (!window) return E_POINTER;
    *window = nullptr;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE EnableModeless(BOOL) override { return S_OK; }

 private:
  ~ScriptSite() { native_->Release(); }
  LONG refs_ = 1;
  NativeDispatch* native_;
  Bridge* bridge_;
  std::string module_id_;
  std::atomic<bool> had_error_{false};
};

const wchar_t kBootstrap[] = LR"ROOTED_JS(
var __rootedNativeJSON = (typeof JSON !== 'undefined') ? JSON : null;
function __rootedJsonQuote(text) {
  var source=String(text), out='"', code, c;
  for(var i=0;i<source.length;i++) {
    c=source.charAt(i); code=source.charCodeAt(i);
    if(c==='"') out+='\\"'; else if(c==='\\') out+='\\\\';
    else if(code===8) out+='\\b'; else if(code===9) out+='\\t'; else if(code===10) out+='\\n';
    else if(code===12) out+='\\f'; else if(code===13) out+='\\r';
    else if(code<32) out+='\\u'+('0000'+code.toString(16)).slice(-4); else out+=c;
  }
  return out+'"';
}
function __rootedJsonStringify(value, stack) {
  if(value===null)return 'null';
  var type=typeof value;
  if(type==='string')return __rootedJsonQuote(value);
  if(type==='number')return isFinite(value)?String(value):'null';
  if(type==='boolean')return value?'true':'false';
  if(type==='undefined'||type==='function')return undefined;
  stack=stack||[];for(var n=0;n<stack.length;n++)if(stack[n]===value)throw new Error('JSON circular reference');stack.push(value);
  var out=[],i,item;
  if(Object.prototype.toString.call(value)==='[object Array]'){
    for(i=0;i<value.length;i++){item=__rootedJsonStringify(value[i],stack);out.push(item===undefined?'null':item);}
    stack.pop();return '['+out.join(',')+']';
  }
  for(var key in value)if(Object.prototype.hasOwnProperty.call(value,key)){item=__rootedJsonStringify(value[key],stack);if(item!==undefined)out.push(__rootedJsonQuote(key)+':'+item);}
  stack.pop();return '{'+out.join(',')+'}';
}
function __rootedJsonParse(text) {
  var source=String(text);
  if(!/^[\],:{}\s]*$/.test(source.replace(/\\(?:["\\\/bfnrt]|u[0-9a-fA-F]{4})/g,'@').replace(/"[^"\\\n\r]*"|true|false|null|-?\d+(?:\.\d*)?(?:[eE][+\-]?\d+)?/g,']').replace(/(?:^|:|,)(?:\s*\[)+/g,'')))throw new SyntaxError('Invalid JSON');
  return eval('('+source+')');
}
var JSON = __rootedNativeJSON || {parse:__rootedJsonParse,stringify:function(value){return __rootedJsonStringify(value,[]);}};
(function(){

  'use strict';
  var globalObject=this;
  function denyGlobal(name){try{Object.defineProperty(globalObject,name,{value:undefined,writable:false,configurable:false});}catch(e){try{globalObject[name]=undefined;}catch(ignored){}}}
  denyGlobal('ActiveXObject');denyGlobal('GetObject');denyGlobal('WScript');
  var handlers = {};
  function ownKeys(value) {
    var result = [];
    for (var key in value) if (Object.prototype.hasOwnProperty.call(value, key)) result.push(key);
    return result;
  }
  function call(method, params) {
    return JSON.parse(rootedNative.call(String(method), JSON.stringify(params || {})));
  }
  function bind(prefix, names) {
    var out = {};
    for (var i=0;i<names.length;i++) (function(name){out[name]=function(params){return call(prefix+'.'+name,params||{});};})(names[i]);
    return out;
  }
  var rooted = {
    call: call,
    log:function(){var out=[];for(var i=0;i<arguments.length;i++)out.push(String(arguments[i]));rootedNative.log('info',out.join(' '));},
    events: {
      on:function(name,handler){if(typeof handler!=='function')throw new Error('handler must be a function');name=String(name);(handlers[name]||(handlers[name]=[])).push(handler);return call('events.subscribe',{events:ownKeys(handlers)});},
      off:function(name,handler){name=String(name);var list=handlers[name]||[];if(typeof handler==='function'){var next=[];for(var i=0;i<list.length;i++)if(list[i]!==handler)next.push(list[i]);if(next.length)handlers[name]=next;else delete handlers[name];}else delete handlers[name];return call('events.subscribe',{events:ownKeys(handlers)});}
    },
    storage: bind('storage',['get','set','delete']),
    settings: bind('settings',['register','get','set']),
    ui: bind('ui',['badge','notify']),
    interceptor: bind('interceptor',['register']),
    devtools: bind('devtools',['attach','send']),
    logs: bind('logs',['read']),
    crash: bind('crash',['list']),
    tabs: bind('tabs',['list','open','close','activate']),
    nav: bind('nav',['navigate','back','forward','reload']),
    dom: bind('dom',['snapshot','query','inspect','findText','waitFor','click','fill','select','scroll']),
    page: bind('page',['extract','source','screenshot','observe','unobserve','observers']),
    shields: bind('shields',['override','overrides','clearOverride']),
    popups: bind('popups',['intercept','list','unintercept']),
    notify: bind('notify',['remote']),
    net: bind('net',['start','log','responseBody']),
    cookies: bind('cookies',['list','set','delete','watch','unwatch']),
    ai: bind('ai',['chat','status']),
    registry:bind('registry',['list','own','revert']),
    system:bind('system',['list','get','watch','unwatch']),
    hooks:bind('hooks',['register','unregister','list']),
    media:bind('media',['list','get','control']),
    hotkeys:bind('hotkeys',['list','add','rebind','reset','trigger']),
    downloads:bind('downloads',['list','cancel','open','remove']),
    memory:{modules:function(p){return JSON.parse(rootedNative.memory('memory.modules',JSON.stringify(p||{})));},read:function(p){return JSON.parse(rootedNative.memory('memory.read',JSON.stringify(p||{})));},write:function(p){return JSON.parse(rootedNative.memory('memory.write',JSON.stringify(p||{})));},scan:function(p){return JSON.parse(rootedNative.memory('memory.scan',JSON.stringify(p||{})));}},
    design:bind('design',['scopedApply','scopedList','scopedRevert','elements','scopes','validate']),
    browser:{chrome:bind('browser.chrome',['getConfig','setConfig']),window:bind('browser.window',['getTitle','setTitle','getState','restore','minimize'])}
  };
  rooted.ui.mount=function(p){return call('ui.mount',p||{});};rooted.ui.update=function(p){return call('ui.update',p||{});};rooted.ui.unmount=function(p){return call('ui.unmount',p||{});};rooted.ui.unmountAll=function(p){return call('ui.unmountAll',p||{});};rooted.ui.pages=function(p){return call('ui.pages',p||{});};rooted.ui.snapshot=function(p){return call('ui.snapshot',p||{});};
  rooted.ai.chat={send:function(p){return call('ai.chat.send',p||{});}};rooted.ai.model=bind('ai.model',['list','set']);rooted.ai.effort=bind('ai.effort',['list','set']);rooted.ai.mode=bind('ai.mode',['get','set']);rooted.ai.raw={complete:function(p){return call('ai.raw.complete',p||{});}};rooted.ai.skills=bind('ai.skills',['list','run']);rooted.ai.subagent={spawn:function(p){return call('ai.subagent.spawn',p||{});}};
  var cache = {};
  function require(name) {
    name=String(name);if(cache[name])return cache[name].exports;
    var source=rootedNative.readModule(name),child={exports:{}};cache[name]=child;
    if(/\.json$/i.test(name)){child.exports=JSON.parse(source);return child.exports;}
    Function('module','exports','require','rooted',source+'\n//# sourceURL=rooted-module://require/'+encodeURIComponent(name))(child,child.exports,require,rooted);
    return child.exports;
  }
  this.rooted=rooted;this.module={exports:{}};this.exports=this.module.exports;this.require=require;
  this.__rootedDispatch=function(name,payload){var list=(handlers[name]||[]).slice();for(var i=0;i<list.length;i++){try{list[i](payload);}catch(e){rootedNative.log('error',String(e&&e.stack||e));}}};
}).call(this);
)ROOTED_JS";

class Runtime : public std::enable_shared_from_this<Runtime> {
 public:
  Runtime(Bridge* bridge, std::string id, std::filesystem::path code_path,
          std::filesystem::path base_path,bool memory_allowed)
      : bridge_(bridge), id_(std::move(id)), code_path_(std::move(code_path)),
        base_path_(std::move(base_path)), memory_allowed_(memory_allowed), started_(std::chrono::steady_clock::now()) {}

  void Start() {
    started_ = std::chrono::steady_clock::now();
    auto self = shared_from_this();
    std::thread([self] { self->Run(); }).detach();
  }
  void Stop() {
    stop_ = true;
    condition_.notify_all();
  }
  void Queue(const std::string& name, const std::string& payload) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (events_.size() >= 256) events_.erase(events_.begin(), events_.begin() + 32);
    events_.push_back({name, payload});
    condition_.notify_all();
  }
  bool initialized() const { return initialized_; }
  bool finished() const { return finished_; }
  bool timed_out() const { return timed_out_; }
  void MarkTimedOut() { timed_out_ = true; }
  std::chrono::steady_clock::time_point started() const { return started_; }
  const std::string& id() const { return id_; }

 private:
  void State(const std::string& state, const std::string& detail) {
    Json params(Json::Object{{"id", id_}, {"state", state}, {"detail", detail}});
    std::string ignored;
    bridge_->Call("", "host.moduleState", params.dump(), &ignored, 3000);
  }
  bool Execute(IActiveScriptParse* parser, const std::wstring& code,
               const wchar_t* source) {
    EXCEPINFO info{};
    const HRESULT hr = parser->ParseScriptText(code.c_str(), nullptr, nullptr,
                                                nullptr, 0, 0,
                                                SCRIPTTEXT_ISVISIBLE, nullptr,
                                                &info);
    if (FAILED(hr)) {
      std::string detail = info.bstrDescription
                               ? WideToUtf8(info.bstrDescription)
                               : "ParseScriptText failed " + std::to_string(hr);
      if (info.bstrDescription) SysFreeString(info.bstrDescription);
      if (info.bstrSource) SysFreeString(info.bstrSource);
      if (info.bstrHelpFile) SysFreeString(info.bstrHelpFile);
      State("error", std::string(WideToUtf8(source)) + ": " + detail);
      return false;
    }
    return true;
  }
  void Run() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::string code;
    if (!ReadFile(code_path_, kMaxModuleFile, &code)) {
      State("error", "entry is missing, unreadable or exceeds 1 MiB");
      CoUninitialize();
      finished_ = true;
      return;
    }
    CLSID clsid{};
    IActiveScript* script = nullptr;
    IActiveScriptParse* parser = nullptr;
    NativeDispatch* native = new NativeDispatch(bridge_, id_, base_path_,memory_allowed_);
    ScriptSite* site = new ScriptSite(native, bridge_, id_);
    native->Release();
    HRESULT hr = CLSIDFromProgID(L"JScript", &clsid);
    if (SUCCEEDED(hr)) hr = CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER,
                                             IID_IActiveScript,
                                             reinterpret_cast<void**>(&script));
    if (SUCCEEDED(hr)) hr = script->SetScriptSite(site);
    if (SUCCEEDED(hr)) hr = script->QueryInterface(IID_IActiveScriptParse,
                                                    reinterpret_cast<void**>(&parser));
    if (SUCCEEDED(hr)) hr = parser->InitNew();
    if (SUCCEEDED(hr)) hr = script->AddNamedItem(
        L"rootedNative", SCRIPTITEM_ISVISIBLE | SCRIPTITEM_ISSOURCE);
    if (FAILED(hr) || !Execute(parser, kBootstrap, L"bootstrap")) {
      State("error", "Windows JScript runtime initialization failed: " +
                         std::to_string(hr));
    } else {
      const std::wstring wrapped = L"(function(module,exports,require,rooted){\n" +
          Utf8ToWide(code) +
          L"\n}).call(this,module,exports,require,rooted);\n//# sourceURL=rooted-module://" +
          Utf8ToWide(id_) + L"/" + code_path_.filename().wstring();
      if (Execute(parser, wrapped, L"entry") &&
          SUCCEEDED(script->SetScriptState(SCRIPTSTATE_CONNECTED)) &&
          !site->had_error() && !timed_out_) {
        initialized_ = true;
        State("running", "initialized in isolated module host");
        while (!stop_) {
          ScriptEvent event;
          {
            std::unique_lock<std::mutex> lock(mutex_);
            condition_.wait_for(lock, std::chrono::milliseconds(250),
                                [&] { return stop_ || !events_.empty(); });
            if (stop_) break;
            if (events_.empty()) continue;
            event = std::move(events_.front());
            events_.erase(events_.begin());
          }
          const std::string expression = "__rootedDispatch(" +
              Json(event.name).dump() + "," + event.payload + ");";
          if (!Execute(parser, Utf8ToWide(expression), L"event") ||
              site->had_error())
            break;
        }
      }
    }
    if (script) script->SetScriptState(SCRIPTSTATE_CLOSED);
    if (parser) parser->Release();
    if (script) script->Close();
    if (script) script->Release();
    site->Release();
    CoUninitialize();
    finished_ = true;
  }

  Bridge* bridge_;
  std::string id_;
  std::filesystem::path code_path_;
  std::filesystem::path base_path_;
  bool memory_allowed_=false;
  std::chrono::steady_clock::time_point started_;
  std::atomic<bool> initialized_{false};
  std::atomic<bool> finished_{false};
  std::atomic<bool> timed_out_{false};
  std::atomic<bool> stop_{false};
  std::mutex mutex_;
  std::condition_variable condition_;
  std::vector<ScriptEvent> events_;
};

std::wstring CommandArgument(const std::wstring& prefix) {
  int count = 0;
  LPWSTR* args = CommandLineToArgvW(GetCommandLineW(), &count);
  std::wstring value;
  for (int i = 1; args && i < count; ++i) {
    const std::wstring item = args[i];
    if (item.rfind(prefix, 0) == 0) value = item.substr(prefix.size());
  }
  if (args) LocalFree(args);
  return value;
}

}  // namespace

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
  const std::wstring launch_path = CommandArgument(L"--launch=");
  Json launch;
  if (launch_path.empty() || !ReadDpapi(launch_path, &launch)) return 20;
  const int port = launch.get("port").integer();
  std::string token = launch.get("token").string();
  std::string nonce = launch.get("nonce").string();
  const std::wstring stop_name = Utf8ToWide(launch.get("stopEvent").string());
  const DWORD browser_pid = static_cast<DWORD>(launch.get("browserPid").integer());g_memory_target_pid=browser_pid;
  if (port < 1024 || token.empty() || nonce.empty() || stop_name.empty()) return 21;

  HANDLE stop_event = OpenEventW(SYNCHRONIZE, FALSE, stop_name.c_str());
  HANDLE browser = OpenProcess(SYNCHRONIZE, FALSE, browser_pid);
  if (!stop_event || !browser) return 22;

  Bridge bridge;
  std::string error;
  if (!bridge.Connect(port, token, nonce, &error)) return 23;
  SecureZeroMemory(token.data(), token.size());
  SecureZeroMemory(nonce.data(), nonce.size());

  bridge.Call("", "host.ready", "{}", &error, 3000);
  if (!error.empty()) return 24;
  const std::string plan_text = bridge.Call("", "host.plan", "{}", &error, 5000);
  Json plan;
  if (!error.empty() || !Json::parse(plan_text, &plan) || !plan.is_object()) return 25;
  const int timeout_ms = (std::max)(1000, (std::min)(15000, plan.get("initTimeoutMs").integer(5000)));

  std::vector<std::shared_ptr<Runtime>> runtimes;
  for (const auto& module : plan.get("modules").array()) {
    const std::string id = module.get("id").string();
    if (id.empty()) continue;
    auto runtime = std::make_shared<Runtime>(
        &bridge, id, Utf8ToWide(module.get("codePath").string()),
        Utf8ToWide(module.get("basePath").string()),module.get("memoryAllowed").boolean(false));
    runtimes.push_back(runtime);
  }
  bridge.SetEventHandler([&](const std::string& name, const std::string& payload) {
    // Owner-scoped events (page observers, popup/cookie watches, blocker
    // overrides) carry targetModule and reach only the module that asked.
    std::string target;
    if (payload.find("\"targetModule\"") != std::string::npos) {
      Json parsed;
      if (Json::parse(payload, &parsed) && parsed.is_object())
        target = parsed.get("targetModule").string();
    }
    for (const auto& runtime : runtimes)
      if (!runtime->finished() && bridge.IsSubscribed(runtime->id(), name) &&
          (target.empty() || runtime->id() == target))
        runtime->Queue(name, payload);
  });
  bool stopping = false;
  HANDLE handles[2] = {stop_event, browser};
  // Start modules in deterministic plan order. A stuck ActiveScript worker is
  // left contained in the host after five seconds while the next module starts.
  for (const auto& runtime : runtimes) {
    runtime->Start();
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(timeout_ms);
    while (bridge.running() && !runtime->initialized() && !runtime->finished() &&
           !runtime->timed_out()) {
      const DWORD wait = WaitForMultipleObjects(2, handles, FALSE, 50);
      if (wait == WAIT_OBJECT_0 || wait == WAIT_OBJECT_0 + 1) {
        stopping = true;
        break;
      }
      if (std::chrono::steady_clock::now() >= deadline) {
        runtime->MarkTimedOut();
        Json params(Json::Object{{"id", runtime->id()}, {"state", "timeout"},
                                 {"detail", "Initialization exceeded 5 seconds; disabled for next start"}});
        std::string ignored;
        bridge.Call("", "host.moduleState", params.dump(), &ignored, 3000);
      }
    }
    if (stopping || !bridge.running()) break;
  }

  while (!stopping && bridge.running()) {
    const DWORD wait = WaitForMultipleObjects(2, handles, FALSE, 100);
    stopping = wait == WAIT_OBJECT_0 || wait == WAIT_OBJECT_0 + 1;
  }

  for (const auto& runtime : runtimes) runtime->Stop();
  std::string ignored;
  bridge.Call("", "host.log",
              Json(Json::Object{{"id", "host"}, {"level", "info"},
                                {"message", "graceful shutdown requested"}}).dump(),
              &ignored, 500);
  bridge.Stop();
  CloseHandle(stop_event);
  CloseHandle(browser);
  // A timed-out JScript call may still own a worker thread. Process isolation is
  // the final containment boundary; exiting here cannot affect rooted.exe.
  ExitProcess(0);
}
