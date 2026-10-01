#include "modules.h"
#include "api_contract.generated.h"
#include "module_api_v2.h"

#include "automation.h"
#include "desktop_services.h"
#include "private_store.h"
#include "scheme.h"
#include "shell.h"

#include <windows.h>
#include <bcrypt.h>
#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <shared_mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "include/base/cef_bind.h"
#include "include/base/cef_logging.h"
#include "include/cef_parser.h"
#include "include/cef_task.h"

void RootedModulesLog(const std::string& level, const std::string& module_id,
                      const std::string& message);
std::string RootedModulesListJson(bool include_code);
void RootedModulesHostState(const std::string& module_id,
                            const std::string& state,
                            const std::string& detail);
namespace {

constexpr int kModuleApiVersion = 2;
constexpr uintmax_t kManifestLimit = 256 * 1024;
constexpr uintmax_t kCodeLimit = 1024 * 1024;
constexpr uintmax_t kStorageQuota = 4 * 1024 * 1024;
constexpr uintmax_t kLogRotateAt = 1024 * 1024;

struct ModuleRecord {
  std::string id;
  std::string name;
  std::string version;
  std::string entry;
  std::string source;
  std::filesystem::path base;
  std::filesystem::path code_path;
  CefRefPtr<CefDictionaryValue> manifest;
  std::set<std::string> permissions;
  bool folder = false;
  bool valid = false;
  bool compatible = true;
  bool trusted = false;
  bool grant_memory = false;
  bool enabled = false;
  bool crashed = false;
  std::string status;
  std::string error;
  std::string badge;
  std::string fingerprint;
};

struct InterceptorRule {
  std::string module_id;
  std::string pattern;
  std::string action;
  std::string redirect;
  std::map<std::string, std::string> set_headers;
  std::set<std::string> remove_headers;
};

std::wstring g_profile;
std::map<std::string, ModuleRecord> g_modules;
CefRefPtr<CefDictionaryValue> g_state;
std::shared_mutex g_policy_lock;
std::vector<InterceptorRule> g_interceptors;
std::map<std::string, int> g_attached_tabs;
HANDLE g_host_process = nullptr;
HANDLE g_host_thread = nullptr;
HANDLE g_host_job = nullptr;
HANDLE g_host_stop = nullptr;
std::wstring g_host_stop_name;
std::mutex g_log_mutex;
std::thread g_host_watchdog;
std::atomic<uint64_t> g_host_generation{0};

std::string Json(CefRefPtr<CefDictionaryValue> dict) {
  auto value = CefValue::Create();
  value->SetDictionary(dict);
  return CefWriteJSON(value, JSON_WRITER_DEFAULT);
}

std::string JsonValue(CefRefPtr<CefValue> value) {
  return value ? CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString() : "null";
}

CefRefPtr<CefDictionaryValue> ParseObject(const std::string& text) {
  auto value = CefParseJSON(text, JSON_PARSER_RFC);
  return value && value->GetType() == VTYPE_DICTIONARY
             ? value->GetDictionary()->Copy(false)
             : nullptr;
}

std::string ReadBounded(const std::filesystem::path& path, uintmax_t limit,
                        bool* ok = nullptr) {
  if (ok) *ok = false;
  std::error_code ec;
  const auto size = std::filesystem::file_size(path, ec);
  if (ec || size > limit) return "";
  std::ifstream file(path, std::ios::binary);
  if (!file) return "";
  std::string data((std::istreambuf_iterator<char>(file)), {});
  if (file.bad() || data.size() != size) return "";
  if (ok) *ok = true;
  return data;
}

bool WriteAtomic(const std::filesystem::path& path, const std::string& data) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec) return false;
  auto temp = path;
  temp += L".tmp";
  std::ofstream file(temp, std::ios::binary | std::ios::trunc);
  file.write(data.data(), static_cast<std::streamsize>(data.size()));
  file.flush();
  const bool ok = static_cast<bool>(file);
  file.close();
  if (!ok || file.fail()) {
    std::filesystem::remove(temp, ec);
    return false;
  }
  if (!MoveFileExW(temp.c_str(), path.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    std::filesystem::remove(temp, ec);
    return false;
  }
  return true;
}

std::string Lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return text;
}

std::string Trim(std::string text) {
  while (!text.empty() &&
         std::isspace(static_cast<unsigned char>(text.front())))
    text.erase(text.begin());
  while (!text.empty() &&
         std::isspace(static_cast<unsigned char>(text.back())))
    text.pop_back();
  return text;
}

bool ValidId(const std::string& id) {
  static const std::regex pattern("[A-Za-z0-9][A-Za-z0-9._-]{0,79}");
  return std::regex_match(id, pattern) && id != "." && id != "..";
}

bool ValidHeaderName(const std::string& name) {
  if (name.empty() || name.size() > 128) return false;
  const std::string punctuation = "!#$%&'*+-.^_`|~";
  return std::all_of(name.begin(), name.end(), [&](unsigned char character) {
    return std::isalnum(character) || punctuation.find(character) != std::string::npos;
  });
}

bool ValidHeaderValue(const std::string& value) {
  return value.size() <= 8192 &&
         value.find('\r') == std::string::npos &&
         value.find('\n') == std::string::npos &&
         value.find('\0') == std::string::npos;
}

bool SafeRelativeJs(const std::string& entry) {
  if (entry.empty() || entry.size() > 240) return false;
  std::filesystem::path path = CefString(entry).ToWString();
  if (path.is_absolute() || path.extension() != L".js") return false;
  for (const auto& part : path) {
    if (part == L".." || part == L".") return false;
  }
  return true;
}

// `C:\\x\\module-evil` starts with the string `C:\\x\\module`, but it is
// not a child of that directory. Compare canonical path components instead of
// using a string prefix so junctions and sibling-prefix names cannot escape a
// module's directory.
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

std::string ModuleFingerprint(const ModuleRecord& module) {
  std::vector<std::pair<std::string, std::filesystem::path>> files;
  if (module.folder) {
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(
             module.base, std::filesystem::directory_options::skip_permission_denied,
             ec), end;
         !ec && it != end; it.increment(ec)) {
      std::error_code file_error;
      if (!it->is_regular_file(file_error)) continue;
      const std::string extension = Lower(it->path().extension().string());
      if (extension != ".js" && extension != ".json") continue;
      const auto canonical = std::filesystem::weakly_canonical(it->path(), file_error);
      if (file_error || !PathWithin(module.base, canonical)) return "";
      const auto relative = std::filesystem::relative(canonical, module.base, file_error);
      if (file_error || relative.empty() || relative.is_absolute()) return "";
      files.push_back({relative.generic_string(), canonical});
      if (files.size() > 256) return "";
    }
    if (ec) return "";
  } else {
    files.push_back({module.code_path.filename().string(), module.code_path});
  }
  std::sort(files.begin(), files.end(), [](const auto& left, const auto& right) {
    return left.first < right.first;
  });
  if (files.empty()) return "";

  BCRYPT_ALG_HANDLE algorithm = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  DWORD object_size = 0, hash_size = 0, copied = 0;
  if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
      BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
                        reinterpret_cast<PUCHAR>(&object_size), sizeof(object_size),
                        &copied, 0) < 0 ||
      BCryptGetProperty(algorithm, BCRYPT_HASH_LENGTH,
                        reinterpret_cast<PUCHAR>(&hash_size), sizeof(hash_size),
                        &copied, 0) < 0 ||
      hash_size != 32) {
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    return "";
  }
  std::vector<unsigned char> object(object_size), digest(hash_size);
  if (BCryptCreateHash(algorithm, &hash, object.data(), object_size, nullptr, 0, 0) < 0) {
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return "";
  }
  uintmax_t total = 0;
  bool success = true;
  for (const auto& [relative, path] : files) {
    bool read_ok = false;
    const std::string bytes = ReadBounded(path, kCodeLimit, &read_ok);
    total += bytes.size();
    const uint64_t relative_size = relative.size();
    const uint64_t content_size = bytes.size();
    if (!read_ok || total > 16 * 1024 * 1024 ||
        BCryptHashData(hash,
                       reinterpret_cast<PUCHAR>(const_cast<uint64_t*>(&relative_size)),
                       sizeof(relative_size), 0) < 0 ||
        BCryptHashData(hash,
                       reinterpret_cast<PUCHAR>(const_cast<char*>(relative.data())),
                       static_cast<ULONG>(relative.size()), 0) < 0 ||
        BCryptHashData(hash,
                       reinterpret_cast<PUCHAR>(const_cast<uint64_t*>(&content_size)),
                       sizeof(content_size), 0) < 0 ||
        BCryptHashData(hash,
                       reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
                       static_cast<ULONG>(bytes.size()), 0) < 0) {
      success = false;
      break;
    }
  }
  if (success && BCryptFinishHash(hash, digest.data(), hash_size, 0) < 0)
    success = false;
  BCryptDestroyHash(hash);
  BCryptCloseAlgorithmProvider(algorithm, 0);
  if (!success) return "";
  std::ostringstream out;
  out << std::hex << std::setfill('0');
  for (unsigned char byte : digest) out << std::setw(2) << static_cast<int>(byte);
  return out.str();
}

std::filesystem::path ModulesDir() {
  return std::filesystem::path(g_profile) / L"modules";
}
std::filesystem::path StatePath() {
  return std::filesystem::path(g_profile) / L"modules-state.json";
}
std::filesystem::path DataDir() {
  return std::filesystem::path(g_profile) / L"modules-data";
}
std::filesystem::path LogPath() {
  return std::filesystem::path(g_profile) / L"modules.log";
}

