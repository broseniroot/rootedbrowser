#include "storage.h"
#include "ui_profile.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <filesystem>
#include <wincrypt.h>
#include <bcrypt.h>
#include <ctime>
#include <cstring>
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")
#include <map>
#include <set>
#include <tuple>
#include <vector>

#include "include/cef_parser.h"
#include "shields.h"
#if defined(ROOTED_HAS_CODEC_HOST)
#include "codec_bridge.h"
#endif

namespace {

struct Visit {
  std::string title;
  std::string fav;           // icon URL, may be empty
  long long last_visit = 0;  // epoch seconds
  int visit_count = 0;
};

struct DownloadRec {
  int id = 0;
  std::string name;
  std::string path;
  long long at = 0;
  std::string status = "completed";
  long long received = 0;
  long long total = 0;
  std::string reason;  // interrupted only: network/server/expired/detached/...
  std::string url;     // original http(s) address for «Повторить» from scratch
};

struct G {
  bool loaded = false;
  std::wstring dir;
  std::vector<DownloadRec> downloads;
  std::map<std::string, std::string> settings;  // "search", "showBar", ...
  std::map<std::string, Visit> history;              // url -> visit
  // (url, title, fav)
  std::vector<std::tuple<std::string, std::string, std::string>> bookmarks;
};

G& g() {
  static G store;
  return store;
}

std::string EscapeJson(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (const unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out;
}

std::string GetStr(const CefRefPtr<CefDictionaryValue>& dict, const char* key) {
  return dict ? dict->GetString(key).ToString() : std::string();
}

// CEF stores JSON integers as VTYPE_INT (int32) and only falls back to
// VTYPE_DOUBLE for values that do not fit. GetDouble() does not convert
// across types and silently returns 0 on a mismatch — that zeroed every
// stored timestamp, which the "heal" below then rewrote to "now", wiping
// all history dates on the next save. Read by actual type instead.
long long ReadEpoch(const CefRefPtr<CefDictionaryValue>& dict,
                    const char* key) {
  if (!dict) {
    return 0;
  }
  switch (dict->GetType(key)) {
    case VTYPE_INT:
      return static_cast<long long>(dict->GetInt(key));
    case VTYPE_DOUBLE:
      return static_cast<long long>(dict->GetDouble(key));
    default:
      return 0;
  }
}

std::string LowerAscii(std::string s) {
  for (char& c : s) {
    c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
  }
  return s;
}

bool Matches(const std::string& hay, const std::string& needle) {
  if (needle.empty()) return true;
  return LowerAscii(hay).find(LowerAscii(needle)) != std::string::npos;
}

void LoadIfEmpty() {
  G& st = g();
  if (st.loaded) {
    return;
  }
  // Not before SetDataDir(): a read during CefInitialize (OnContextInitialized,
  // child process launch) must not mark the store as loaded while empty,
  // otherwise the next save overwrites history/bookmarks/settings on disk.
  if (st.dir.empty()) {
    return;
  }
  st.loaded = true;
  // History.
  {
    std::ifstream f(st.dir + L"\\history.json", std::ios::binary);
    if (f) {
      std::string data((std::istreambuf_iterator<char>(f)),
                       std::istreambuf_iterator<char>());
      CefRefPtr<CefValue> v = CefParseJSON(data, JSON_PARSER_RFC);
      CefRefPtr<CefListValue> list =
          v && v->GetType() == VTYPE_DICTIONARY
              ? v->GetDictionary()->GetList("visits") : nullptr;
      for (size_t i = 0; list && i < list->GetSize(); ++i) {
        CefRefPtr<CefDictionaryValue> d = list->GetDictionary(i);
        if (!d) continue;
        Visit visit;
        visit.title = GetStr(d, "t");
        visit.fav = GetStr(d, "f");
        visit.last_visit = ReadEpoch(d, "at");
        // Heal zero/missing stamps from earlier builds so day grouping works.
        if (visit.last_visit < 100000000) {
          visit.last_visit = static_cast<long long>(::time(nullptr));
        }
        visit.visit_count = static_cast<int>(d->GetInt("n"));
        st.history[GetStr(d, "u")] = visit;
      }
    }
  }
  // Downloads.
  {
    std::ifstream f(st.dir + L"\\downloads.json", std::ios::binary);
    if (f) {
      std::string data((std::istreambuf_iterator<char>(f)),
                       std::istreambuf_iterator<char>());
      CefRefPtr<CefValue> v = CefParseJSON(data, JSON_PARSER_RFC);
      CefRefPtr<CefListValue> list =
          v && v->GetType() == VTYPE_DICTIONARY
              ? v->GetDictionary()->GetList("downloads") : nullptr;
      for (size_t i = 0; list && i < list->GetSize(); ++i) {
        CefRefPtr<CefDictionaryValue> d = list->GetDictionary(i);
        if (!d) continue;
        DownloadRec rec;
        rec.id = static_cast<int>(d->GetInt("id"));
        rec.name = GetStr(d, "name");
        rec.path = GetStr(d, "path");
        rec.at = ReadEpoch(d, "at");
        rec.status = GetStr(d, "status"); if(rec.status.empty()) rec.status="completed";
        rec.reason = rec.status=="interrupted" ? GetStr(d, "reason") : std::string();
        // The process ended before the download did (crash, kill, exit deadline).
        if(rec.status=="progress"||rec.status=="paused"||rec.status=="start"){rec.status="interrupted";rec.reason="restart";}
        rec.received = ReadEpoch(d, "received"); rec.total = ReadEpoch(d, "total");
        rec.url = GetStr(d, "url");
        st.downloads.push_back(rec);
      }
    }
  }
  // Settings.
  {
    std::ifstream f(st.dir + L"\\settings.json", std::ios::binary);
    if (f) {
      std::string data((std::istreambuf_iterator<char>(f)),
                       std::istreambuf_iterator<char>());
      CefRefPtr<CefValue> v = CefParseJSON(data, JSON_PARSER_RFC);
      CefRefPtr<CefDictionaryValue> d =
          v && v->GetType() == VTYPE_DICTIONARY ? v->GetDictionary() : nullptr;
      if (d) {
        CefDictionaryValue::KeyList keys; d->GetKeys(keys);
        for(const auto& key:keys) if(d->GetType(key)==VTYPE_STRING)
          st.settings[key.ToString()] = d->GetString(key).ToString();
      }
    }
  }
  // Bookmarks.
  {
    std::ifstream f(st.dir + L"\\bookmarks.json", std::ios::binary);
    if (f) {
      std::string data((std::istreambuf_iterator<char>(f)),
                       std::istreambuf_iterator<char>());
      CefRefPtr<CefValue> v = CefParseJSON(data, JSON_PARSER_RFC);
      CefRefPtr<CefListValue> list =
          v && v->GetType() == VTYPE_DICTIONARY
              ? v->GetDictionary()->GetList("bookmarks") : nullptr;
      for (size_t i = 0; list && i < list->GetSize(); ++i) {
        CefRefPtr<CefDictionaryValue> d = list->GetDictionary(i);
        if (!d) continue;
        st.bookmarks.emplace_back(GetStr(d, "u"), GetStr(d, "t"),
                                  GetStr(d, "f"));
      }
    }
  }
}

void SaveHistory() {
  const G& st = g();
  if (st.dir.empty() || !st.loaded) return;
  std::string json = "{\"visits\":[";
  bool first = true;
  for (const auto& [url, visit] : st.history) {
    if (!first) json += ",";
    first = false;
    json += "{\"u\":\"" + EscapeJson(url) + "\",\"t\":\"" +
            EscapeJson(visit.title) + "\",\"f\":\"" +
            EscapeJson(visit.fav) + "\",\"at\":" +
            std::to_string(visit.last_visit) + ",\"n\":" +
            std::to_string(visit.visit_count) + "}";
  }
  json += "]}";
  std::ofstream f(st.dir + L"\\history.json",
                  std::ios::binary | std::ios::trunc);
  if (f) f << json;
}

void SaveBookmarks() {
  const G& st = g();
  if (st.dir.empty() || !st.loaded) return;
  std::string json = "{\"bookmarks\":[";
  bool first = true;
  for (const auto& [url, title, fav] : st.bookmarks) {
    if (!first) json += ",";
    first = false;
    json += "{\"u\":\"" + EscapeJson(url) + "\",\"t\":\"" +
            EscapeJson(title) + "\",\"f\":\"" +
            EscapeJson(fav) + "\"}";
  }
  json += "]}";
  std::ofstream f(st.dir + L"\\bookmarks.json",
                  std::ios::binary | std::ios::trunc);
  if (f) f << json;
}

void SaveSettings() {
  const G& st=g();if(st.dir.empty()||!st.loaded)return;
  auto d=CefDictionaryValue::Create();for(const auto& pair:st.settings)d->SetString(pair.first,pair.second);
  auto v=CefValue::Create();v->SetDictionary(d);std::string json=CefWriteJSON(v,JSON_WRITER_DEFAULT);
  auto path=st.dir+L"\\settings.json";std::ofstream f(path+L".tmp",std::ios::binary|std::ios::trunc);if(!f)return;f<<json;f.flush();bool ok=static_cast<bool>(f);f.close();if(ok)MoveFileExW((path+L".tmp").c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
}

bool WebUrl(const std::string& url) {
  return !url.empty() && url.rfind("rooted://", 0) != 0 &&
         url.rfind("data:", 0) != 0;
}

}  // namespace

void RootedStorage::SetDataDir(const std::wstring& dir) {
  g().dir = dir;
  if (!dir.empty()) {
    // Load right away so the omnibox star is accurate from the first paint.
    LoadIfEmpty();
  }
}

void RootedStorage::AddVisit(const std::string& url, const std::string& title,
                             const std::string& fav) {
  if (!WebUrl(url)) {
    return;
  }
  LoadIfEmpty();
  Visit& visit = g().history[url];
  visit.title = title.empty() ? visit.title : title;
  visit.fav = fav.empty() ? visit.fav : fav;
  visit.last_visit = static_cast<long long>(::time(nullptr));
  visit.visit_count += 1;
  SaveHistory();
}

void RootedStorage::UpdateVisitFav(const std::string& url,
                                   const std::string& fav) {
  if (fav.empty()) {
    return;
  }
  LoadIfEmpty();
  bool changed=false;
  for(auto& b:g().bookmarks) if(std::get<0>(b)==url && std::get<2>(b)!=fav) { std::get<2>(b)=fav; changed=true; }
  if(changed) SaveBookmarks();
  auto it = g().history.find(url);
  if (it != g().history.end() && it->second.fav != fav) {
    it->second.fav = fav;
    SaveHistory();
  }
}

void RootedStorage::ClearHistory() {
  LoadIfEmpty();
  g().history.clear();
  SaveHistory();
}

void RootedStorage::RemoveVisit(const std::string& url) {
  LoadIfEmpty();
  if (g().history.erase(url) > 0) {
    SaveHistory();
  }
}

void RootedStorage::UpdateVisitMeta(const std::string& url,
                                    const std::string& title,
                                    const std::string& fav) {
  LoadIfEmpty();
  auto it = g().history.find(url);
  if (it == g().history.end()) {
    return;
  }
  const std::string new_title = title.empty() ? it->second.title : title;
  const std::string new_fav = fav.empty() ? it->second.fav : fav;
  if (new_title != it->second.title || new_fav != it->second.fav) {
    it->second.title = new_title;
    it->second.fav = new_fav;
    SaveHistory();
  }
}

bool RootedStorage::MergeImportedVisit(const std::string&url,const std::string&title,int count,long long at){
  if(!WebUrl(url)||count<1)return false;LoadIfEmpty();Visit&v=g().history[url];v.title=title.empty()?v.title:title;v.visit_count=(std::max)(v.visit_count,count);v.last_visit=(std::max)(v.last_visit,at);SaveHistory();return true;
}
bool RootedStorage::AddImportedBookmark(const std::string&url,const std::string&title){if(!WebUrl(url))return false;LoadIfEmpty();for(const auto&b:g().bookmarks)if(std::get<0>(b)==url)return false;g().bookmarks.emplace_back(url,title.empty()?url:title,"");SaveBookmarks();return true;}
namespace {
constexpr size_t kPasswordFileLimit = 64 * 1024 * 1024;
constexpr size_t kPasswordCountLimit = 100000;

struct PasswordBuffer {
  std::string text;
  ~PasswordBuffer() { if (!text.empty()) SecureZeroMemory(text.data(), text.size()); }
};

bool PasswordError(std::string* error, const char* message) {
  if (error) *error = message;
  return false;
}

std::string PasswordId() {
  unsigned char bytes[16];
  if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
    return {};
  static const char hex[] = "0123456789abcdef";
  std::string id;
  for (unsigned char b : bytes) { id += hex[b >> 4]; id += hex[b & 15]; }
  return id;
}

bool PasswordIdValid(const std::string& id) {
  return id.size() == 32 && id.find_first_not_of("0123456789abcdef") == std::string::npos;
}

// Also serializes independent browser processes sharing the profile. No cached
// plaintext means every merge starts from the latest successfully committed file.
class PasswordTransaction {
 public:
  explicit PasswordTransaction(std::string* error) : error_(error) {
    if (g().dir.empty()) { PasswordError(error_, "Password profile is unavailable."); return; }
    path_ = g().dir + L"\\passwords.dpapi";
    lock_ = CreateFileW((path_ + L".lock").c_str(), GENERIC_READ | GENERIC_WRITE,
                        0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
    if (lock_ == INVALID_HANDLE_VALUE) PasswordError(error_, "Password vault is busy or inaccessible.");
  }
  ~PasswordTransaction() {
    // CEF/DPAPI may have made internal copies; erase the buffers we own and do
    // not keep a plaintext cache across requests.
    if (rows_) for (size_t i = 0; i < rows_->GetSize(); ++i) {
      auto row = rows_->GetDictionary(i);
      if (row) row->SetString("password", "");
    }
    if (lock_ != INVALID_HANDLE_VALUE) CloseHandle(lock_);
  }
  bool Load() {
    if (lock_ == INVALID_HANDLE_VALUE) return false;
    HANDLE file = CreateFileW(path_.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
      if (GetLastError() != ERROR_FILE_NOT_FOUND)
        return PasswordError(error_, "Cannot read password vault; it has not been changed.");
      root_ = CefDictionaryValue::Create();
      root_->SetInt("version", 1);
      rows_ = CefListValue::Create();
      root_->SetList("credentials", rows_);
      return true;
    }
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart > 0 &&
              size.QuadPart <= static_cast<LONGLONG>(kPasswordFileLimit);
    std::string encrypted;
    if (ok) {
      encrypted.resize(static_cast<size_t>(size.QuadPart));
      DWORD got = 0;
      ok = ReadFile(file, encrypted.data(), static_cast<DWORD>(encrypted.size()), &got, nullptr) &&
           got == encrypted.size();
    }
    CloseHandle(file);
    if (!ok) return PasswordError(error_, "Password vault is unreadable or too large; it has not been changed.");
    DATA_BLOB in{static_cast<DWORD>(encrypted.size()), reinterpret_cast<BYTE*>(encrypted.data())}, plain{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain))
      return PasswordError(error_, "Windows could not unlock this password vault; it has not been changed.");
    PasswordBuffer json;
    json.text.assign(reinterpret_cast<char*>(plain.pbData), plain.cbData);
    SecureZeroMemory(plain.pbData, plain.cbData);
    LocalFree(plain.pbData);
    auto value = CefParseJSON(json.text, JSON_PARSER_RFC);
    root_ = value && value->GetType() == VTYPE_DICTIONARY ? value->GetDictionary()->Copy(false) : nullptr;
    if (!root_) return PasswordError(error_, "Password vault is malformed; it has not been changed.");
    legacy_ = !root_->HasKey("version") && root_->GetType("passwords") == VTYPE_LIST;
    if (!legacy_ && (root_->GetType("version") != VTYPE_INT || root_->GetInt("version") != 1))
      return PasswordError(error_, "Unsupported password vault version; it has not been changed.");
    rows_ = root_->GetList(legacy_ ? "passwords" : "credentials");
    if (!rows_ || rows_->GetSize() > kPasswordCountLimit)
      return PasswordError(error_, "Invalid password vault records; it has not been changed.");
    std::set<std::string> ids;
    for (size_t i = 0; i < rows_->GetSize(); ++i) {
      auto row = rows_->GetDictionary(i);
      if (!ValidImportedRow(row))
        return PasswordError(error_, "A password record is malformed; no records have been discarded.");
      if (legacy_) {
        const auto id = PasswordId(), revision = PasswordId();
        if (id.empty() || revision.empty()) return PasswordError(error_, "Windows random generator failed.");
        // Copy unknown fields as well. HTTP/invalid origins remain manageable,
        // but cannot be filled unless explicitly edited to an HTTPS site.
        row->SetString("id", id);
        row->SetString("revision", revision);
        row->SetDouble("created", static_cast<double>(::time(nullptr)));
        row->SetDouble("updated", static_cast<double>(::time(nullptr)));
      }
      const std::string id = row->GetString("id"), rev = row->GetString("revision");
      if (!PasswordIdValid(id) || !PasswordIdValid(rev) || !ids.insert(id).second)
        return PasswordError(error_, "Invalid password record identity; the vault has not been changed.");
    }
    if (legacy_) {
      // Keep the exact original DPAPI bytes in an encrypted recovery backup.
      // A failed backup or commit aborts migration without replacing the source.
      const auto suffix = PasswordId();
      if (suffix.empty() || !CopyFileW(path_.c_str(),
          (path_ + L".imported-" + CefString(suffix).ToWString() + L".bak").c_str(), TRUE))
        return PasswordError(error_, "Could not preserve the imported vault; migration was not committed.");
      root_->SetInt("version", 1);
      auto upgraded = rows_->Copy();
      root_->Remove("passwords");
      root_->SetList("credentials", upgraded);
      rows_ = root_->GetList("credentials");
      if (!Commit()) return false;
      legacy_ = false;
    }
    return true;
  }
  static bool ValidImportedRow(CefRefPtr<CefDictionaryValue> row) {
    return row && row->GetType("url") == VTYPE_STRING &&
           row->GetType("username") == VTYPE_STRING && row->GetType("password") == VTYPE_STRING;
  }
  bool Commit() {
    auto value = CefValue::Create();
    value->SetDictionary(root_->Copy(false));
    PasswordBuffer json;
    json.text = CefWriteJSON(value, JSON_WRITER_DEFAULT);
    if (json.text.empty() || json.text.size() > kPasswordFileLimit - 4096)
      return PasswordError(error_, "Password vault is too large to save safely.");
    DATA_BLOB in{static_cast<DWORD>(json.text.size()), reinterpret_cast<BYTE*>(json.text.data())}, out{};
    if (!CryptProtectData(&in, L"ROOTED password vault v1", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out))
      return PasswordError(error_, "Windows could not encrypt the password vault.");
    const auto suffix = PasswordId();
    const std::wstring temp = path_ + L"." + CefString(suffix).ToWString() + L".tmp";
    HANDLE file = suffix.empty() ? INVALID_HANDLE_VALUE : CreateFileW(temp.c_str(), GENERIC_WRITE,
        0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_HIDDEN, nullptr);
    bool ok = file != INVALID_HANDLE_VALUE;
    if (ok) {
      DWORD written = 0;
      ok = WriteFile(file, out.pbData, out.cbData, &written, nullptr) && written == out.cbData;
      if (ok) ok = FlushFileBuffers(file) != FALSE;
      if (!CloseHandle(file)) ok = false;
    }
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    if (ok) {
      const DWORD attrs = GetFileAttributesW(path_.c_str());
      if (attrs != INVALID_FILE_ATTRIBUTES)
        ok = ReplaceFileW(path_.c_str(), temp.c_str(), nullptr, 0, nullptr, nullptr) != FALSE;
      else if (GetLastError() == ERROR_FILE_NOT_FOUND)
        ok = MoveFileExW(temp.c_str(), path_.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE;
      else ok = false;
    }
    if (!ok) {
      if (file != INVALID_HANDLE_VALUE) DeleteFileW(temp.c_str());
      return PasswordError(error_, "Could not commit the encrypted vault; existing passwords were not replaced.");
    }
    return true;
  }
  CefRefPtr<CefListValue> rows() { return rows_; }
  CefRefPtr<CefDictionaryValue> Find(const std::string& id, size_t* index = nullptr) {
    for (size_t i = 0; i < rows_->GetSize(); ++i) {
      auto row = rows_->GetDictionary(i);
      if (row->GetString("id") == id) { if (index) *index = i; return row; }
    }
    PasswordError(error_, "This password no longer exists. Refresh the list.");
    return nullptr;
  }
 private:
  HANDLE lock_ = INVALID_HANDLE_VALUE;
  std::wstring path_;
  std::string* error_;
  bool legacy_ = false;
  CefRefPtr<CefDictionaryValue> root_;
  CefRefPtr<CefListValue> rows_;
};

void ReadPasswordMetadata(CefRefPtr<CefDictionaryValue> row, RootedStorage::PasswordMetadata* out) {
  out->id = row->GetString("id");
  out->url = row->GetString("url");
  out->username = row->GetString("username");
  out->revision = row->GetString("revision");
  out->origin = RootedStorage::PasswordOrigin(out->url);
  out->created = ReadEpoch(row, "created");
  out->updated = ReadEpoch(row, "updated");
}
}  // namespace

std::string RootedStorage::PasswordOrigin(const std::string& url) {
  if (url.empty() || url.size() > 16384 || url.find('\\') != std::string::npos) return {};
  for (unsigned char c : url) if (c <= 0x20 || c == 0x7f) return {};
  const auto authority = url.find("://");
  if (authority == std::string::npos) return {};
  const auto end = url.find_first_of("/?#", authority + 3);
  if (url.substr(authority + 3, end == std::string::npos ? end : end - authority - 3).find('@') != std::string::npos) return {};
  CefURLParts parts;
  if (!CefParseURL(url, parts) ||
      (CefString(&parts.scheme) != "https" && CefString(&parts.scheme) != "http") ||
      !CefString(&parts.username).empty() || !CefString(&parts.password).empty()) return {};
  std::string host = CefString(&parts.host).ToString(), port = CefString(&parts.port).ToString();
  if (host.empty()) return {};
  // CEF canonicalizes IDNs and IPv6; keep bracketed IPv6 literals intact.
  host = LowerAscii(host);
  if (host.find(':') != std::string::npos && host.front() != '[') host = "[" + host + "]";
  const std::string scheme = CefString(&parts.scheme);
  const std::string default_port = scheme == "https" ? "443" : "80";
  // HTTP and HTTPS are distinct vault origins. Never downgrade an HTTPS login.
  return scheme + "://" + host + (port.empty() || port == default_port ? "" : ":" + port);
}

bool RootedStorage::StoreImportedPasswords(const std::string& json) {
  if (json.size() > kPasswordFileLimit) return false;
  auto value = CefParseJSON(json, JSON_PARSER_RFC);
  auto incoming = value && value->GetType() == VTYPE_DICTIONARY ? value->GetDictionary()->GetList("passwords") : nullptr;
  if (!incoming || incoming->GetSize() > kPasswordCountLimit) return false;
  for (size_t i = 0; i < incoming->GetSize(); ++i)
    if (!PasswordTransaction::ValidImportedRow(incoming->GetDictionary(i))) return false;
  std::string error;
  PasswordTransaction tx(&error);
  if (!tx.Load()) return false;
  bool changed = false;
  for (size_t i = 0; i < incoming->GetSize(); ++i) {
    auto row = incoming->GetDictionary(i);
    bool duplicate = false;
    for (size_t j = 0; j < tx.rows()->GetSize(); ++j) {
      auto old = tx.rows()->GetDictionary(j);
      PasswordBuffer a, b;
      a.text = old->GetString("password"); b.text = row->GetString("password");
      if (old->GetString("url") == row->GetString("url") &&
          old->GetString("username") == row->GetString("username") && a.text == b.text) {
        duplicate = true; break;
      }
    }
    if (duplicate) continue;
    if (tx.rows()->GetSize() >= kPasswordCountLimit) return false;
    auto copy = row->Copy(false);
    const auto id = PasswordId(), revision = PasswordId();
    if (id.empty() || revision.empty()) return false;
    copy->SetString("id", id);
    copy->SetString("revision", revision);
    copy->SetDouble("created", static_cast<double>(::time(nullptr)));
    copy->SetDouble("updated", static_cast<double>(::time(nullptr)));
    tx.rows()->SetDictionary(tx.rows()->GetSize(), copy);
    changed = true;
  }
  const bool ok = !changed || tx.Commit();
  for (size_t i = 0; i < incoming->GetSize(); ++i) incoming->GetDictionary(i)->SetString("password", "");
  return ok;
}

bool RootedStorage::PasswordsJson(const std::string& query, const std::string& origin,
                                  std::string* json, std::string* error) {
  PasswordTransaction tx(error);
  if (!tx.Load()) return false;
  auto list = CefListValue::Create();
  for (size_t i = 0; i < tx.rows()->GetSize(); ++i) {
    auto row = tx.rows()->GetDictionary(i);
    PasswordMetadata meta;
    ReadPasswordMetadata(row, &meta);
    if ((!origin.empty() && meta.origin != origin) || !Matches(meta.url + " " + meta.username, query)) continue;
    // Explicit allowlist. Never serialize the stored dictionary or its password.
    auto item = CefDictionaryValue::Create();
    item->SetString("id", meta.id); item->SetString("url", meta.url);
    item->SetString("origin", meta.origin); item->SetString("username", meta.username);
    item->SetString("revision", meta.revision);
    item->SetDouble("created", static_cast<double>(meta.created));
    item->SetDouble("updated", static_cast<double>(meta.updated));
    item->SetBool("fillable", !meta.origin.empty());
    list->SetDictionary(list->GetSize(), item);
  }
  auto result = CefDictionaryValue::Create(); result->SetList("credentials", list);
  auto value = CefValue::Create(); value->SetDictionary(result);
  *json = CefWriteJSON(value, JSON_WRITER_DEFAULT);
  return true;
}

bool RootedStorage::PasswordMetadataById(const std::string& id, PasswordMetadata* out, std::string* error) {
  PasswordTransaction tx(error);
  if (!tx.Load()) return false;
  auto row = tx.Find(id);
  if (!row) return false;
  ReadPasswordMetadata(row, out);
  return true;
}

bool RootedStorage::PasswordSecret(const std::string& id, const std::string& revision,
                                  std::string* secret, std::string* error) {
  PasswordTransaction tx(error);
  if (!tx.Load()) return false;
  auto row = tx.Find(id);
  if (!row) return false;
  if (row->GetString("revision") != revision)
    return PasswordError(error, "This password changed. Refresh and try again.");
  *secret = row->GetString("password");
  return true;
}

bool RootedStorage::SavePassword(const std::string& id, const std::string& revision,
                                const std::string& url, const std::string& username,
                                const std::string* password, std::string* saved_id, std::string* error) {
  if (url.size() > 16384 || username.size() > 16384 ||
      (password && (password->size() > 1024 * 1024 || password->find('\0') != std::string::npos)))
    return PasswordError(error, "A credential field is too large or contains an unsupported null character.");
  PasswordTransaction tx(error);
  if (!tx.Load()) return false;
  auto row = id.empty() ? CefDictionaryValue::Create() : tx.Find(id);
  if (!row) return false;
  if (!id.empty() && row->GetString("revision") != revision)
    return PasswordError(error, "This password changed. Refresh before editing.");
  // Retain existing unsupported imported URLs when only editing other fields.
  if (PasswordOrigin(url).empty() && (id.empty() || row->GetString("url") != url))
    return PasswordError(error, "Enter an HTTPS site without embedded user information.");
  if (id.empty() && (!password || password->empty())) return PasswordError(error, "Enter a password.");
  if (id.empty() && tx.rows()->GetSize() >= kPasswordCountLimit) return PasswordError(error, "Password vault is full.");
  const auto new_revision = PasswordId();
  const auto new_id = id.empty() ? PasswordId() : id;
  if (new_id.empty() || new_revision.empty()) return PasswordError(error, "Windows random generator failed.");
  row->SetString("id", new_id); row->SetString("revision", new_revision);
  row->SetString("url", url); row->SetString("username", username);
  if (password) row->SetString("password", *password);
  row->SetDouble("updated", static_cast<double>(::time(nullptr)));
  if (id.empty()) {
    row->SetDouble("created", static_cast<double>(::time(nullptr)));
    tx.rows()->SetDictionary(tx.rows()->GetSize(), row);
  }
  if (!tx.Commit()) return false;
  if (saved_id) *saved_id = new_id;
  return true;
}

bool RootedStorage::RemovePassword(const std::string& id, const std::string& revision, std::string* error) {
  PasswordTransaction tx(error);
  if (!tx.Load()) return false;
  size_t index = 0;
  auto row = tx.Find(id, &index);
  if (!row) return false;
  if (row->GetString("revision") != revision)
    return PasswordError(error, "This password changed. Refresh before removing it.");
  tx.rows()->Remove(index);
  return tx.Commit();
}

bool RootedStorage::IsBookmarked(const std::string& url) {
  LoadIfEmpty();
  for (const auto& b : g().bookmarks) {
    if (std::get<0>(b) == url) return true;
  }
  return false;
}

bool RootedStorage::RemoveBookmark(const std::string& url) {
  LoadIfEmpty();auto& items=g().bookmarks;const auto before=items.size();
  items.erase(std::remove_if(items.begin(),items.end(),[&](const auto& item){return std::get<0>(item)==url;}),items.end());
  if(items.size()==before)return false;SaveBookmarks();return true;
}

bool RootedStorage::ToggleBookmark(const std::string& url,
                                   const std::string& title,
                                   const std::string& fav) {
  if (!WebUrl(url)) {
    return false;
  }
  LoadIfEmpty();
  G& st = g();
  for (auto it = st.bookmarks.begin(); it != st.bookmarks.end(); ++it) {
    if (std::get<0>(*it) == url) {
      st.bookmarks.erase(it);
      SaveBookmarks();
      return false;
    }
  }
  st.bookmarks.emplace_back(url, title, fav);
  SaveBookmarks();
  return true;
}

std::string RootedStorage::OmniboxSourcesJson() {
  LoadIfEmpty();
  std::vector<std::pair<std::string,const Visit*>> visits;
  visits.reserve(g().history.size());
  for(const auto& [url,v]:g().history) if(!url.empty() && url.size()<=8192)visits.push_back({url,&v});
  // Snapshot once per editing session, never parse a profile on every keypress.
  std::sort(visits.begin(),visits.end(),[](const auto& a,const auto& b){
    if(a.second->last_visit!=b.second->last_visit)return a.second->last_visit>b.second->last_visit;
    return a.first<b.first;
  });
  std::string json="{\"history\":[";size_t count=0;bool truncated=false;
  for(const auto& [url,v]:visits){
    if(count>=20000 || json.size()>6*1024*1024){truncated=true;break;}
    if(count++)json+=",";
    json+="{\"u\":\""+EscapeJson(url)+"\",\"t\":\""+EscapeJson(v->title.size()<=2048?v->title:std::string())+"\",\"n\":"+std::to_string(v->visit_count)+",\"at\":"+std::to_string(v->last_visit)+"}";
  }
  json+="],\"bookmarks\":[";count=0;
  for(const auto& [url,title,fav]:g().bookmarks){
    if(url.empty() || url.size()>8192)continue;
    if(count>=10000 || json.size()>8*1024*1024){truncated=true;break;}
    if(count++)json+=",";
    json+="{\"u\":\""+EscapeJson(url)+"\",\"t\":\""+EscapeJson(title.size()<=2048?title:std::string())+"\"}";
  }
  return json+"],\"truncated\":"+(truncated?"true":"false")+"}";
}

std::string RootedStorage::HistoryJson(const std::string& query, size_t limit) {
  LoadIfEmpty();
  std::vector<const std::map<std::string, Visit>::value_type*> rows;
  for (const auto& kv : g().history) {
    if (Matches(kv.first + " " + kv.second.title, query)) {
      rows.push_back(&kv);
    }
  }
  std::sort(rows.begin(), rows.end(),
            [](const auto* a, const auto* b) {
              return a->second.last_visit > b->second.last_visit;
            });
  if (rows.size() > limit) {
    rows.resize(limit);
  }
  std::string json = "{\"v\":[";
  bool first = true;
  for (const auto* row : rows) {
    if (!first) json += ",";
    first = false;
    json += "{\"u\":\"" + EscapeJson(row->first) + "\",\"t\":\"" +
            EscapeJson(row->second.title) + "\",\"f\":\"" + EscapeJson(row->second.fav) + "\",\"at\":" +
            std::to_string(row->second.last_visit) + ",\"n\":" +
            std::to_string(row->second.visit_count) + "}";
  }
  json += "]}";
  return json;
}

namespace {
std::string CachedBookmarkIcon(const std::string& url,const std::string& current){
  if(current.rfind("data:image/",0)==0)return current;
  auto exact=g().history.find(url);if(exact!=g().history.end()&&exact->second.fav.rfind("data:image/",0)==0)return exact->second.fav;
  auto origin=[](const std::string& u){auto scheme=u.find("://");return scheme==std::string::npos?std::string():u.substr(0,u.find('/',scheme+3));};auto host=origin(url);
  if(!host.empty())for(const auto& entry:g().history)if(origin(entry.first)==host&&entry.second.fav.rfind("data:image/",0)==0)return entry.second.fav;
  return current;
}
}
std::string RootedStorage::HistoryTitle(const std::string& url) {
  LoadIfEmpty();
  const auto it = g().history.find(url);
  return it == g().history.end() ? std::string() : it->second.title;
}
std::string RootedStorage::CachedFavicon(const std::string& url) {
  LoadIfEmpty();
  const auto cached = CachedBookmarkIcon(url, "");
  if (!cached.empty()) return cached;
  for (const auto& [saved, title, fav] : g().bookmarks)
    if (saved == url && fav.rfind("data:image/", 0) == 0) return fav;
  return "";
}

std::string RootedStorage::BookmarksJson(const std::string& query) {
  LoadIfEmpty();
  std::string json = "{\"b\":[";
  bool first = true;
  for (const auto& [url, title, fav] : g().bookmarks) {
    if (!Matches(url + " " + title, query)) {
      continue;
    }
    if (!first) json += ",";
    first = false;
    json += "{\"u\":\"" + EscapeJson(url) + "\",\"t\":\"" +
            EscapeJson(title) + "\",\"f\":\"" +
            EscapeJson(CachedBookmarkIcon(url,fav)) + "\"}";
  }
  json += "]}";
  return json;
}

std::string RootedStorage::BookmarksArrayJson() {
  LoadIfEmpty();
  std::string json = "[";
  bool first = true;
  for (const auto& [url, title, fav] : g().bookmarks) {
    if (!first) json += ",";
    first = false;
    json += "{\"u\":\"" + EscapeJson(url) + "\",\"t\":\"" +
            EscapeJson(title) + "\",\"f\":\"" +
            EscapeJson(CachedBookmarkIcon(url,fav)) + "\"}";
  }
  json += "]";
  return json;
}

std::string RootedStorage::NewtabJson(size_t top_limit) {
  LoadIfEmpty();
  const G& st = g();
  // Sort by visits desc, recency as tiebreak; exclude internal pages.
  std::vector<const std::pair<const std::string, Visit>*> rows;
  for (const auto& kv : st.history) {
    if (WebUrl(kv.first)) {
      rows.push_back(&kv);
    }
  }
  std::sort(rows.begin(), rows.end(),
            [](const auto* a, const auto* b) {
              if (a->second.visit_count != b->second.visit_count) {
                return a->second.visit_count > b->second.visit_count;
              }
              return a->second.last_visit > b->second.last_visit;
            });
  if (rows.size() > top_limit) {
    rows.resize(top_limit);
  }
  std::string json = "{\"top\":[";
  bool first = true;
  for (const auto* row : rows) {
    if (!first) json += ",";
    first = false;
    json += "{\"u\":\"" + EscapeJson(row->first) + "\",\"t\":\"" +
            EscapeJson(row->second.title) + "\",\"f\":\"" +
            EscapeJson(row->second.fav) + "\",\"n\":" +
            std::to_string(row->second.visit_count) + "}";
  }
  json += "],\"stats\":{\"sites\":" + std::to_string(st.history.size()) +
          ",\"bookmarks\":" + std::to_string(st.bookmarks.size()) +
          ",\"trackers\":" + std::to_string(RootedShieldsLifetimeBlocked()) +
          "}}";
  return json;
}

void SaveDownloads() {
  const G& st = g();
  if (st.dir.empty() || !st.loaded) return;
  std::string json = "{\"downloads\":[";
  bool first = true;
  for (const auto& rec : st.downloads) {
    if (!first) json += ",";
    first = false;
    json += "{\"id\":" + std::to_string(rec.id) + ",\"name\":\"" +
            EscapeJson(rec.name) + "\",\"path\":\"" +
            EscapeJson(rec.path) + "\",\"at\":" +
            std::to_string(rec.at) + ",\"status\":\"" + EscapeJson(rec.status) +
            "\",\"received\":" + std::to_string(rec.received) +
            ",\"total\":" + std::to_string(rec.total) +
            (rec.reason.empty() ? std::string() : ",\"reason\":\"" + EscapeJson(rec.reason) + "\"") +
            (rec.url.empty() ? std::string() : ",\"url\":\"" + EscapeJson(rec.url) + "\"") + "}";
  }
  json += "]}";
  std::ofstream f(st.dir + L"\\downloads.json",
                  std::ios::binary | std::ios::trunc);
  if (f) f << json;
}

void RootedStorage::AddDownload(int id, const std::string& name,
                                const std::string& path) {
  UpsertDownload(id,name,path,"completed");
}
void RootedStorage::UpsertDownload(int id,const std::string& name,const std::string& path,
                                   const std::string& status,long long received,long long total,
                                   const std::string& reason){
  LoadIfEmpty();auto it=std::find_if(g().downloads.begin(),g().downloads.end(),[&](const DownloadRec&d){return d.id==id;});
  if(it==g().downloads.end()){g().downloads.push_back({});it=std::prev(g().downloads.end());it->id=id;it->at=static_cast<long long>(::time(nullptr));}
  if(!name.empty())it->name=name;if(!path.empty())it->path=path;if(!status.empty()){it->status=status;it->reason=status=="interrupted"?reason:std::string();}it->received=received;it->total=total;SaveDownloads();
}
void RootedStorage::SetDownloadUrl(int id,const std::string& url,bool restarted){
  LoadIfEmpty();for(auto& d:g().downloads)if(d.id==id){d.url=url;if(restarted)d.at=static_cast<long long>(::time(nullptr));SaveDownloads();return;}
}
std::string RootedStorage::DownloadUrl(int id){LoadIfEmpty();for(const auto& d:g().downloads)if(d.id==id)return d.url;return std::string();}
bool RootedStorage::RemoveDownload(int id,bool delete_file){LoadIfEmpty();auto&v=g().downloads;auto it=std::find_if(v.begin(),v.end(),[&](const DownloadRec&d){return d.id==id;});if(it==v.end())return false;if(delete_file&&!it->path.empty()){std::error_code ec;std::filesystem::remove(CefString(it->path).ToWString(),ec);if(ec)return false;}v.erase(it);SaveDownloads();return true;}
void RootedStorage::ClearDownloads(bool delete_files,const std::vector<int>& keep){
  LoadIfEmpty();auto& rows=g().downloads;
  rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const DownloadRec& d){
    if(std::find(keep.begin(),keep.end(),d.id)!=keep.end())return false;
    if(delete_files&&!d.path.empty()){std::error_code ec;std::filesystem::remove(CefString(d.path).ToWString(),ec);if(ec)return false;}
    return true;
  }),rows.end());SaveDownloads();
}