std::string Timestamp() {
  SYSTEMTIME t{};
  GetLocalTime(&t);
  char out[40]{};
  std::snprintf(out, sizeof(out), "%04u-%02u-%02u %02u:%02u:%02u.%03u",
                t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond,
                t.wMilliseconds);
  return out;
}

CefRefPtr<CefDictionaryValue> EmptyState() {
  auto state = CefDictionaryValue::Create();
  state->SetInt("revision", 1);
  state->SetDictionary("modules", CefDictionaryValue::Create());
  return state;
}

void LoadState() {
  if (g_state) return;
  bool ok = false;
  const std::string text = ReadBounded(StatePath(), 8 * 1024 * 1024, &ok);
  g_state = ok ? ParseObject(text) : nullptr;
  if (!g_state || !g_state->GetDictionary("modules")) g_state = EmptyState();
}

bool SaveState() {
  LoadState();
  const int previous_revision = g_state->GetInt("revision");
  g_state->SetInt("revision", previous_revision + 1);
  if (WriteAtomic(StatePath(), Json(g_state))) return true;
  g_state->SetInt("revision", previous_revision);
  return false;
}

CefRefPtr<CefDictionaryValue> StateFor(const std::string& id,
                                       bool create = true) {
  LoadState();
  auto all = g_state->GetDictionary("modules");
  auto item = all->GetDictionary(id);
  if (!item && create) {
    item = CefDictionaryValue::Create();
    item->SetBool("enabled", false);
    item->SetBool("trusted", false);
    item->SetBool("grantMemory", false);
    item->SetBool("crashed", false);
    item->SetDictionary("settings", CefDictionaryValue::Create());
    all->SetDictionary(id, item);
  }
  return item;
}

bool ValueMatchesSetting(CefRefPtr<CefValue> value,
                         CefRefPtr<CefDictionaryValue> schema) {
  if (!value || !schema) return false;
  const std::string type = schema->GetString("type");
  if (type == "bool") return value->GetType() == VTYPE_BOOL;
  if (type == "string" || type == "color") {
    if (value->GetType() != VTYPE_STRING) return false;
    const std::string text = value->GetString();
    if (text.size() > 2048) return false;
    if (type == "color") {
      static const std::regex color("#[0-9A-Fa-f]{6}([0-9A-Fa-f]{2})?");
      return std::regex_match(text, color);
    }
    return true;
  }
  if (type == "number") {
    return value->GetType() == VTYPE_INT || value->GetType() == VTYPE_DOUBLE;
  }
  if (type == "select") {
    if (value->GetType() != VTYPE_STRING) return false;
    auto options = schema->GetList("options");
    for (size_t i = 0; options && i < options->GetSize(); ++i)
      if (options->GetString(i) == value->GetString()) return true;
    return false;
  }
  return false;
}

bool ValidateSettings(CefRefPtr<CefDictionaryValue> manifest,
                      std::string* error) {
  if (manifest->HasKey("settings") &&
      manifest->GetType("settings") != VTYPE_LIST) {
    *error = "manifest.settings must be an array";
    return false;
  }
  auto settings = manifest->GetList("settings");
  if (!settings) {
    manifest->SetList("settings", CefListValue::Create());
    return true;
  }
  if (settings->GetSize() > 64) {
    *error = "manifest.settings: maximum 64 controls";
    return false;
  }
  std::set<std::string> keys;
  for (size_t i = 0; i < settings->GetSize(); ++i) {
    auto item = settings->GetDictionary(i);
    if (!item) {
      *error = "manifest.settings entries must be objects";
      return false;
    }
    static const std::set<std::string> allowed_fields = {
        "key", "type", "label", "description", "default", "options"};
    CefDictionaryValue::KeyList item_keys;
    item->GetKeys(item_keys);
    for (const auto& field : item_keys) {
      if (!allowed_fields.count(field.ToString())) {
        *error = "unknown settings field: " + field.ToString();
        return false;
      }
    }
    const std::string key = item->GetString("key");
    const std::string type = item->GetString("type");
    if (!ValidId(key) || !keys.insert(key).second ||
        (type != "bool" && type != "select" && type != "string" &&
         type != "number" && type != "color")) {
      *error = "invalid or duplicate settings key/type";
      return false;
    }
    if (item->GetString("label").empty() ||
        item->GetString("label").ToString().size() > 160) {
      *error = "settings label is required and limited to 160 bytes";
      return false;
    }
    if (item->HasKey("description") &&
        (item->GetType("description") != VTYPE_STRING ||
         item->GetString("description").ToString().size() > 1000)) {
      *error = "settings description must be a string up to 1000 bytes";
      return false;
    }
    if (type == "select") {
      auto options = item->GetList("options");
      if (!options || options->GetSize() == 0 || options->GetSize() > 64) {
        *error = "select setting requires 1..64 options";
        return false;
      }
      std::set<std::string> unique_options;
      for (size_t option = 0; option < options->GetSize(); ++option) {
        const std::string value = options->GetString(option);
        if (options->GetType(option) != VTYPE_STRING || value.empty() ||
            value.size() > 160 || !unique_options.insert(value).second) {
          *error = "select options must be unique non-empty strings up to 160 bytes";
          return false;
        }
      }
    } else if (item->HasKey("options")) {
      *error = "settings options are only valid for select controls";
      return false;
    }
    auto def = item->GetValue("default");
    if (!def) {
      if (type == "bool") item->SetBool("default", false);
      else if (type == "number") item->SetDouble("default", 0);
      else if (type == "select")
        item->SetString("default", item->GetList("options")->GetString(0));
      else if (type == "color") item->SetString("default", "#5e9fe8");
      else item->SetString("default", "");
      def = item->GetValue("default");
    }
    if (!ValueMatchesSetting(def, item)) {
      *error = "setting default does not match its type/options";
      return false;
    }
  }
  return true;
}

bool ValidateManifest(CefRefPtr<CefDictionaryValue> manifest,
                      const std::filesystem::path& base,
                      ModuleRecord* record, std::string* error) {
  if (!manifest) {
    *error = "manifest.json is not a JSON object";
    return false;
  }
  static const std::set<std::string> allowed_fields = {
      "id",          "name",        "version", "entry",
      "minApi",      "description", "permissions", "settings"};
  CefDictionaryValue::KeyList manifest_keys;
  manifest->GetKeys(manifest_keys);
  for (const auto& field : manifest_keys) {
    if (!allowed_fields.count(field.ToString())) {
      *error = "unknown manifest field: " + field.ToString();
      return false;
    }
  }
  const std::string id = manifest->GetString("id");
  const std::string name = manifest->GetString("name");
  const std::string version = manifest->GetString("version");
  const std::string entry = manifest->GetString("entry");
  if (!ValidId(id)) {
    *error = "manifest.id must match [A-Za-z0-9][A-Za-z0-9._-]{0,79}";
    return false;
  }
  if (name.empty() || name.size() > 160 || version.empty() ||
      version.size() > 64 || !SafeRelativeJs(entry)) {
    *error = "manifest name/version/entry is invalid";
    return false;
  }
  if (manifest->HasKey("description") &&
      (manifest->GetType("description") != VTYPE_STRING ||
       manifest->GetString("description").ToString().size() > 1000)) {
    *error = "manifest.description must be a string up to 1000 bytes";
    return false;
  }
  if (manifest->HasKey("minApi") &&
      (manifest->GetType("minApi") != VTYPE_INT ||
       manifest->GetInt("minApi") < 1)) {
    *error = "manifest.minApi must be an integer greater than zero";
    return false;
  }
  std::filesystem::path code = base / CefString(entry).ToWString();
  std::error_code ec;
  const auto canonical_base = std::filesystem::weakly_canonical(base, ec);
  const auto canonical_code = std::filesystem::weakly_canonical(code, ec);
  if (ec || !PathWithin(canonical_base, canonical_code) ||
      !std::filesystem::is_regular_file(canonical_code, ec)) {
    *error = "manifest.entry is missing or leaves the module directory";
    return false;
  }
  auto permissions = manifest->GetList("permissions");
  if (!permissions || permissions->GetSize() > 32) {
    *error = "manifest.permissions must be an array with at most 32 entries";
    return false;
  }
  const auto& allowed = RootedApiPermissions();
  // Suggest the nearest valid permission so any typo or invented name (the
  // classic "design" instead of "design.scoped") is actionable immediately.
  const auto nearest = [&allowed](const std::string& value) -> std::string {
    auto distance = [](const std::string& a, const std::string& b) -> size_t {
      std::vector<size_t> row(b.size() + 1);
      for (size_t j = 0; j <= b.size(); ++j) row[j] = j;
      for (size_t i = 1; i <= a.size(); ++i) {
        size_t diagonal = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
          const size_t above = row[j];
          row[j] = std::min({row[j] + 1, row[j - 1] + 1,
                             diagonal + (a[i - 1] == b[j - 1] ? 0 : 1)});
          diagonal = above;
        }
      }
      return row[b.size()];
    };
    std::string best;
    size_t best_score = 3;
    for (const auto& candidate : allowed) {
      const size_t score = candidate.rfind(value + ".", 0) == 0
                               ? 1
                               : distance(value, candidate);
      if (score < best_score) {
        best_score = score;
        best = candidate;
      }
    }
    return best.empty() ? std::string()
                        : " (did you mean " + best + "?)";
  };
  std::set<std::string> permission_set;
  for (size_t i = 0; i < permissions->GetSize(); ++i) {
    const std::string permission = permissions->GetString(i);
    if (permissions->GetType(i) != VTYPE_STRING ||
        !allowed.count(permission)) {
      *error = "unknown permission: " + permission + nearest(permission);
      return false;
    }
    if (!permission_set.insert(permission).second) {
      *error = "manifest.permissions entries must be unique";
      return false;
    }
  }
  if (!ValidateSettings(manifest, error)) return false;
  record->id = id;
  record->name = name;
  record->version = version;
  record->entry = entry;
  record->base = canonical_base;
  record->code_path = canonical_code;
  record->manifest = manifest->Copy(false);
  record->permissions = std::move(permission_set);
  record->compatible = !manifest->HasKey("minApi") ||
                       manifest->GetInt("minApi") <= kModuleApiVersion;
  if (!record->compatible)
    record->error = "Requires rooted.module/v" +
                    std::to_string(manifest->GetInt("minApi")) +
                    ", browser provides v1";
  return true;
}

CefRefPtr<CefDictionaryValue> DefaultManifest(const std::string& id,
                                               const std::string& name,
                                               const std::string& entry) {
  auto manifest = CefDictionaryValue::Create();
  manifest->SetString("id", id);
  manifest->SetString("name", name);
  manifest->SetString("version", "0.0.0");
  manifest->SetString("entry", entry);
  manifest->SetInt("minApi", 1);
  auto permissions = CefListValue::Create();
  permissions->SetString(0, "tabs");
  permissions->SetString(1, "nav");
  permissions->SetString(2, "dom");
  manifest->SetList("permissions", permissions);
  manifest->SetList("settings", CefListValue::Create());
  return manifest;
}

void ApplyState(ModuleRecord* record) {
  auto state = StateFor(record->id);
  record->enabled = state->GetBool("enabled");
  record->trusted = state->GetBool("trusted");
  record->grant_memory = state->GetBool("grantMemory");
  record->crashed = state->GetBool("crashed");
  record->badge = state->GetString("badge");
  if (record->trusted &&
      (record->fingerprint.empty() ||
       state->GetString("fingerprint") != record->fingerprint)) {
    record->trusted = false;
    record->enabled = false;
    record->crashed = false;
    state->SetBool("trusted", false);
    state->SetBool("grantMemory", false);
    state->SetBool("enabled", false);
    state->SetBool("crashed", false);
  }
  if (!record->valid) record->status = "manifest-error";
  else if (!record->compatible) record->status = "min-api";
  else if (record->crashed) record->status = "crashed";
  else if (!record->enabled || !record->trusted) record->status = "disabled";
  else record->status = "enabled";

  auto saved = state->GetDictionary("settings");
  if (!saved) {
    saved = CefDictionaryValue::Create();
    state->SetDictionary("settings", saved);
  }
  auto schema = record->manifest ? record->manifest->GetList("settings") : nullptr;
  for (size_t i = 0; schema && i < schema->GetSize(); ++i) {
    auto item = schema->GetDictionary(i);
    const std::string key = item->GetString("key");
    auto current = saved->GetValue(key);
    if (!current || !ValueMatchesSetting(current, item))
      saved->SetValue(key, item->GetValue("default")->Copy());
  }
}

void ScanModules() {
  LoadState();
  std::error_code ec;
  std::filesystem::create_directories(ModulesDir(), ec);
  std::filesystem::create_directories(DataDir(), ec);
  const auto canonical_modules = std::filesystem::weakly_canonical(ModulesDir(), ec);
  std::map<std::string, ModuleRecord> next;
  for (const auto& entry : std::filesystem::directory_iterator(ModulesDir(), ec)) {
    if (ec) break;
    ModuleRecord record;
    record.source = CefString(entry.path().filename().wstring());
    if (record.source.rfind(".rooted-", 0) == 0) continue;
    const auto canonical_entry = std::filesystem::weakly_canonical(entry.path(), ec);
    if (ec || !PathWithin(canonical_modules, canonical_entry)) {
      record.id = ValidId(record.source) ? record.source
                                         : "invalid-" + std::to_string(next.size() + 1);
      record.name = record.source;
      record.version = "—";
      record.error = "module source resolves outside the modules directory";
      ApplyState(&record);
      next.emplace(record.id, std::move(record));
      ec.clear();
      continue;
    }
    record.folder = entry.is_directory(ec);
    std::string error;
    if (record.folder) {
      const auto manifest_path = entry.path() / L"manifest.json";
      bool read_ok = false;
      const std::string text = ReadBounded(manifest_path, kManifestLimit, &read_ok);
      if (!read_ok) {
        error = "manifest.json is missing, unreadable or exceeds 256 KiB";
      } else {
        auto manifest = ParseObject(text);
        record.valid = ValidateManifest(manifest, entry.path(), &record, &error);
      }
    } else if (entry.is_regular_file(ec) &&
               Lower(entry.path().extension().string()) == ".js") {
      const std::string id = entry.path().stem().string();
      auto manifest = DefaultManifest(id, entry.path().filename().string(),
                                      entry.path().filename().string());
      record.valid = ValidateManifest(manifest, ModulesDir(), &record, &error);
      record.folder = false;
    } else {
      continue;
    }
    if (record.id.empty()) {
      record.id = record.folder ? entry.path().filename().string()
                                : entry.path().stem().string();
      if (!ValidId(record.id))
        record.id = "invalid-" + std::to_string(next.size() + 1);
      record.name = record.source;
      record.version = "—";
    }
    record.error = error.empty() ? record.error : error;
    if (record.valid) {
      record.fingerprint = ModuleFingerprint(record);
      if (record.fingerprint.empty()) {
        record.valid = false;
        record.error = "module content cannot be fingerprinted or exceeds limits";
      }
    }
    ApplyState(&record);
    if (!next.emplace(record.id, std::move(record)).second) {
      auto& duplicate = next[record.id];
      duplicate.valid = false;
      duplicate.status = "manifest-error";
      duplicate.error = "duplicate module id";
    }
  }
  g_modules = std::move(next);
  SaveState();
  RootedModulesLog("info", "host",
                   "scan completed: " + std::to_string(g_modules.size()) +
                       " module(s)");
}

void NotifyChanged() {
  RootedAutomationEmit("modules.changed", RootedModulesListJson(false));
  if (auto shell = RootedShell::Primary()) shell->SettingsChanged();
}

// Every dangerous manifest permission is spelled out in the consent dialog.
std::wstring DangerousPermissionsText(const ModuleRecord& module) {
  static const std::pair<const char*, const wchar_t*> kDangerous[] = {
      {"devtools", L"DevTools: полный контроль страниц (скрипты, сеть, cookies)"},
      {"net.read", L"чтение сетевого трафика страниц"},
      {"net.write", L"перехват и блокировка сетевых запросов"},
      {"hooks.modify", L"изменение запросов и подмена ответов сайтов"},
      {"cookies", L"чтение и изменение cookies сайтов"},
      {"page.observe", L"отслеживание кликов, ввода в поля, форм и загрузок на страницах"},
      {"page.read", L"чтение содержимого страниц и скриншоты"},
      {"dom", L"управление страницами: клики и ввод от имени пользователя"},
      {"shields.override", L"переопределение решений блокировщика"},
      {"popups", L"перехват и перенаправление всплывающих окон"},
      {"notify.remote", L"отправка уведомлений в Telegram/Discord"},
      {"ai.control", L"управление ИИ-чатом"},
      {"downloads", L"управление загрузками и открытие файлов"},
      {"memory", L"чтение и запись памяти процесса браузера"}};
  std::wstring out;
  for (const auto& [permission, label] : kDangerous)
    if (module.permissions.count(permission))
      out += L"• " + CefString(permission).ToWString() + L" — " + label + L"\n";
  return out;
}

// Static scan for ways the module can reach the network (URLs, page-side
// fetch through DevTools, redirects, opening tabs to arbitrary addresses).
std::wstring NetworkFindingsText(const ModuleRecord& module) {
  bool ok = false;
  const std::string code = ReadBounded(module.code_path, kCodeLimit, &ok);
  if (!ok) return L"";
  static const char* const kNeedles[] = {"http://", "https://", "ws://", "wss://", "fetch(",
                                         "XMLHttpRequest", "WebSocket", "EventSource", "sendBeacon",
                                         "devtools.send", "Runtime.evaluate", "redirectUrl",
                                         "tabs.open", "nav.navigate", "notify.remote"};
  std::wstring out;
  for (const char* needle : kNeedles)
    if (code.find(needle) != std::string::npos) {
      if (!out.empty()) out += L", ";
      out += CefString(needle).ToWString();
    }
  return out;
}