std::string RootedStorage::DownloadsJson() {
  LoadIfEmpty();
  std::string json = "{\"d\":[";
  bool first = true;
  for (auto it = g().downloads.rbegin(); it != g().downloads.rend(); ++it) {
    if (!first) json += ",";
    first = false;
    json += "{\"id\":" + std::to_string(it->id) + ",\"name\":\"" +
            EscapeJson(it->name) + "\",\"path\":\"" +
            EscapeJson(it->path) + "\",\"at\":" +
            std::to_string(it->at) + ",\"status\":\"" + EscapeJson(it->status) +
            "\",\"received\":" + std::to_string(it->received) +
            ",\"total\":" + std::to_string(it->total) +
            (it->reason.empty() ? std::string() : ",\"reason\":\"" + EscapeJson(it->reason) + "\"") +
            // A stored row can start again from its original address (plan point 6).
            (it->status=="interrupted" && it->reason!="blocked" && !it->url.empty() ? ",\"retry\":true" : "") +
            // Round 8: the popup shows «Удалено» for files missing on disk.
            ",\"exists\":" + ((!it->path.empty() && GetFileAttributesW(CefString(it->path).ToWString().c_str()) != INVALID_FILE_ATTRIBUTES) ? "true" : "false") + "}";
  }
  json += "]}";
  return json;
}