bool PromptTrust(const ModuleRecord& module) {
  HMODULE library = LoadLibraryW(L"comctl32.dll");
  if (!library) {
    const std::wstring fallback=L"Модуль «"+CefString(module.name).ToWString()+L"» получит доступ к данным браузера. Включить только если вы доверяете его коду.";
    return MessageBoxW(RootedShell::Primary()?RootedShell::Primary()->NativeWindow():nullptr,fallback.c_str(),L"Rooted — включение модуля",MB_ICONWARNING|MB_OKCANCEL|MB_DEFBUTTON2|MB_SETFOREGROUND)==IDOK;
  }
  using TaskDialogFn = HRESULT(WINAPI*)(const TASKDIALOGCONFIG*, int*, int*,
                                        BOOL*);
  auto task_dialog = reinterpret_cast<TaskDialogFn>(
      GetProcAddress(library, "TaskDialogIndirect"));
  if (!task_dialog) {
    FreeLibrary(library);
    const std::wstring fallback=L"Модуль «"+CefString(module.name).ToWString()+L"» получит доступ к данным браузера. Включить только если вы доверяете его коду.";
    return MessageBoxW(RootedShell::Primary()?RootedShell::Primary()->NativeWindow():nullptr,fallback.c_str(),L"Rooted — включение модуля",MB_ICONWARNING|MB_OKCANCEL|MB_DEFBUTTON2|MB_SETFOREGROUND)==IDOK;
  }
  const std::wstring name = CefString(module.name).ToWString();
  const std::wstring title = L"ROOTED — включение модуля";
  const std::wstring instruction = L"Модуль «" + name + L"» получает полный доступ к браузеру";
  std::wstring content =
      L"Страницы, запросы, DevTools, журналы и команды могут содержать личные данные. "
      L"Загружайте только модули, которым доверяете. Ответственность на вас.";
  const std::wstring dangerous = DangerousPermissionsText(module);
  if (!dangerous.empty())
    content += L"\n\nОпасные разрешения из manifest.json:\n" + dangerous;
  TASKDIALOGCONFIG config{};
  config.cbSize = sizeof(config);
  config.hwndParent = RootedShell::Primary()
                          ? RootedShell::Primary()->NativeWindow()
                          : nullptr;
  config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
  config.dwCommonButtons = TDCBF_OK_BUTTON | TDCBF_CANCEL_BUTTON;
  config.pszWindowTitle = title.c_str();
  config.pszMainInstruction = instruction.c_str();
  config.pszContent = content.c_str();
  config.pszVerificationText = L"Я понимаю риск и доверяю этому модулю";
  config.nDefaultButton = IDCANCEL;
  int button = IDCANCEL;
  BOOL verified = FALSE;
  const HRESULT hr = task_dialog(&config, &button, nullptr, &verified);
  FreeLibrary(library);
  if (SUCCEEDED(hr)) {
    if (button != IDOK || !verified) return false;
    // Second, separate acknowledgement when the code can talk to the internet.
    const std::wstring network = NetworkFindingsText(module);
    if (network.empty()) return true;
    const std::wstring warning =
        L"Модуль «" + name + L"» имеет доступ в интернет: в коде найдены сетевые вызовы или адреса (" +
        network + L").\n\nОн может отправлять данные страниц, cookies и ввод на сторонние серверы. "
        L"Включайте только если доверяете автору и понимаете риски.\n\nВключить модуль?";
    return MessageBoxW(config.hwndParent, warning.c_str(), L"ROOTED — модуль имеет доступ в интернет",
                       MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2 | MB_SETFOREGROUND) == IDYES;
  }
  const std::wstring fallback=L"Не удалось открыть расширенное подтверждение. Модуль «"+name+L"» получит доступ к данным браузера. Всё равно включить?";
  return MessageBoxW(config.hwndParent,fallback.c_str(),L"Rooted — включение модуля",MB_ICONWARNING|MB_OKCANCEL|MB_DEFBUTTON2|MB_SETFOREGROUND)==IDOK;
}

bool RecyclePath(const std::filesystem::path& path) {
  std::wstring source = path.wstring();
  source.push_back(L'\0');
  source.push_back(L'\0');
  SHFILEOPSTRUCTW operation{};
  operation.wFunc = FO_DELETE;
  operation.pFrom = source.c_str();
  operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI |
                     FOF_SILENT;
  return SHFileOperationW(&operation) == 0 && !operation.fAnyOperationsAborted;
}

std::string TailFile(const std::filesystem::path& path, int count) {
  count = (std::max)(1, (std::min)(2000, count));
  bool ok = false;
  std::string text = ReadBounded(path, 16 * 1024 * 1024, &ok);
  if (!ok) return "";
  size_t position = text.size();
  for (int lines = 0; position > 0 && lines < count; ++lines) {
    position = text.rfind('\n', position - 1);
    if (position == std::string::npos) {
      position = 0;
      break;
    }
  }
  return text.substr(position ? position + 1 : 0);
}

bool GlobMatch(const std::string& raw_pattern, const std::string& raw_text) {
  const std::string pattern = Lower(raw_pattern);
  const std::string text = Lower(raw_text);
  size_t p = 0, t = 0, star = std::string::npos, mark = 0;
  while (t < text.size()) {
    if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
      ++p;
      ++t;
    } else if (p < pattern.size() && pattern[p] == '*') {
      star = p++;
      mark = t;
    } else if (star != std::string::npos) {
      p = star + 1;
      t = ++mark;
    } else {
      return false;
    }
  }
  while (p < pattern.size() && pattern[p] == '*') ++p;
  return p == pattern.size();
}

std::string PermissionFor(const std::string& method) {
  // Exact method lookup, generated from the same contract as system.list.
  // Prefixes must never authorize misspelled or non-existent methods.
  return RootedModulePermissionFor(method);
}

bool IsRunnable(const ModuleRecord& module) {
  return module.valid && module.compatible && module.trusted && module.enabled &&
         !module.crashed;
}

void StopHost() {
  // Invalidate an already-posted unexpected-exit callback before asking the
  // supervisor to stop. The watchdog owns a duplicate process handle, so it
  // can be joined safely before the browser closes its handles.
  ++g_host_generation;
  if (g_host_stop) SetEvent(g_host_stop);
  if (g_host_process) {
    const DWORD wait = WaitForSingleObject(g_host_process, 2000);
    if (wait == WAIT_TIMEOUT) {
      RootedModulesLog("warning", "host",
                       "graceful shutdown exceeded 2 seconds; process killed");
      TerminateProcess(g_host_process, 0xE006);
      WaitForSingleObject(g_host_process, 1000);
    }
  }
  if (g_host_watchdog.joinable()) g_host_watchdog.join();
  if (g_host_thread) CloseHandle(g_host_thread);
  if (g_host_process) CloseHandle(g_host_process);
  if (g_host_stop) CloseHandle(g_host_stop);
  if (g_host_job) CloseHandle(g_host_job);
  g_host_thread = g_host_process = g_host_stop = g_host_job = nullptr;
  // Native cleanup, including unexpected exit and restart: no JS callback and
  // no writes to design.json. Do this after the old host has stopped.
  RootedModuleV2RevertAll();
  g_host_stop_name.clear();
  std::error_code ec;
  std::filesystem::remove(std::filesystem::path(g_profile) /
                              L"module-host-launch.dpapi",
                          ec);
}

void HandleUnexpectedHostExit(uint64_t generation, DWORD exit_code) {
  CEF_REQUIRE_UI_THREAD();
  if (generation != g_host_generation.load() || !g_host_process) return;
  RootedModulesLog("error", "host",
                   "module host exited unexpectedly with code " +
                       std::to_string(exit_code));
  for (auto& [id, module] : g_modules) {
    if (!IsRunnable(module)) continue;
    auto saved = StateFor(id);
    saved->SetBool("crashed", true);
    saved->SetBool("enabled", false);
    module.crashed = true;
    module.enabled = false;
    module.status = "crashed";
    module.error = "Module host exited unexpectedly (code " +
                   std::to_string(exit_code) + ")";
    RootedAutomationEmit("module.crashed",
                         "{\"moduleId\":\"" + id +
                             "\",\"reason\":\"host-exit\"}");
  }
  SaveState();
  StopHost();
  NotifyChanged();
}

bool HasRunnableModules() {
  return std::any_of(g_modules.begin(), g_modules.end(), [](const auto& pair) {
    return IsRunnable(pair.second);
  });
}

std::wstring QuoteArg(const std::wstring& value) {
  std::wstring out = L"\"";
  size_t slashes = 0;
  for (wchar_t c : value) {
    if (c == L'\\') {
      ++slashes;
      continue;
    }
    if (c == L'\"') {
      out.append(slashes * 2 + 1, L'\\');
      out.push_back(c);
      slashes = 0;
      continue;
    }
    out.append(slashes, L'\\');
    slashes = 0;
    out.push_back(c);
  }
  out.append(slashes * 2, L'\\');
  out.push_back(L'\"');
  return out;
}

bool ConfirmAiWrite(const std::string& operation, const std::string& id) {
  std::wstring text = L"ИИ хочет " +
      std::wstring(operation == "modules.create" ? L"создать" : L"изменить") +
      L" модуль «" + CefString(id).ToWString() +
      L"». Код будет сохранён выключенным. Включить модуль сможет только пользователь на странице модулей.\n\nРазрешить одну запись?";
  CefSetOSModalLoop(true);
  const int answer = MessageBoxW(
      RootedShell::Primary() ? RootedShell::Primary()->NativeWindow() : nullptr,
      text.c_str(), L"ROOTED — подтверждение записи модуля",
      MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
  CefSetOSModalLoop(false);
  return answer == IDYES;
}

}  // namespace

void RootedModulesLog(const std::string& level, const std::string& module_id,
                      const std::string& message) {
  if (g_profile.empty()) return;
  std::lock_guard<std::mutex> guard(g_log_mutex);
  const auto path = LogPath();
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  const auto size = std::filesystem::exists(path, ec)
                        ? std::filesystem::file_size(path, ec)
                        : 0;
  if (!ec && size >= kLogRotateAt) {
    auto rotated = path;
    rotated += L".1";
    std::filesystem::remove(rotated, ec);
    std::filesystem::rename(path, rotated, ec);
  }
  std::ofstream log(path, std::ios::binary | std::ios::app);
  if (!log) return;
  std::string clean = message;
  for (char& c : clean)
    if (c == '\r' || c == '\n') c = ' ';
  if (clean.size() > 4096) clean.resize(4096);
  log << Timestamp() << " [" << level << "] [" << module_id << "] " << clean
      << "\r\n";
}

void RootedModulesInitialize(const std::wstring& profile_dir) {
  RootedModuleV2Initialize();
  g_profile = profile_dir;
  g_state = nullptr;
  LoadState();
  ScanModules();
}

void RootedModulesStartHost() {
  if (g_profile.empty() || g_host_process || !HasRunnableModules()) return;
  const int port = RootedAutomationPort();
  const std::string token = RootedAutomationTokenForHost();
  const std::string nonce = RootedAutomationModuleNonce();
  if (port <= 0 || token.empty() || nonce.empty()) {
    RootedModulesLog("error", "host", "automation transport is unavailable");
    return;
  }
  g_host_stop_name = L"Local\\RootedModuleHostStop-" +
                     std::to_wstring(GetCurrentProcessId()) + L"-" +
                     std::to_wstring(GetTickCount64());
  g_host_stop = CreateEventW(nullptr, TRUE, FALSE, g_host_stop_name.c_str());
  if (!g_host_stop) {
    RootedModulesLog("error", "host", "cannot create shutdown event");
    return;
  }
  auto launch = CefDictionaryValue::Create();
  launch->SetInt("port", port);
  launch->SetString("token", token);
  launch->SetString("nonce", nonce);
  launch->SetString("profile", CefString(g_profile));
  launch->SetString("stopEvent", CefString(g_host_stop_name));
  launch->SetInt("browserPid", static_cast<int>(GetCurrentProcessId()));
  const auto launch_path = std::filesystem::path(g_profile) /
                           L"module-host-launch.dpapi";
  if (!RootedPrivate::Write(launch_path, launch)) {
    RootedModulesLog("error", "host", "cannot write encrypted launch data");
    CloseHandle(g_host_stop);
    g_host_stop = nullptr;
    return;
  }
  const std::wstring executable = ExeDirW() + L"\\rooted_module_host.exe";
  std::wstring command = QuoteArg(executable) + L" --rooted-module-host --launch=" +
                         QuoteArg(launch_path.wstring());
  std::vector<wchar_t> mutable_command(command.begin(), command.end());
  mutable_command.push_back(L'\0');
  STARTUPINFOW startup{sizeof(startup)};
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(executable.c_str(), mutable_command.data(), nullptr,
                      nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr,
                      ExeDirW().c_str(), &startup, &process)) {
    RootedModulesLog("error", "host",
                     "CreateProcess failed: " + std::to_string(GetLastError()));
    CloseHandle(g_host_stop);
    g_host_stop = nullptr;
    std::error_code cleanup_error;
    std::filesystem::remove(launch_path, cleanup_error);
    return;
  }
  g_host_process = process.hProcess;
  g_host_thread = process.hThread;
  g_host_job = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (!g_host_job ||
      !SetInformationJobObject(g_host_job, JobObjectExtendedLimitInformation,
                               &limits, sizeof(limits)) ||
      !AssignProcessToJobObject(g_host_job, g_host_process) ||
      ResumeThread(g_host_thread) == static_cast<DWORD>(-1)) {
    RootedModulesLog("error", "host",
                     "cannot apply process isolation or resume module host");
    TerminateProcess(g_host_process, 0xE007);
    WaitForSingleObject(g_host_process, 1000);
    CloseHandle(g_host_thread);
    CloseHandle(g_host_process);
    if (g_host_job) CloseHandle(g_host_job);
    CloseHandle(g_host_stop);
    g_host_thread = g_host_process = g_host_job = g_host_stop = nullptr;
    g_host_stop_name.clear();
    std::error_code cleanup_error;
    std::filesystem::remove(launch_path, cleanup_error);
    return;
  }
  const uint64_t generation = ++g_host_generation;
  HANDLE watched_process = nullptr;
  if (!DuplicateHandle(GetCurrentProcess(), g_host_process,
                       GetCurrentProcess(), &watched_process, SYNCHRONIZE |
                       PROCESS_QUERY_LIMITED_INFORMATION, FALSE, 0)) {
    RootedModulesLog("error", "host", "cannot create module host watchdog");
    StopHost();
    return;
  }
  try {
    g_host_watchdog = std::thread([watched_process, generation] {
      WaitForSingleObject(watched_process, INFINITE);
      DWORD exit_code = 0;
      GetExitCodeProcess(watched_process, &exit_code);
      CloseHandle(watched_process);
      if (generation == g_host_generation.load())
        CefPostTask(TID_UI, base::BindOnce(&HandleUnexpectedHostExit,
                                           generation, exit_code));
    });
  } catch (...) {
    CloseHandle(watched_process);
    RootedModulesLog("error", "host", "cannot start module host watchdog");
    StopHost();
    return;
  }
  RootedModulesLog("info", "host",
                   "started pid=" + std::to_string(process.dwProcessId));
}

void RootedModulesRestartHost() {
  StopHost();
  ScanModules();
  RootedModulesStartHost();
  NotifyChanged();
}

void RootedModulesShutdown() {
  RootedModuleV2Shutdown();
  StopHost();
  RootedModulesLog("info", "host", "browser shutdown complete");
  g_modules.clear();
  g_state = nullptr;
  std::unique_lock<std::shared_mutex> lock(g_policy_lock);
  g_interceptors.clear();
  g_attached_tabs.clear();
}

std::string RootedModulesListJson(bool include_code) {
  auto out = CefDictionaryValue::Create();
  out->SetInt("apiVersion", kModuleApiVersion);
  out->SetString("folder", CefString(ModulesDir().wstring()));
  out->SetString("log", CefString(LogPath().wstring()));
  out->SetBool("hostRunning", g_host_process &&
                                  WaitForSingleObject(g_host_process, 0) ==
                                      WAIT_TIMEOUT);
  auto list = CefListValue::Create();
  int index = 0;
  for (const auto& [id, module] : g_modules) {
    auto item = CefDictionaryValue::Create();
    item->SetString("id", id);
    item->SetString("name", module.name);
    item->SetString("version", module.version);
    item->SetString("entry", module.entry);
    item->SetString("source", module.source);
    item->SetString("status", module.status);
    item->SetString("error", module.error);
    item->SetString("badge", module.badge);
    item->SetBool("enabled", module.enabled);
    item->SetBool("trusted", module.trusted);
    item->SetBool("grantMemory", module.grant_memory);
    item->SetBool("crashed", module.crashed);
    item->SetBool("valid", module.valid);
    item->SetBool("compatible", module.compatible);
    if (module.manifest) {
      item->SetDictionary("manifest", module.manifest->Copy(false));
      auto state = StateFor(id, false);
      item->SetDictionary(
          "values", state && state->GetDictionary("settings")
                        ? state->GetDictionary("settings")->Copy(false)
                        : CefDictionaryValue::Create());
    }
    if (include_code) {
      bool ok = false;
      const std::string code = ReadBounded(module.code_path, kCodeLimit, &ok);
      if (ok) item->SetString("code", code);
    }
    list->SetDictionary(index++, item);
  }
  out->SetList("modules", list);
  out->SetString("logTail", TailFile(LogPath(), 200));
  return Json(out);
}

bool RootedModulesAuthorize(const std::string& module_id,
                            const std::string& method, std::string* reason) {
  if (method.rfind("host.", 0) == 0) {
    if (module_id.empty()) return true;
    if (reason) *reason = "Host control methods are not exposed to modules";
    return false;
  }
  auto it = g_modules.find(module_id);
  if (it == g_modules.end()) {
    if (reason) *reason = "Unknown module id";
    return false;
  }
  if (!IsRunnable(it->second)) {
    if (reason) *reason = "Module is disabled, crashed or invalid";
    return false;
  }
  const std::string required = PermissionFor(method);
  if (required.empty()) {
    if (reason) *reason = "Unknown module method: " + method;
    return false;
  }
  // 'base' is an internal sentinel, never a manifest permission.
  if (required == "base") return true;
  for (const auto& permission : RootedModulePermissionTable().at(method)) {
    if (!it->second.permissions.count(permission)) {
      if (reason) *reason = "Manifest permission required: " + permission;
      return false;
    }
  }
  if(required=="memory"&&!it->second.grant_memory){if(reason)*reason="Memory access requires the separate red user grant";return false;}
  return true;
}

int RootedModulesAttachedTab(const std::string& module_id) {
  std::shared_lock<std::shared_mutex> lock(g_policy_lock);
  auto it = g_attached_tabs.find(module_id);
  return it == g_attached_tabs.end() ? 0 : it->second;
}

void RootedModulesSetAttachedTab(const std::string& module_id, int tab_id) {
  std::unique_lock<std::shared_mutex> lock(g_policy_lock);
  g_attached_tabs[module_id] = tab_id;
}

bool RootedModulesIntercept(CefRefPtr<CefRequest> request) {
  if (!request) return false;
  const std::string original = request->GetURL();
  if (original.rfind("http://", 0) != 0 && original.rfind("https://", 0) != 0 &&
      original.rfind("ws://", 0) != 0 && original.rfind("wss://", 0) != 0)
    return false;
  std::shared_lock<std::shared_mutex> lock(g_policy_lock);
  for (const auto& rule : g_interceptors) {
    if (!GlobMatch(rule.pattern, original)) continue;
    if (rule.action == "block") {
      RootedModulesLog("info", rule.module_id, "interceptor blocked " + original);
      return true;
    }
    if (rule.action != "modify") continue;
    if (!rule.redirect.empty() &&
        (rule.redirect.rfind("http://", 0) == 0 ||
         rule.redirect.rfind("https://", 0) == 0))
      request->SetURL(rule.redirect);
    CefRequest::HeaderMap headers;
    request->GetHeaderMap(headers);
    for (auto it = headers.begin(); it != headers.end();) {
      if (rule.remove_headers.count(Lower(it->first.ToString())))
        it = headers.erase(it);
      else
        ++it;
    }
    for (const auto& [name, value] : rule.set_headers) {
      for (auto it = headers.begin(); it != headers.end();) {
        if (Lower(it->first.ToString()) == name)
          it = headers.erase(it);
        else
          ++it;
      }
      headers.insert({name, value});
    }
    request->SetHeaderMap(headers);
  }
  return false;
}