std::wstring RootedStorage::DownloadPathW(int id) {
  LoadIfEmpty();
  for (const auto& rec : g().downloads) {
    if (rec.id == id) {
      return CefString(rec.path).ToWString();
    }
  }
  return std::wstring();
}

std::string RootedStorage::SettingsJson() {
 LoadIfEmpty();auto d=CefDictionaryValue::Create();
 d->SetString("locale", RootedUi().locale());
 d->SetString("search",Setting("search").empty()?"ddg":Setting("search"));d->SetString("showBar",Setting("showBar").empty()?"1":Setting("showBar"));d->SetString("audioVisualizer",Setting("audioVisualizer")=="0"?"0":"1");{const std::string st=Setting("audioVizStyle");d->SetString("audioVizStyle",RootedAudioVizStyleId(st)?st:"bars");}d->SetString("audioVizScope",Setting("audioVizScope")=="tab"?"tab":"browser");d->SetString("audioVizOrder",RootedAudioVizOrderId(Setting("audioVizOrder")));d->SetString("audioVizFade",RootedAudioVizFadeId(Setting("audioVizFade")));d->SetString("audioVizFadeStrength",RootedAudioVizFadeStrength(Setting("audioVizFadeStrength")));d->SetString("audioVizRound",RootedAudioVizRoundId(Setting("audioVizRound")));d->SetString("audioVizVolume",Setting("audioVizVolume")=="0"?"0":"1");d->SetString("lastTabClose",RootedLastTabCloseMode(Setting("lastTabClose")));d->SetString("displayName",Setting("displayName"));d->SetString("theme",Setting("theme"));d->SetString("accent",Setting("accent"));{const std::string mo=Setting("motion");d->SetString("motion",mo=="fade"||mo=="slide"||mo=="none"?mo:"genie");}d->SetString("downloadCollision",Setting("downloadCollision").empty()?"rename":Setting("downloadCollision"));d->SetString("downloadAsk",Setting("downloadAsk").empty()?"0":Setting("downloadAsk"));d->SetString("downloadFolder",Setting("downloadFolder"));d->SetString("logoMode",Setting("logoMode").empty()?"theme":Setting("logoMode"));d->SetString("logoForeground",Setting("logoForeground").empty()?"#b6e9c7":Setting("logoForeground"));d->SetString("logoBackground",Setting("logoBackground").empty()?"#131916":Setting("logoBackground"));d->SetString("logoUseTheme",Setting("logoUseTheme").empty()?"1":Setting("logoUseTheme"));d->SetString("logoSeasonal",Setting("logoSeasonal").empty()?"0":Setting("logoSeasonal"));d->SetString("gpuMode",Setting("gpuMode").empty()?"auto":Setting("gpuMode"));d->SetString("uiScale",Setting("uiScale").empty()?"auto":Setting("uiScale"));d->SetString("errorPages",Setting("errorPages").empty()?"custom":Setting("errorPages"));d->SetString("codecCompat",Setting("codecCompat")=="0"?"0":"1");{const std::string st=Setting("aiChatStyle");d->SetString("aiChatStyle",RootedAiChatStyleId(st)?st:"base");}{const std::string am=Setting("aiMotion");d->SetString("aiMotion",am=="curtain"||am=="genie"||am=="slide"||am=="spring"||am=="jelly"||am=="depth"||am=="drift"||am=="fade"?am:"auto");}d->SetString("aiSmoothText",Setting("aiSmoothText")=="0"?"0":"1");d->SetString("aiFollowups",Setting("aiFollowups")=="0"?"0":"1");d->SetString("aiQuickActions",RootedAiQuickActionsValid(Setting("aiQuickActions"))?Setting("aiQuickActions"):"summary,translate,find,compare");d->SetString("aiVoiceReview",Setting("aiVoiceReview")=="1"?"1":"0");{const std::string vm=Setting("aiVoiceModel");d->SetString("aiVoiceModel",vm=="base"||vm=="small"?vm:"small");}d->SetString("aiVoiceLang",Setting("aiVoiceLang")=="ru"||Setting("aiVoiceLang")=="en"?Setting("aiVoiceLang"):"auto");d->SetString("codecGpu",Setting("codecGpu")=="0"?"0":"1");
#if defined(ROOTED_HAS_CODEC_HOST)
  d->SetBool("codecAvailable",true);d->SetString("codecAuto",Setting("codecAuto")=="0"?"0":"1");d->SetString("codecSites",Setting("codecSites").empty()?kRootedCodecDefaultSites:Setting("codecSites"));{const std::string ex=Setting("codecExclude");d->SetString("codecExclude",ex=="none"?"":ex.empty()||!RootedCodecValidExclude(ex)?kRootedCodecDefaultExclude:ex);}{const std::string caps=Setting("codecCaps");d->SetString("codecCaps",caps.empty()?"":caps);}
#else
  d->SetBool("codecAvailable",false);d->SetString("codecAuto","0");d->SetString("codecSites","");d->SetString("codecExclude","");d->SetString("codecCaps","");
#endif
  auto v=CefValue::Create();v->SetDictionary(d);return CefWriteJSON(v,JSON_WRITER_DEFAULT);
}