void RootedModulesHostState(const std::string& module_id,
                            const std::string& state,
                            const std::string& detail) {
  if (module_id == "host") {
    RootedModulesLog(state == "error" ? "error" : "info", module_id, detail);
    NotifyChanged();
    return;
  }
  auto it = g_modules.find(module_id);
  if (it == g_modules.end()) return;
  auto saved = StateFor(module_id);
  if (state == "crashed" || state == "timeout" || state == "error") {
    RootedModuleV2Remove(module_id, state);
    saved->SetBool("crashed", true);
    saved->SetBool("enabled", false);
    it->second.crashed = true;
    it->second.enabled = false;
    it->second.status = "crashed";
    it->second.error = detail.empty() ? "Module crashed" : detail;
    SaveState();
    RootedAutomationEmit(
        "module.crashed",
        "{\"moduleId\":\"" + module_id + "\",\"reason\":\"" +
            (state == "timeout" ? "init-timeout" : "runtime-error") +
            "\"}");
  } else if (state == "running") {
    it->second.status = "enabled";
    it->second.error.clear();
  }
  RootedModulesLog(state == "running" ? "info" : "error", module_id,
                   state + (detail.empty() ? "" : ": " + detail));
  NotifyChanged();
}

bool RootedModulesRpc(const std::string& module_id, const std::string& method,
                      CefRefPtr<CefDictionaryValue> params,
                      std::string* result_json, int* error_code,
                      std::string* error_message) {
  if (!params) params = CefDictionaryValue::Create();
  auto fail = [&](int code, const std::string& message) {
    if (error_code) *error_code = code;
    if (error_message) *error_message = message;
    return true;
  };
  if(method.rfind("host.",0)==0&&!module_id.empty())
    return fail(-32001,"Host control methods are not exposed to modules");
  if (method == "host.ready") {
    RootedModulesHostState("host", "running", "module host connected");
    *result_json = "{\"ready\":true}";
    return true;
  }
  if (method == "host.plan") {
    auto out=CefDictionaryValue::Create();auto list=CefListValue::Create();int index=0;
    for(const auto& [id,module]:g_modules){
      if(!IsRunnable(module))continue;
      auto item=CefDictionaryValue::Create();item->SetString("id",id);
      item->SetString("name",module.name);item->SetString("entry",module.entry);
      item->SetString("codePath",CefString(module.code_path.wstring()));
      item->SetString("basePath",CefString(module.base.wstring()));
      item->SetBool("memoryAllowed",module.permissions.count("memory")!=0&&module.grant_memory);
      list->SetDictionary(index++,item);
    }
    out->SetList("modules",list);out->SetInt("initTimeoutMs",5000);
    *result_json=Json(out);return true;
  }
  if (method == "host.log") {
    std::string level=params->GetString("level");
    if(level!="debug"&&level!="info"&&level!="warning"&&level!="error")level="info";
    RootedModulesLog(level,params->GetString("id"),params->GetString("message"));
    *result_json="{}";return true;
  }
  if (method == "host.moduleState") {
    RootedModulesHostState(params->GetString("id"), params->GetString("state"),
                           params->GetString("detail"));
    *result_json = "{}";
    return true;
  }
  std::string reason;
  if (!RootedModulesAuthorize(module_id, method, &reason))
    return fail(-32001, reason);

  std::string v2_result,v2_error;
  if (RootedModuleV2Rpc(module_id,method,params,&v2_result,&v2_error)) { if(!v2_error.empty())return fail(-32602,v2_error);*result_json=v2_result;return true; }
  if (method.rfind("storage.", 0) == 0) {
    const std::string key = params->GetString("key");
    if (method != "storage.list" && (!ValidId(key) || key.size() > 128))
      return fail(-32602, "storage key is invalid");
    const auto path = DataDir() / CefString(module_id + ".json").ToWString();
    bool ok = false;
    auto store = ParseObject(ReadBounded(path, kStorageQuota, &ok));
    if (!ok || !store) store = CefDictionaryValue::Create();
    if (method == "storage.list") {
      CefDictionaryValue::KeyList keys;
      store->GetKeys(keys);
      std::sort(keys.begin(), keys.end());
      auto out = CefDictionaryValue::Create();
      auto list = CefListValue::Create();
      for (size_t i = 0; i < keys.size(); ++i) list->SetString(i, keys[i]);
      out->SetList("keys", list);
      *result_json = Json(out);
      return true;
    }
    if (method == "storage.get") {
      auto out = CefDictionaryValue::Create();
      auto value = store->GetValue(key);
      if (value)
        out->SetValue("value", value->Copy());
      else
        out->SetNull("value");
      *result_json = Json(out);
      return true;
    }
    if (method == "storage.delete") {
      store->Remove(key);
    } else if (method == "storage.set") {
      auto value = params->GetValue("value");
      if (!value) return fail(-32602, "storage.set requires value");
      store->SetValue(key, value->Copy());
    } else {
      return false;
    }
    const std::string serialized = Json(store);
    if (serialized.size() > kStorageQuota)
      return fail(-32000, "module storage quota is 4 MiB");
    if (!WriteAtomic(path, serialized))
      return fail(-32000, "cannot persist module storage");
    *result_json = "{}";
    return true;
  }

  if (method == "settings.register" || method == "settings.get") {
    auto out = CefDictionaryValue::Create();
    auto it = g_modules.find(module_id);
    out->SetList("schema", it->second.manifest->GetList("settings")->Copy());
    out->SetDictionary("values",
                       StateFor(module_id)->GetDictionary("settings")->Copy(false));
    *result_json = Json(out);
    return true;
  }
  if (method == "settings.set") {
    const std::string key = params->GetString("key");
    auto value = params->GetValue("value");
    auto schema = g_modules[module_id].manifest->GetList("settings");
    CefRefPtr<CefDictionaryValue> match;
    for (size_t i = 0; schema && i < schema->GetSize(); ++i) {
      auto item = schema->GetDictionary(i);
      if (item->GetString("key") == key) match = item;
    }
    if (!match || !ValueMatchesSetting(value, match))
      return fail(-32602, "setting is outside the module namespace or invalid");
    auto settings = StateFor(module_id)->GetDictionary("settings");
    auto previous = settings->GetValue(key);
    auto previous_copy = previous ? previous->Copy() : nullptr;
    settings->SetValue(key, value->Copy());
    if (!SaveState()) {
      if (previous_copy)
        settings->SetValue(key, previous_copy);
      else
        settings->Remove(key);
      return fail(-32000, "cannot save module setting");
    }
    NotifyChanged();
    *result_json = "{}";
    return true;
  }
  if (method == "ui.badge") {
    std::string text = params->GetString("text");
    if (text.size() > 24) text.resize(24);
    auto state = StateFor(module_id);
    const std::string previous = state->GetString("badge");
    state->SetString("badge", text);
    g_modules[module_id].badge = text;
    if (!SaveState()) {
      state->SetString("badge", previous);
      g_modules[module_id].badge = previous;
      return fail(-32000, "cannot persist module badge");
    }
    NotifyChanged();
    *result_json = "{}";
    return true;
  }
  if (method == "ui.notify") {
    const std::string title = params->GetString("title");
    const std::string text = params->GetString("text");
    if (title.empty() || title.size() > 240 || text.size() > 1024)
      return fail(-32602, "notification title/text is invalid");
    RootedModuleNotify(title, text);
    *result_json = "{}";
    return true;
  }
  if (method == "interceptor.register") {
    auto patterns = params->GetList("patterns");
    if (!patterns || patterns->GetSize() > 128)
      return fail(-32602, "patterns must contain at most 128 entries");
    std::vector<InterceptorRule> rules;
    for (size_t i = 0; i < patterns->GetSize(); ++i) {
      InterceptorRule rule;
      rule.module_id = module_id;
      if (patterns->GetType(i) == VTYPE_STRING) {
        rule.pattern = patterns->GetString(i);
        rule.action = "observe";
      } else {
        auto item = patterns->GetDictionary(i);
        if (!item) return fail(-32602, "invalid interceptor entry");
        rule.pattern = item->GetString("pattern");
        rule.action = item->GetString("action");
        rule.redirect = item->GetString("redirect");
        auto set = item->GetDictionary("setHeaders");
        if (item->HasKey("setHeaders") && !set)
          return fail(-32602, "setHeaders must be an object");
        CefDictionaryValue::KeyList keys;
        if (set) set->GetKeys(keys);
        if (keys.size() > 64)
          return fail(-32602, "setHeaders accepts at most 64 fields");
        for (const auto& key : keys) {
          const std::string name = Lower(key.ToString());
          if (name == "host" || name == "content-length")
            return fail(-32602, "Host and Content-Length cannot be overwritten");
          const std::string value = set->GetString(key);
          if (!ValidHeaderName(name) || !ValidHeaderValue(value))
            return fail(-32602, "invalid interceptor header name/value");
          rule.set_headers[name] = value;
        }
        auto remove = item->GetList("removeHeaders");
        if (item->HasKey("removeHeaders") && !remove)
          return fail(-32602, "removeHeaders must be an array");
        if (remove && remove->GetSize() > 64)
          return fail(-32602, "removeHeaders accepts at most 64 fields");
        for (size_t j = 0; remove && j < remove->GetSize(); ++j) {
          auto value = remove->GetValue(j);
          const std::string name = Lower(remove->GetString(j));
          if (!value || value->GetType() != VTYPE_STRING ||
              !ValidHeaderName(name))
            return fail(-32602, "invalid removeHeaders field");
          rule.remove_headers.insert(name);
        }
      }
      if (rule.pattern.empty() || rule.pattern.size() > 2048 ||
          (rule.action != "observe" && rule.action != "modify" &&
           rule.action != "block") || rule.redirect.size() > 2048 ||
          (!rule.redirect.empty() &&
           rule.redirect.rfind("http://", 0) != 0 &&
           rule.redirect.rfind("https://", 0) != 0) ||
          (rule.action != "modify" &&
           (!rule.redirect.empty() || !rule.set_headers.empty() ||
            !rule.remove_headers.empty())))
        return fail(-32602, "invalid interceptor pattern/action");
      rules.push_back(std::move(rule));
    }
    {
      std::unique_lock<std::shared_mutex> lock(g_policy_lock);
      g_interceptors.erase(
          std::remove_if(g_interceptors.begin(), g_interceptors.end(),
                         [&](const InterceptorRule& rule) {
                           return rule.module_id == module_id;
                         }),
          g_interceptors.end());
      g_interceptors.insert(g_interceptors.end(), rules.begin(), rules.end());
    }
    *result_json = "{\"registered\":" + std::to_string(rules.size()) + "}";
    return true;
  }
  if (method == "logs.read") {
    const std::string source = params->GetString("source");
    const int tail = params->HasKey("tail") ? params->GetInt("tail") : 200;
    std::filesystem::path path;
    if (source == "modules") path = LogPath();
    else if (source == "debug") path = std::filesystem::path(g_profile) / L"debug.log";
    else return fail(-32602, "source must be debug or modules");
    auto out = CefDictionaryValue::Create();
    out->SetString("source", source);
    out->SetString("text", TailFile(path, tail));
    out->SetBool("readOnly", true);
    *result_json = Json(out);
    return true;
  }
  if (method == "crash.list") {
    auto out = CefDictionaryValue::Create();
    auto list = CefListValue::Create();
    int index = 0;
    std::error_code ec;
    for (const auto& folder : {std::filesystem::path(g_profile) / L"Crashpad" /
                                   L"reports",
                               std::filesystem::path(g_profile) / L"crashes"}) {
      for (const auto& file : std::filesystem::directory_iterator(folder, ec)) {
        if (ec || index >= 200) break;
        if (!file.is_regular_file(ec)) continue;
        auto item = CefDictionaryValue::Create();
        item->SetString("name", CefString(file.path().filename().wstring()));
        item->SetDouble("size", static_cast<double>(file.file_size(ec)));
        list->SetDictionary(index++, item);
      }
      ec.clear();
    }
    out->SetList("crashes", list);
    out->SetBool("readOnly", true);
    *result_json = Json(out);
    return true;
  }
  return false;
}

bool RootedModulesUiQuery(
    CefRefPtr<CefDictionaryValue> request,
    CefRefPtr<CefMessageRouterBrowserSide::Callback> callback) {
  const std::string command = request->GetString("cmd");
  if (command == "modulesList") {
    callback->Success(RootedModulesListJson(false));
    return true;
  }
  if (command == "modulesRescan") {
    RootedModulesRestartHost();
    callback->Success(RootedModulesListJson(false));
    return true;
  }
  if (command == "modulesOpenFolder") {
    ShellExecuteW(nullptr, L"open", ModulesDir().c_str(), nullptr, nullptr,
                  SW_SHOWNORMAL);
    callback->Success("{}");
    return true;
  }
  if (command == "modulesOpenLog") {
    ShellExecuteW(nullptr, L"open", LogPath().c_str(), nullptr, nullptr,
                  SW_SHOWNORMAL);
    callback->Success("{}");
    return true;
  }
  if (command == "moduleEnable" || command == "moduleDisable" ||
      command == "moduleDelete") {
    const std::string id = request->GetString("id");
    auto it = g_modules.find(id);
    if (it == g_modules.end()) {
      callback->Failure(-2, "Module not found");
      return true;
    }
    auto state = StateFor(id);
    auto previous_state = state ? state->Copy(false) : nullptr;
    std::string log_message;
    if (command == "moduleEnable") {
      if (!it->second.valid || !it->second.compatible) {
        callback->Failure(-2, it->second.error);
        return true;
      }
      if (!it->second.trusted && !PromptTrust(it->second)) {
        callback->Failure(-3, "Module was not enabled: acknowledgement required");
        return true;
      }
      state->SetBool("trusted", true);
      state->SetBool("enabled", true);
      state->SetBool("crashed", false);
      state->SetString("fingerprint", it->second.fingerprint);
      log_message = "enabled by user; crash flag cleared";
    } else if (command == "moduleDisable") {
      state->SetBool("enabled", false);
      log_message = "disabled by user";
    } else {
      if (!RecyclePath(it->second.folder ? it->second.base
                                        : it->second.code_path)) {
        callback->Failure(-1, "Could not move module to Recycle Bin");
        return true;
      }
      g_state->GetDictionary("modules")->Remove(id);
      log_message = "moved to Recycle Bin";
    }
    if (!SaveState() && command != "moduleDelete") {
      if (previous_state)
        g_state->GetDictionary("modules")->SetDictionary(id, previous_state);
      callback->Failure(-1, "Could not persist module state");
      return true;
    }
    RootedModulesLog("info", id, log_message);
    RootedModulesRestartHost();
    callback->Success(RootedModulesListJson(false));
    return true;
  }
  if(command=="moduleGrantMemory"){
    const std::string id=request->GetString("id");auto it=g_modules.find(id);if(it==g_modules.end()||!it->second.permissions.count("memory")){callback->Failure(-2,"Module does not request memory permission");return true;}bool grant=request->GetBool("grant");if(grant){const int answer=MessageBoxW(RootedShell::Primary()?RootedShell::Primary()->NativeWindow():nullptr,L"Разрешить модулю чтение и изменение памяти процесса браузера? Это может привести к утечке данных, повреждению памяти и аварийному завершению. Разрешайте только полностью доверенному коду.",L"ROOTED — ОПАСНЫЙ ДОСТУП К ПАМЯТИ",MB_ICONERROR|MB_YESNO|MB_DEFBUTTON2);if(answer!=IDYES){callback->Failure(-3,"Memory grant denied");return true;}}auto state=StateFor(id);state->SetBool("grantMemory",grant);if(!SaveState()){callback->Failure(-1,"Could not persist memory grant");return true;}RootedModulesRestartHost();callback->Success(RootedModulesListJson(false));return true;
  }
  if (command == "moduleSettingSet") {
    const std::string id = request->GetString("id");
    const std::string key = request->GetString("key");
    auto module = g_modules.find(id);
    auto value = request->GetValue("value");
    CefRefPtr<CefDictionaryValue> match;
    auto schema = module != g_modules.end() && module->second.manifest
                      ? module->second.manifest->GetList("settings")
                      : nullptr;
    for (size_t i = 0; schema && i < schema->GetSize(); ++i) {
      auto item = schema->GetDictionary(i);
      if (item && item->GetString("key") == key) match = item;
    }
    if (module == g_modules.end() || !module->second.valid || !match ||
        !ValueMatchesSetting(value, match)) {
      callback->Failure(-2,
                        "Setting is outside the module namespace or invalid");
      return true;
    }
    auto state = StateFor(id);
    auto settings = state->GetDictionary("settings");
    if (!settings) {
      settings = CefDictionaryValue::Create();
      state->SetDictionary("settings", settings);
    }
    auto previous = settings->GetValue(key);
    auto previous_copy = previous ? previous->Copy() : nullptr;
    settings->SetValue(key, value->Copy());
    if (!SaveState()) {
      if (previous_copy)
        settings->SetValue(key, previous_copy);
      else
        settings->Remove(key);
      callback->Failure(-1, "Could not persist module setting");
      return true;
    }
    NotifyChanged();
    callback->Success("{}");
    return true;
  }
  if (command == "skillsList") {
    callback->Success(RootedSkillsListJson());
    return true;
  }
  return false;
}