void RootedStorage::SetSetting(const std::string& key, const std::string& value) {
  LoadIfEmpty();
  static const std::set<std::string> allowed={"jumplistRemoved","search","showBar","audioVisualizer","audioVizStyle","audioVizScope","audioVizOrder","audioVizFade","audioVizFadeStrength","audioVizRound","audioVizVolume","lastTabClose","displayName","motion","hotkeys","downloadCollision","downloadAsk","downloadFolder","logoMode","logoForeground","logoBackground","logoUseTheme","logoSeasonal","gpuMode","uiScale","errorPages","codecCompat","codecGpu","codecAuto","codecSites","codecExclude","codecCaps","aiChatStyle","aiSmoothText","aiFollowups","aiQuickActions","aiVoiceReview","aiVoiceModel","aiVoiceLang","aiMotion"};
  if(!allowed.count(key))return;
  if(value.size()>256*1024)return;
  if(key=="displayName"&&value.size()>320)return;
  // 8.9.10.13 (OSR-PLAN stage 3): «Анимация» of the AI chat.
  if(key=="aiMotion"&&value!="auto"&&value!="curtain"&&value!="genie"&&value!="slide"&&value!="spring"&&value!="jelly"&&value!="depth"&&value!="drift"&&value!="fade")return;
  if(key=="motion"&&value!="genie"&&value!="macos"&&value!="fade"&&value!="slide"&&value!="none")return;  // 8.9.10.13: genie (macos = old name)
  if(key=="errorPages"&&value!="custom"&&value!="chromium")return;
  if((key=="codecCompat"||key=="codecGpu"||key=="codecAuto")&&value!="0"&&value!="1")return;
#if defined(ROOTED_HAS_CODEC_HOST)
  if(key=="codecSites"&&!RootedCodecValidSites(value))return;
  if(key=="codecExclude"&&!value.empty()&&!RootedCodecValidExclude(value))return;
  if(key=="codecCaps"&&!RootedCodecValidCaps(value))return;
#else
  if(key=="codecAuto"||key=="codecSites"||key=="codecExclude"||key=="codecCaps")return;  // no rooted_codec_host in this build
#endif
  if(key=="audioVizStyle"&&!RootedAudioVizStyleId(value))return;
  if(key=="audioVizScope"&&value!="browser"&&value!="tab")return;
  if(key=="audioVizVolume"&&value!="0"&&value!="1")return;
  if(key=="audioVizOrder"&&RootedAudioVizOrderId(value)!=value)return;
  if(key=="audioVizFade"&&RootedAudioVizFadeId(value)!=value)return;
  if(key=="audioVizFadeStrength"&&RootedAudioVizFadeStrength(value)!=value)return;
  // "" = back to «not set» (theme value, else the default) — used by «Сбросить визуализацию».
  if(key=="audioVizRound"&&!value.empty()&&RootedAudioVizRoundId(value)!=value)return;
  if(key=="lastTabClose"&&RootedLastTabCloseMode(value)!=value)return;
  // E3 (8.9.9.9): «Масштаб интерфейса» — only the offered steps.
  if(key=="uiScale"){static const std::set<std::string> steps={"auto","80","90","100","110","125","150","175","200"};if(!steps.count(value))return;}
  // AI-CHAT-STYLES-PLAN §2.3: «Вид ИИ-чата» and the chat feature switches.
  if(key=="aiChatStyle"&&!RootedAiChatStyleId(value))return;
  if((key=="aiSmoothText"||key=="aiFollowups"||key=="aiVoiceReview")&&value!="0"&&value!="1")return;
  if(key=="aiQuickActions"&&!RootedAiQuickActionsValid(value))return;
  if(key=="aiVoiceModel"&&value!="base"&&value!="small")return;
  if(key=="aiVoiceLang"&&value!="auto"&&value!="ru"&&value!="en")return;
  g().settings[key] = value;
  SaveSettings();
}

std::string RootedStorage::Setting(const std::string& key) {
  LoadIfEmpty();
  return g().settings.count(key) ? g().settings.at(key) : std::string();
}

std::wstring RootedStorage::DataDir() { return g().dir; }
int RootedStorage::NextDownloadId() { LoadIfEmpty(); static int next=0; for(const auto& d:g().downloads) next=(std::max)(next,d.id); return ++next; }

bool RootedStorage::SetAppearance(const std::string& theme,const std::string& accent){
 if(theme!="dark"&&theme!="light"&&theme!="system")return false;if(accent!="mint"&&accent!="ice"&&accent!="sand"&&accent!="lilac")return false;
 LoadIfEmpty();g().settings["theme"]=theme;g().settings["accent"]=accent;SaveSettings();return true;
}