std::string RootedSkillsListJson() {
  auto out = CefDictionaryValue::Create();
  auto list = CefListValue::Create();
  int index = 0;
  const auto folder = std::filesystem::path(g_profile) / L"skills";
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  std::vector<std::filesystem::path> files;
  for (const auto& file : std::filesystem::directory_iterator(folder, ec)) {
    if (ec) break;
    if (file.is_regular_file(ec) &&
        Lower(file.path().extension().string()) == ".md")
      files.push_back(file.path());
  }
  std::sort(files.begin(), files.end(), [](const auto& left, const auto& right) {
    return Lower(left.filename().string()) < Lower(right.filename().string());
  });
  std::set<std::string> seen_skills;
  for (const auto& path : files) {
    if (index >= 64) break;
    const std::string skill_id = path.stem().string();
    if (!ValidId(skill_id) || !seen_skills.insert(Lower(skill_id)).second)
      continue;
    bool ok = false;
    const std::string text = ReadBounded(path, 256 * 1024, &ok);
    if (!ok) continue;
    std::string name = skill_id;
    std::string icon = "✦";
    std::vector<std::string> tools;
    std::string body = text;
    bool invalid = false;
    if (text.rfind("---\n", 0) == 0 || text.rfind("---\r\n", 0) == 0) {
      const size_t start = text.find('\n') + 1;
      size_t cursor = start;
      size_t end = std::string::npos;
      size_t body_start = std::string::npos;
      while (cursor <= text.size()) {
        const size_t newline = text.find('\n', cursor);
        std::string line = text.substr(cursor, newline - cursor);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "---") {
          end = cursor;
          body_start = newline == std::string::npos ? text.size() : newline + 1;
          break;
        }
        if (newline == std::string::npos) break;
        cursor = newline + 1;
      }
      if (end != std::string::npos) {
        std::istringstream front(text.substr(start, end - start));
        std::string line;
        std::set<std::string> seen_tools;
        while (std::getline(front, line)) {
          if (!line.empty() && line.back() == '\r') line.pop_back();
          const size_t colon = line.find(':');
          if (colon == std::string::npos) continue;
          const std::string key = Lower(Trim(line.substr(0, colon)));
          std::string value = Trim(line.substr(colon + 1));
          if (key == "name" && !value.empty() && value.size() <= 80) name = value;
          else if (key == "icon" && !value.empty() && value.size() <= 32) icon = value;
          else if (key == "tools" || key == "tools-allowlist") {
            if (!value.empty() && value.front() == '[' && value.back() == ']')
              value = value.substr(1, value.size() - 2);
            std::istringstream values(value);
            std::string tool;
            while (std::getline(values, tool, ',')) {
              tool = Trim(tool);
              if (tool.size() >= 2 &&
                  ((tool.front() == '\"' && tool.back() == '\"') ||
                   (tool.front() == '\'' && tool.back() == '\'')))
                tool = tool.substr(1, tool.size() - 2);
              if (!ValidId(tool) ||
                  !seen_tools.insert(Lower(tool)).second || tools.size() >= 32) {
                invalid = true;
                break;
              }
              tools.push_back(tool);
            }
          }
          if (invalid) break;
        }
        body = text.substr(body_start);
      } else {
        invalid = true;
      }
    }
    if (invalid || Trim(body).empty()) continue;
    auto item = CefDictionaryValue::Create();
    item->SetString("id", skill_id);
    item->SetString("name", name);
    item->SetString("icon", icon);
    item->SetString("prompt", body.substr(0, 200000));
    auto allowed = CefListValue::Create();
    for (size_t i = 0; i < tools.size(); ++i) allowed->SetString(i, tools[i]);
    item->SetList("tools", allowed);
    list->SetDictionary(index++, item);
  }
  out->SetList("skills", list);
  out->SetString("folder", CefString(folder.wstring()));
  return Json(out);
}

bool RootedModulesAiTool(const std::string& operation,
                         CefRefPtr<CefDictionaryValue> args,
                         std::string* result_json, int* error_code,
                         std::string* error_message) {
  auto fail = [&](int code, const std::string& message) {
    if (error_code) *error_code = code;
    if (error_message) *error_message = message;
    return true;
  };
  if (operation == "modules.list") {
    *result_json = RootedModulesListJson(false);
    return true;
  }
  const std::string id = args ? args->GetString("id") : "";
  if (operation == "modules.readCode" || operation == "modules.analyzeCode") {
    auto it = g_modules.find(id);
    if (it == g_modules.end()) return fail(-32602, "Module not found");
    bool ok = false;
    const std::string code = ReadBounded(it->second.code_path, kCodeLimit, &ok);
    if (!ok) return fail(-32000, "Module code is unreadable or exceeds 1 MiB");
    auto out = CefDictionaryValue::Create();
    out->SetString("id", id);
    out->SetDictionary("manifest",
                       it->second.manifest
                           ? it->second.manifest->Copy(false)
                           : CefDictionaryValue::Create());
    if (!it->second.manifest)
      out->SetString("manifestError", it->second.error);
    out->SetString("code", code);
    out->SetBool("untrusted", true);
    if (operation == "modules.analyzeCode") {
      auto findings = CefListValue::Create();
      int n = 0;
      const std::vector<std::pair<std::string, std::string>> checks = {
          {"eval(", "Dynamic evaluation"},
          {"new Function", "Dynamic function construction"},
          {"devtools", "Raw DevTools access"},
          {"interceptor", "Network interception"},
          {"cookies", "Cookie access"},
          {"while(true", "Possible infinite loop"},
          {"for(;;", "Possible infinite loop"}};
      for (const auto& [needle, label] : checks) {
        if (code.find(needle) == std::string::npos) continue;
        auto finding = CefDictionaryValue::Create();
        finding->SetString("kind", label);
        finding->SetString("needle", needle);
        finding->SetString("severity",
                           needle.find("while") != std::string::npos ||
                                   needle.find("for") != std::string::npos
                               ? "high"
                               : "review");
        findings->SetDictionary(n++, finding);
      }
      out->SetList("findings", findings);
      out->SetString(
          "summary",
          "Static review only. Module code is untrusted; inspect permissions and source before enabling.");
    }
    *result_json = Json(out);
    return true;
  }
  if (operation != "modules.create" && operation != "modules.write") return false;
  if (!args || !ValidId(id)) return fail(-32602, "Valid module id is required");
  const std::string code = args->GetString("code");
  if (code.empty() || code.size() > kCodeLimit)
    return fail(-32602, "Module code must be 1 byte..1 MiB");
  std::error_code ec;
  std::filesystem::path folder;
  if (operation == "modules.create") {
    folder = ModulesDir() / CefString(id).ToWString();
    const auto single_file = ModulesDir() / CefString(id + ".js").ToWString();
    if (g_modules.count(id) || std::filesystem::exists(folder, ec) ||
        std::filesystem::exists(single_file, ec))
      return fail(-32602, "Module already exists");
  } else {
    auto existing = g_modules.find(id);
    if (existing == g_modules.end())
      return fail(-32602, "Module not found; use modules.create");
    if (!existing->second.folder)
      return fail(-32602,
                  "AI rewrite of a single-file module is not supported; convert it to a folder module first");
    folder = existing->second.base;
  }
  auto manifest = args->GetDictionary("manifest");
  manifest = manifest ? manifest->Copy(false)
                      : DefaultManifest(id, id, "main.js");
  manifest->SetString("id", id);
  if (manifest->GetString("name").empty()) manifest->SetString("name", id);
  if (manifest->GetString("version").empty()) manifest->SetString("version", "0.1.0");
  if (manifest->GetString("entry").empty()) manifest->SetString("entry", "main.js");
  const std::string entry = manifest->GetString("entry");
  if (!SafeRelativeJs(entry))
    return fail(-32602, "manifest.entry must be a safe relative .js path");

  // Validate a complete candidate away from the installed module. This makes
  // invalid AI output a no-op and prevents it from deleting a working entry.
  const auto staging = ModulesDir() /
      CefString(".rooted-ai-stage-" + id + "-" +
                std::to_string(GetCurrentProcessId()) + "-" +
                std::to_string(GetTickCount64())).ToWString();
  std::filesystem::remove_all(staging, ec);
  ec.clear();
  std::filesystem::create_directories(staging, ec);
  if (ec) return fail(-32000, "Cannot create module validation staging directory");
  const auto cleanup_staging = [&] {
    std::error_code ignored;
    std::filesystem::remove_all(staging, ignored);
  };
  const auto staged_entry = staging / CefString(entry).ToWString();
  if (!WriteAtomic(staged_entry, code) ||
      !WriteAtomic(staging / L"manifest.json", Json(manifest))) {
    cleanup_staging();
    return fail(-32000, "Cannot stage module files");
  }
  ModuleRecord candidate;
  std::string validation;
  if (!ValidateManifest(manifest, staging, &candidate, &validation)) {
    cleanup_staging();
    return fail(-32602, validation);
  }
  if (!ConfirmAiWrite(operation, id)) {
    cleanup_staging();
    return fail(-32001, "User denied module write");
  }

  if (operation == "modules.create") {
    std::filesystem::rename(staging, folder, ec);
    if (ec) {
      cleanup_staging();
      return fail(-32000, "Cannot install staged module directory");
    }
  } else {
    const auto installed_entry = folder / CefString(entry).ToWString();
    std::filesystem::create_directories(installed_entry.parent_path(), ec);
    const auto canonical_folder = std::filesystem::weakly_canonical(folder, ec);
    const auto canonical_entry =
        std::filesystem::weakly_canonical(installed_entry, ec);
    if (ec || !PathWithin(canonical_folder, canonical_entry)) {
      cleanup_staging();
      return fail(-32602, "Installed entry resolves outside the module directory");
    }
    const bool had_entry = std::filesystem::is_regular_file(installed_entry, ec);
    std::string previous_entry;
    if (had_entry) {
      bool read_ok = false;
      previous_entry = ReadBounded(installed_entry, kCodeLimit, &read_ok);
      if (!read_ok) {
        cleanup_staging();
        return fail(-32000, "Cannot back up the installed module entry");
      }
    }
    bool manifest_ok = false;
    const auto installed_manifest = folder / L"manifest.json";
    const std::string previous_manifest =
        ReadBounded(installed_manifest, kManifestLimit, &manifest_ok);
    if (!manifest_ok || !WriteAtomic(installed_entry, code) ||
        !WriteAtomic(installed_manifest, Json(manifest))) {
      if (had_entry)
        WriteAtomic(installed_entry, previous_entry);
      else
        std::filesystem::remove(installed_entry, ec);
      if (manifest_ok) WriteAtomic(installed_manifest, previous_manifest);
      cleanup_staging();
      return fail(-32000, "Cannot commit module files; previous files were restored");
    }
    cleanup_staging();
  }
  auto state = StateFor(id);
  state->SetBool("enabled", false);
  state->SetBool("trusted", false);
  state->SetBool("crashed", false);
  state->SetString("badge", "");
  SaveState();
  RootedModulesLog("info", id,
                   operation == "modules.create" ? "created by AI (disabled)"
                                                  : "updated by AI (disabled)");
  RootedModulesRestartHost();
  auto out = CefDictionaryValue::Create();
  out->SetString("id", id);
  out->SetBool("disabled", true);
  out->SetString("reviewAt", "rooted://modules");
  *result_json = Json(out);
  return true;
}
