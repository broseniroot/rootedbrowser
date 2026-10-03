#include "design.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <ctime>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "include/cef_parser.h"
#include "storage.h"

#include "design_catalog.inc"

namespace {

constexpr size_t kMaxDocumentBytes = 8u * 1024u * 1024u;
constexpr size_t kMaxBackgroundBytes = 3u * 1024u * 1024u;
constexpr size_t kMaxVideoBytes = 6u * 1024u * 1024u;
constexpr size_t kMaxFontBytes = 3u * 1024u * 1024u;
constexpr size_t kMaxProfilesBytes = 96u * 1024u * 1024u;
constexpr size_t kMaxCssBytes = 256u * 1024u;
constexpr size_t kMaxProfiles = 64u;
constexpr size_t kMaxNodes = 8192;
constexpr int kMaxDepth = 16;

const char kDefaultDesign[] = R"ROOTEDDESIGN({
  "api":"rooted.design/v1",
  "revision":0,
  "meta":{"name":"Rooted Default","author":"ROOTED","description":"Базовая тема браузера"},
  "appearance":{"theme":"dark","accent":"mint"},
  "tokens":{},
  "background":{"type":"default","color":"","gradient":"","gradientMode":"css","gradientSpec":{"type":"linear","angle":135,"position":"center","stops":[{"color":"#101915","position":0},{"color":"#274536","position":100}]},"image":"","video":"","fit":"cover","position":"center","repeat":"no-repeat","blur":0,"brightness":100,"overlay":0},
  "typography":{"family":"system","customFamily":"","fontUrl":"","fontFormat":"auto","fontDisplay":"swap","scale":100,"weight":400,"lineHeight":1.5},
  "motion":{"enabled":true,"defaultDuration":180,"defaultEasing":"cubic-bezier(.2,.8,.2,1)","reducedMotion":"respect","keyframes":{}},
  "shape":{"radius":10,"controlRadius":7,"tabRadius":8,"borderWidth":1,"shadow":"soft"},
  "density":"comfortable",
  "metrics":{"tabHeight":34,"toolbarHeight":30,"bookmarksHeight":26,"chromeWidth":264,"tabMinWidth":64,"tabMaxWidth":196,"iconSize":16,"controlHeight":36,"sidebarWidth":248,"pageWidth":1120},
  "layout":{"tabsPosition":"top","toolbarOrder":["navigation","omnibox","shields","downloads","ai"],"tabOrder":["favicon","title","audio","close"],"compactLabels":false},
  "elements":{},
  "customCSS":"",
  "scopes":{}
})ROOTEDDESIGN";

const char kDefaultProfiles[] = R"ROOTEDPROFILES({"revision":0,"active":"","profiles":[]})ROOTEDPROFILES";

bool g_loaded = false;
std::string g_json;
// Every assignment to g_json bumps the generation. Readers get a parsed
// snapshot that is rebuilt only when the generation changed, instead of
// re-parsing the whole document (up to 8 MiB with inline media) on each call.
// Layout() alone used to parse it 3-7 times per tab event and per motion frame.
std::mutex g_json_mutex;
unsigned long long g_generation = 0;
bool g_profiles_loaded = false;
std::string g_profiles_json;

std::wstring DesignPath() {
  const std::wstring dir = RootedStorage::DataDir();
  return dir.empty() ? std::wstring() : dir + L"\\design.json";
}

std::wstring ProfilesPath() {
  const std::wstring dir = RootedStorage::DataDir();
  return dir.empty() ? std::wstring() : dir + L"\\design-profiles.json";
}

std::string Lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return text;
}

CefRefPtr<CefDictionaryValue> ParseDictionary(
    const std::string& json,
    size_t maximum_bytes = kMaxDocumentBytes) {
  if (json.empty() || json.size() > maximum_bytes) return nullptr;
  CefRefPtr<CefValue> value = CefParseJSON(json, JSON_PARSER_RFC);
  return value && value->GetType() == VTYPE_DICTIONARY
             ? value->GetDictionary()
             : nullptr;
}

int ReadInteger(CefRefPtr<CefDictionaryValue> dict,
                const char* key,
                int fallback,
                int minimum,
                int maximum) {
  if (!dict || !dict->HasKey(key)) return fallback;
  double value = fallback;
  if (dict->GetType(key) == VTYPE_INT) value = dict->GetInt(key);
  else if (dict->GetType(key) == VTYPE_DOUBLE) value = dict->GetDouble(key);
  else return fallback;
  return (std::max)(minimum, (std::min)(maximum, static_cast<int>(value)));
}

bool CssIsSafe(const std::string& css, std::string* error) {
  if (css.size() > kMaxCssBytes) {
    if (error) *error = "customCSS exceeds 256 KiB";
    return false;
  }
  const std::string lower = Lower(css);
  static const char* forbidden[] = {
      "@import", "javascript:", "vbscript:", "expression(",
      "behavior:", "-moz-binding", "file://", "ftp://",
      "http://", "https://"};
  for (const char* token : forbidden) {
    if (lower.find(token) != std::string::npos) {
      if (error) *error = std::string("customCSS contains forbidden token: ") + token;
      return false;
    }
  }
  return true;
}


bool FontUrlIsSafe(const std::string& raw, std::string* error) {
  if (raw.empty()) return true;
  if (raw.size() > kMaxFontBytes) {
    if (error) *error = "typography.fontUrl exceeds 3 MiB";
    return false;
  }
  if (raw.find_first_of("\"'\\\r\n(){};") != std::string::npos) {
    if (error) *error = "typography.fontUrl contains unsafe characters";
    return false;
  }
  const std::string lower = Lower(raw);
  const bool data = lower.rfind("data:font/woff2;base64,", 0) == 0 ||
                    lower.rfind("data:font/woff;base64,", 0) == 0 ||
                    lower.rfind("data:font/ttf;base64,", 0) == 0 ||
                    lower.rfind("data:font/otf;base64,", 0) == 0 ||
                    lower.rfind("data:font/truetype;base64,", 0) == 0 ||
                    lower.rfind("data:font/opentype;base64,", 0) == 0;
  const auto font_extension = [&lower]() {
    for (const char* extension : {".woff2", ".woff", ".ttf", ".otf"}) {
      const size_t at = lower.find(extension);
      if (at != std::string::npos &&
          (at + std::char_traits<char>::length(extension) == lower.size() ||
           lower[at + std::char_traits<char>::length(extension)] == '?' ||
           lower[at + std::char_traits<char>::length(extension)] == '#'))
        return true;
    }
    return false;
  };
  const bool rooted = lower.rfind("rooted://app/", 0) == 0 && font_extension();
  const bool google_css = lower.rfind("https://fonts.googleapis.com/css", 0) == 0;
  const bool remote_font = lower.rfind("https://", 0) == 0 && font_extension();
  if (data || rooted || google_css || remote_font) return true;
  if (error) *error = "typography.fontUrl must be Google Fonts CSS, HTTPS font, rooted://app font or a font data URL";
  return false;
}

bool GradientSpecIsSafe(CefRefPtr<CefDictionaryValue> background,
                        std::string* error) {
  if (!background) return true;
  if (background->HasKey("gradientMode")) {
    const std::string mode = background->GetString("gradientMode");
    if (mode != "css" && mode != "stops") {
      if (error) *error = "background.gradientMode must be css or stops";
      return false;
    }
  }
  CefRefPtr<CefDictionaryValue> spec = background->GetDictionary("gradientSpec");
  if (!spec) return true;
  const std::string type = spec->GetString("type");
  if (!type.empty() && type != "linear" && type != "radial" && type != "conic") {
    if (error) *error = "background.gradientSpec.type is invalid";
    return false;
  }
  if (spec->HasKey("position") &&
      (spec->GetType("position") != VTYPE_STRING ||
       !CssIsSafe(spec->GetString("position"), error)))
    return false;
  CefRefPtr<CefListValue> stops = spec->GetList("stops");
  if (!stops) return true;
  if (stops->GetSize() < 2 || stops->GetSize() > 16) {
    if (error) *error = "gradientSpec requires 2 to 16 stops";
    return false;
  }
  for (size_t i = 0; i < stops->GetSize(); ++i) {
    CefRefPtr<CefDictionaryValue> stop = stops->GetDictionary(i);
    if (!stop || stop->GetType("color") != VTYPE_STRING ||
        !CssIsSafe(stop->GetString("color"), error)) {
      if (error && error->empty()) *error = "invalid gradient stop";
      return false;
    }
  }
  return true;
}

bool MotionIsSafe(CefRefPtr<CefDictionaryValue> motion, std::string* error) {
  if (!motion) return true;
  const std::string reduced = motion->GetString("reducedMotion");
  if (!reduced.empty() && reduced != "respect" && reduced != "reduce" &&
      reduced != "allow") {
    if (error) *error = "motion.reducedMotion is invalid";
    return false;
  }
  CefRefPtr<CefDictionaryValue> keyframes = motion->GetDictionary("keyframes");
  if (!keyframes) return true;
  CefDictionaryValue::KeyList keys;
  keyframes->GetKeys(keys);
  if (keys.size() > 64u) {
    if (error) *error = "too many named keyframes";
    return false;
  }
  for (const auto& key : keys) {
    const std::string name = key.ToString();
    const bool valid_name = !name.empty() && name.size() <= 64u &&
        (std::isalpha(static_cast<unsigned char>(name[0])) || name[0] == '_') &&
        std::all_of(name.begin() + 1, name.end(), [](unsigned char c) {
          return std::isalnum(c) || c == '-' || c == '_';
        });
    if (!valid_name || keyframes->GetType(key) != VTYPE_STRING ||
        keyframes->GetString(key).ToString().size() > 32u * 1024u ||
        !CssIsSafe(keyframes->GetString(key), error)) {
      if (error && error->empty()) *error = "invalid or unsafe keyframes";
      return false;
    }
  }
  return true;
}

bool WalkValue(CefRefPtr<CefValue> value,
               int depth,
               size_t* nodes,
               std::string* error) {
  if (!value) return true;
  if (++*nodes > kMaxNodes) {
    if (error) *error = "design document has too many values";
    return false;
  }
  if (depth > kMaxDepth) {
    if (error) *error = "design document is nested too deeply";
    return false;
  }
  switch (value->GetType()) {
    case VTYPE_STRING:
      if (value->GetString().ToString().size() > kMaxBackgroundBytes + 256u) {
        if (error) *error = "string value is too large";
        return false;
      }
      return true;
    case VTYPE_DICTIONARY: {
      CefRefPtr<CefDictionaryValue> dict = value->GetDictionary();
      CefDictionaryValue::KeyList keys;
      dict->GetKeys(keys);
      for (const auto& key : keys) {
        if (key.ToString().size() > 96u ||
            !WalkValue(dict->GetValue(key), depth + 1, nodes, error))
          return false;
      }
      return true;
    }
    case VTYPE_LIST: {
      CefRefPtr<CefListValue> list = value->GetList();
      for (size_t i = 0; i < list->GetSize(); ++i)
        if (!WalkValue(list->GetValue(i), depth + 1, nodes, error)) return false;
      return true;
    }
    default:
      return true;
  }
}

bool CssPropertyNameIsSafe(const std::string& name) {
  if (name.empty() || name.size() > 64u) return false;
  size_t index = 0;
  if (name.rfind("--", 0) == 0) index = 2;
  else if (!std::isalpha(static_cast<unsigned char>(name[0]))) return false;
  if (index >= name.size()) return false;
  for (; index < name.size(); ++index) {
    const unsigned char c = static_cast<unsigned char>(name[index]);
    if (!std::isalnum(c) && c != '-' && c != '_') return false;
  }
  return true;
}

bool BackgroundIsSafe(CefRefPtr<CefDictionaryValue> background,
                      std::string* error) {
  if (!background) return true;
  for (const char* field : {"color", "gradient", "fit", "position", "repeat"}) {
    if (background->HasKey(field) && (background->GetType(field) != VTYPE_STRING || !CssIsSafe(background->GetString(field), error))) return false;
  }
  auto source_is_safe=[&](const char* field,size_t limit,bool video){
    if(background->HasKey(field)&&background->GetType(field)!=VTYPE_STRING){if(error)*error=std::string("background.")+field+" must be a string";return false;}
    const std::string source=background->GetString(field);if(source.size()>limit){if(error)*error=std::string("background ")+field+" exceeds limit";return false;}if(source.empty())return true;
    const std::string lower=Lower(source);const bool common=lower.rfind("https://",0)==0||lower.rfind("http://",0)==0||lower.rfind("rooted://app/",0)==0;
    const bool data=video?(lower.rfind("data:video/mp4",0)==0||lower.rfind("data:video/webm",0)==0):(lower.rfind("data:image/png",0)==0||lower.rfind("data:image/jpeg",0)==0||lower.rfind("data:image/webp",0)==0||lower.rfind("data:image/gif",0)==0);
    if(!common&&!data&&error)*error=std::string("background.")+field+" has unsupported URL or media type";return common||data;
  };
  return source_is_safe("image",kMaxBackgroundBytes,false)&&source_is_safe("video",kMaxVideoBytes,true);
}

bool ValidateCssHolders(CefRefPtr<CefDictionaryValue> dict,
                        std::string* error) {
  if (!dict) return true;
  CefRefPtr<CefDictionaryValue> tokens = dict->GetDictionary("tokens");
  if (tokens) {
    CefDictionaryValue::KeyList keys; tokens->GetKeys(keys);
    for (const auto& key : keys) {
      const std::string name=key.ToString();
      const bool valid_name=!name.empty()&&name.size()<=48u&&
          std::islower(static_cast<unsigned char>(name[0]))&&
          std::all_of(name.begin()+1,name.end(),[](unsigned char c){return std::isalnum(c)!=0;});
      if (!valid_name || tokens->GetType(key)!=VTYPE_STRING ||
          !CssIsSafe(tokens->GetString(key),error)) {
        if (error && error->empty()) *error="invalid or unsafe design token";
        return false;
      }
    }
  }
  CefRefPtr<CefDictionaryValue> background = dict->GetDictionary("background");
  if (!BackgroundIsSafe(background, error) || !GradientSpecIsSafe(background, error)) return false;
  CefRefPtr<CefDictionaryValue> typography=dict->GetDictionary("typography");
  if (typography && typography->HasKey("customFamily") &&
      (typography->GetType("customFamily")!=VTYPE_STRING ||
       !CssIsSafe(typography->GetString("customFamily"),error))) return false;
  if (typography && typography->HasKey("fontUrl") &&
      (typography->GetType("fontUrl") != VTYPE_STRING ||
       !FontUrlIsSafe(typography->GetString("fontUrl"), error)))
    return false;
  if (typography) {
    if (typography->HasKey("fontFormat") && typography->GetType("fontFormat") != VTYPE_STRING) {
      if (error) *error = "typography.fontFormat must be a string";
      return false;
    }
    const std::string format = typography->GetString("fontFormat");
    if (!format.empty() && format != "auto" && format != "woff2" && format != "woff" &&
        format != "truetype" && format != "opentype") {
      if (error) *error = "typography.fontFormat is invalid";
      return false;
    }
    if (typography->HasKey("fontDisplay") && typography->GetType("fontDisplay") != VTYPE_STRING) {
      if (error) *error = "typography.fontDisplay must be a string";
      return false;
    }
    const std::string display = typography->GetString("fontDisplay");
    if (!display.empty() && display != "auto" && display != "block" && display != "swap" &&
        display != "fallback" && display != "optional") {
      if (error) *error = "typography.fontDisplay is invalid";
      return false;
    }
  }
  if (!MotionIsSafe(dict->GetDictionary("motion"), error)) return false;
  if (dict->HasKey("customCSS")) {
    if (dict->GetType("customCSS") != VTYPE_STRING ||
        !CssIsSafe(dict->GetString("customCSS"), error))
      return false;
  }
  CefRefPtr<CefDictionaryValue> scopes = dict->GetDictionary("scopes");
  if (scopes) {
    CefDictionaryValue::KeyList keys;
    scopes->GetKeys(keys);
    if (keys.size() > 32u) {
      if (error) *error = "too many scopes";
      return false;
    }
    for (const auto& key : keys) {
      CefRefPtr<CefDictionaryValue> scope = scopes->GetDictionary(key);
      if (!scope || !ValidateCssHolders(scope, error)) return false;
    }
  }
  CefRefPtr<CefDictionaryValue> elements = dict->GetDictionary("elements");
  if (elements) {
    CefDictionaryValue::KeyList element_keys;
    elements->GetKeys(element_keys);
    if (element_keys.size() > 256u) {
      if (error) *error = "too many element overrides";
      return false;
    }
    for (const auto& element_key : element_keys) {
      CefRefPtr<CefDictionaryValue> item = elements->GetDictionary(element_key);
      if (!item) {
        if (error) *error = "element override must be an object";
        return false;
      }
      for (const char* field : {"transition", "animation"}) {
        if (item->HasKey(field) &&
            (item->GetType(field) != VTYPE_STRING ||
             item->GetString(field).ToString().size() > 2048u ||
             !CssIsSafe(item->GetString(field), error)))
          return false;
      }
      CefRefPtr<CefDictionaryValue> style = item->GetDictionary("style");
      if (!style) continue;
      CefDictionaryValue::KeyList properties;
      style->GetKeys(properties);
      if (properties.size() > 128u) {
        if (error) *error = "too many properties in an element override";
        return false;
      }
      for (const auto& property : properties) {
        if (!CssPropertyNameIsSafe(property.ToString()) ||
            style->GetType(property) != VTYPE_STRING ||
            !CssIsSafe(style->GetString(property), error)) {
          if (error && error->empty()) *error = "invalid CSS property name";
          return false;
        }
      }
    }
  }
  return true;
}

bool DesignElementKnown(const std::string& id) {
  for (const auto& item : kRootedDesignElements)
    if (id == item.id) return true;
  return false;
}

bool DesignScopeKnown(const std::string& name) {
  for (const char* item : kRootedDesignScopeNames)
    if (name == item) return true;
  return false;
}

// "chrome.tab.klose" is far more useful as "did you mean chrome.tab.close"
// than as a silent no-op, so unknown ids answer with the family they belong to.
std::string ElementFamilyHint(const std::string& id) {
  const std::string prefix = id.substr(0, id.find('.'));
  std::string out;
  int shown = 0;
  for (const auto& item : kRootedDesignElements) {
    const std::string candidate(item.id);
    if (prefix.empty() || candidate.rfind(prefix, 0) != 0) continue;
    if (shown++) out += ", ";
    out += candidate;
    if (shown >= 6) { out += ", ..."; break; }
  }
  return out;
}

// Write-time only: loading stays lenient so an older document never costs the
// user their theme, but a new write cannot invent element ids or scope names.
bool CatalogKeysAreKnown(CefRefPtr<CefDictionaryValue> dict, std::string* error) {
  if (!dict) return true;
  CefRefPtr<CefDictionaryValue> elements = dict->GetDictionary("elements");
  if (elements) {
    CefDictionaryValue::KeyList keys;
    elements->GetKeys(keys);
    for (const auto& key : keys) {
      const std::string id = key.ToString();
      if (DesignElementKnown(id)) continue;
      if (error) {
        *error = "elements: unknown element id '" + id +
                 "'; the module API design.elements({}) and RootedDesign.elements() "
                 "list every valid id";
        const std::string hint = ElementFamilyHint(id);
        if (!hint.empty()) *error += ". Ids in that family: " + hint;
      }
      return false;
    }
  }
  CefRefPtr<CefDictionaryValue> scopes = dict->GetDictionary("scopes");
  if (scopes) {
    CefDictionaryValue::KeyList keys;
    scopes->GetKeys(keys);
    for (const auto& key : keys) {
      const std::string name = key.ToString();
      if (DesignScopeKnown(name)) continue;
      if (error)
        *error = "scopes: unknown scope name '" + name +
                 "'; the module API design.scopes({}) and RootedDesign.scopes() "
                 "list every valid scope name";
      return false;
    }
  }
  return true;
}

bool Validate(CefRefPtr<CefDictionaryValue> dict, std::string* error) {
  if (!dict) {
    if (error) *error = "design must be an object";
    return false;
  }
  if (dict->GetString("api") != "rooted.design/v1") {
    if (error) *error = "unsupported api; expected rooted.design/v1";
    return false;
  }
  static const std::set<std::string> allowed = {
      "api", "revision", "meta", "appearance", "tokens", "background",
      "typography", "motion", "shape", "density", "metrics", "layout", "elements",
      "customCSS", "scopes"};
  CefDictionaryValue::KeyList keys;
  dict->GetKeys(keys);
  for (const auto& key : keys) {
    if (!allowed.count(key.ToString())) {
      if (error) *error = "unknown top-level key: " + key.ToString();
      return false;
    }
  }
  CefRefPtr<CefDictionaryValue> layout = dict->GetDictionary("layout");
  if (layout && layout->HasKey("tabsPosition")) {
    const std::string position = layout->GetString("tabsPosition");
    if (position != "top" && position != "left" && position != "right" && position != "bottom") {
      if (error) *error = "layout.tabsPosition must be top, bottom, left or right";
      return false;
    }
  }
  if (!ValidateCssHolders(dict, error)) return false;
  CefRefPtr<CefValue> root = CefValue::Create();
  root->SetDictionary(dict->Copy(false));
  size_t nodes = 0;
  return WalkValue(root, 0, &nodes, error);
}

void Load() {
  if (g_loaded) return;
  g_loaded = true;
  {
    std::lock_guard<std::mutex> lock(g_json_mutex);
    g_json = kDefaultDesign;
    ++g_generation;
  }
  const std::wstring path = DesignPath();
  if (path.empty()) return;
  std::ifstream file(path, std::ios::binary);
  if (!file) return;
  std::string candidate((std::istreambuf_iterator<char>(file)),
                        std::istreambuf_iterator<char>());
  std::string error;
  CefRefPtr<CefDictionaryValue> dict = ParseDictionary(candidate);
  if (dict && Validate(dict, &error)) {
    std::lock_guard<std::mutex> lock(g_json_mutex);
    g_json = std::move(candidate);
    ++g_generation;
  }
}

bool Write(CefRefPtr<CefDictionaryValue> dict,
           std::string* saved_json,
           std::string* error) {
  CefRefPtr<CefValue> root = CefValue::Create();
  root->SetDictionary(dict->Copy(false));
  const std::string json = CefWriteJSON(root, JSON_WRITER_DEFAULT);
  if (json.empty() || json.size() > kMaxDocumentBytes) {
    if (error) *error = "design document exceeds 8 MiB";
    return false;
  }
  const std::wstring path = DesignPath();
  if (!path.empty()) {
    const std::wstring temporary = path + L".tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    if (!file) {
      if (error) *error = "cannot open design.json.tmp";
      return false;
    }
    file.write(json.data(), static_cast<std::streamsize>(json.size()));
    file.flush();
    const bool ok = static_cast<bool>(file);
    file.close();
    if (!ok || !::MoveFileExW(temporary.c_str(), path.c_str(),
                              MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
      ::DeleteFileW(temporary.c_str());
      if (error) *error = "cannot replace design.json";
      return false;
    }
  }
  {
    std::lock_guard<std::mutex> lock(g_json_mutex);
    g_json = json;
    ++g_generation;
  }
  if (saved_json) *saved_json = json;
  return true;
}


std::string Json(CefRefPtr<CefDictionaryValue> dict) {
  CefRefPtr<CefValue> root = CefValue::Create();
  root->SetDictionary(dict->Copy(false));
  return CefWriteJSON(root, JSON_WRITER_DEFAULT);
}

void LoadProfiles() {
  if (g_profiles_loaded) return;
  g_profiles_loaded = true;
  g_profiles_json = kDefaultProfiles;
  const std::wstring path = ProfilesPath();
  if (path.empty()) return;
  std::ifstream file(path, std::ios::binary);
  if (!file) return;
  std::string candidate((std::istreambuf_iterator<char>(file)),
                        std::istreambuf_iterator<char>());
  CefRefPtr<CefDictionaryValue> root = ParseDictionary(candidate, kMaxProfilesBytes);
  CefRefPtr<CefListValue> profiles = root ? root->GetList("profiles") : nullptr;
  if (root && profiles && profiles->GetSize() <= kMaxProfiles) g_profiles_json = std::move(candidate);
}

bool WriteProfiles(CefRefPtr<CefDictionaryValue> root, std::string* error) {
  const std::string json = Json(root);
  if (json.empty() || json.size() > kMaxProfilesBytes) {
    if (error) *error = "design profiles exceed 96 MiB";
    return false;
  }
  const std::wstring path = ProfilesPath();
  if (!path.empty()) {
    const std::wstring temporary = path + L".tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    if (!file) { if (error) *error = "cannot open design-profiles.json.tmp"; return false; }
    file.write(json.data(), static_cast<std::streamsize>(json.size()));
    file.flush(); const bool ok = static_cast<bool>(file); file.close();
    if (!ok || !::MoveFileExW(temporary.c_str(), path.c_str(),
                              MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
      ::DeleteFileW(temporary.c_str());
      if (error) *error = "cannot replace design-profiles.json";
      return false;
    }
  }
  g_profiles_json = json;
  return true;
}

CefRefPtr<CefDictionaryValue> ProfilesRoot() {
  LoadProfiles();
  CefRefPtr<CefDictionaryValue> root = ParseDictionary(g_profiles_json, kMaxProfilesBytes);
  return root ? root : ParseDictionary(kDefaultProfiles, kMaxProfilesBytes);
}

int FindProfile(CefRefPtr<CefListValue> profiles, const std::string& id) {
  if (!profiles) return -1;
  for (size_t i = 0; i < profiles->GetSize(); ++i) {
    CefRefPtr<CefDictionaryValue> entry = profiles->GetDictionary(i);
    if (entry && entry->GetString("id") == id) return static_cast<int>(i);
  }
  return -1;
}

bool ProfileIdIsSafe(const std::string& id) {
  return !id.empty() && id.size() <= 80u &&
      std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '-' || c == '_';
      });
}

bool ProfileNameIsSafe(const std::string& name) {
  return !name.empty() && name.size() <= 120u &&
      std::none_of(name.begin(), name.end(), [](unsigned char c) {
        return c < 0x20 && c != '\t';
      });
}

std::string NewProfileId() {
  return "profile-" + std::to_string(static_cast<long long>(std::time(nullptr))) +
         "-" + std::to_string(static_cast<unsigned long long>(GetTickCount64()));
}

void BumpProfiles(CefRefPtr<CefDictionaryValue> root) {
  root->SetInt("revision", (std::max)(0, root->GetInt("revision")) + 1);
}

std::string PublicProfiles(CefRefPtr<CefDictionaryValue> root) {
  auto out = CefDictionaryValue::Create();
  out->SetInt("revision", root->GetInt("revision"));
  out->SetString("active", root->GetString("active"));
  auto result = CefListValue::Create();
  CefRefPtr<CefListValue> profiles = root->GetList("profiles");
  int n = 0;
  for (size_t i = 0; profiles && i < profiles->GetSize(); ++i) {
    CefRefPtr<CefDictionaryValue> entry = profiles->GetDictionary(i);
    if (!entry) continue;
    auto item = CefDictionaryValue::Create();
    item->SetString("id", entry->GetString("id"));
    item->SetString("name", entry->GetString("name"));
    item->SetDouble("updatedAt", entry->GetDouble("updatedAt"));
    result->SetDictionary(n++, item);
  }
  out->SetList("profiles", result);
  return Json(out);
}

void SyncActiveProfile(CefRefPtr<CefDictionaryValue> design) {
  CefRefPtr<CefDictionaryValue> root = ProfilesRoot();
  const std::string active = root->GetString("active");
  CefRefPtr<CefListValue> profiles = root->GetList("profiles");
  const int index = FindProfile(profiles, active);
  if (index < 0) return;
  CefRefPtr<CefDictionaryValue> entry = profiles->GetDictionary(index);
  entry->SetDictionary("design", design->Copy(false));
  entry->SetDouble("updatedAt", static_cast<double>(std::time(nullptr)));
  BumpProfiles(root);
  std::string ignored;
  WriteProfiles(root, &ignored);
}

void ClearActiveProfile() {
  CefRefPtr<CefDictionaryValue> root = ProfilesRoot();
  if (root->GetString("active").empty()) return;
  root->SetString("active", "");
  BumpProfiles(root);
  std::string ignored;
  WriteProfiles(root, &ignored);
}

void MergeDictionary(CefRefPtr<CefDictionaryValue> base,
                     CefRefPtr<CefDictionaryValue> patch) {
  if (!base || !patch) return;
  CefDictionaryValue::KeyList keys;
  patch->GetKeys(keys);
  for (const auto& key : keys) {
    CefRefPtr<CefValue> value = patch->GetValue(key);
    if (!value || value->GetType() == VTYPE_NULL) { base->Remove(key); continue; }
    if (value->GetType() == VTYPE_DICTIONARY &&
        base->GetType(key) == VTYPE_DICTIONARY) {
      MergeDictionary(base->GetDictionary(key), value->GetDictionary());
    } else {
      base->SetValue(key, value->Copy());
    }
  }
}

// Read-only parsed snapshot of the active document plus the values native
// code asks for on hot paths. Shared between callers: never modified after
// it is built (a new snapshot replaces it when the document changes).
struct DesignSnapshot {
  unsigned long long generation = 0;
  CefRefPtr<CefDictionaryValue> root;
  RootedDesignGeometry geometry;
  std::string icon_foreground;
  std::string icon_background;
  int revision = 0;
};

RootedDesignGeometry GeometryOf(CefRefPtr<CefDictionaryValue> root) {
  RootedDesignGeometry result;
  if (!root) return result;
  CefRefPtr<CefDictionaryValue> layout = root->GetDictionary("layout");
  if (layout) {
    const std::string position = layout->GetString("tabsPosition");
    if (position == "left" || position == "right" || position == "top" || position == "bottom")
      result.tabs_position = position;
  }
  CefRefPtr<CefDictionaryValue> metrics = root->GetDictionary("metrics");
  result.tab_height = ReadInteger(metrics, "tabHeight", 34, 26, 64);
  result.toolbar_height = ReadInteger(metrics, "toolbarHeight", 30, 28, 72);
  result.bookmarks_height = ReadInteger(metrics, "bookmarksHeight", 26, 20, 64);
  result.chrome_width = ReadInteger(metrics, "chromeWidth", 264, 180, 520);
  return result;
}

void IconPaletteOf(CefRefPtr<CefDictionaryValue> root,std::string* foreground,std::string* background){
  if(!root)return;auto tokens=root->GetDictionary("tokens");auto appearance=root->GetDictionary("appearance");auto bg=root->GetDictionary("background");
  std::string fg=tokens&&tokens->GetType("accent")==VTYPE_STRING?tokens->GetString("accent").ToString():"";std::string back=tokens&&tokens->GetType("bg")==VTYPE_STRING?tokens->GetString("bg").ToString():"";
  if(fg.empty()){std::string a=appearance?appearance->GetString("accent").ToString():"mint";fg=a=="ice"?"#b3d3ff":a=="sand"?"#edc8a0":a=="lilac"?"#d2c3f5":"#b6e9c7";}
  if(back.empty()&&bg&&bg->GetType("color")==VTYPE_STRING)back=bg->GetString("color").ToString();if(back.empty())back=appearance&&appearance->GetString("theme")=="light"?"#f4f7f5":"#131916";
  if(foreground)*foreground=fg;if(background)*background=back;
}

std::shared_ptr<const DesignSnapshot> g_snapshot;

// CEF value objects are not shared between threads: a dictionary parsed on
// one thread must not be read on another (CEF may silently return empty
// values there). The cached snapshot therefore belongs to the main thread
// (CEF UI thread: CefRunMessageLoop runs on it, and every boot-time call
// before CefInitialize is there too). Other threads (the rooted:// scheme
// handler on IO) get a private snapshot parsed for them, as before.
// Static initialization runs on the main thread, before main().
const DWORD g_main_thread_id = ::GetCurrentThreadId();

std::shared_ptr<const DesignSnapshot> BuildSnapshot(unsigned long long generation,
                                                    const std::string& json) {
  auto next = std::make_shared<DesignSnapshot>();
  next->generation = generation;
  next->root = ParseDictionary(json);
  next->geometry = GeometryOf(next->root);
  IconPaletteOf(next->root, &next->icon_foreground, &next->icon_background);
  next->revision = next->root && next->root->GetType("revision") == VTYPE_INT
                       ? next->root->GetInt("revision")
                       : 0;
  return next;
}

std::shared_ptr<const DesignSnapshot> Snapshot() {
  Load();
  const bool main_thread = ::GetCurrentThreadId() == g_main_thread_id;
  std::string json;
  unsigned long long generation = 0;
  {
    std::lock_guard<std::mutex> lock(g_json_mutex);
    if (main_thread && g_snapshot && g_snapshot->generation == g_generation)
      return g_snapshot;
    json = g_json;
    generation = g_generation;
  }
  // Parse outside the lock: a large document must not stall other threads.
  auto next = BuildSnapshot(generation, json);
  if (main_thread) {
    std::lock_guard<std::mutex> lock(g_json_mutex);
    if (generation == g_generation) g_snapshot = next;
  }
  return next;
}

int CurrentRevision() { return Snapshot()->revision; }

}  // namespace

std::string RootedDesignJson() {
  Load();
  std::lock_guard<std::mutex> lock(g_json_mutex);
  return g_json;
}

CefRefPtr<CefDictionaryValue> RootedDesignDocument() {
  return Snapshot()->root;
}

// Dry-run validation. Same rules as a real write, nothing is stored, so any
// caller (module, tool, internal page) can check a document or a patch first.
bool RootedDesignValidate(CefRefPtr<CefDictionaryValue> design,
                          int* revision,
                          std::string* error) {
  Load();
  if (revision) *revision = CurrentRevision();
  if (!design) {
    if (error) *error = "design must be an object";
    return false;
  }
  CefRefPtr<CefDictionaryValue> candidate = design->Copy(false);
  candidate->SetString("api", "rooted.design/v1");
  if (!Validate(candidate, error)) return false;
  return CatalogKeysAreKnown(candidate, error);
}

bool RootedDesignValidatePatch(CefRefPtr<CefDictionaryValue> patch,
                               int* revision,
                               std::string* error) {
  Load();
  if (revision) *revision = CurrentRevision();
  if (!patch) {
    if (error) *error = "patch must be an object";
    return false;
  }
  CefRefPtr<CefDictionaryValue> current = ParseDictionary(g_json);
  if (!current) {
    if (error) *error = "active design is unavailable";
    return false;
  }
  CefRefPtr<CefDictionaryValue> next = current->Copy(false);
  MergeDictionary(next, patch);
  next->SetString("api", "rooted.design/v1");
  if (!Validate(next, error)) return false;
  return CatalogKeysAreKnown(next, error);
}

bool RootedDesignSave(CefRefPtr<CefDictionaryValue> design,
                      int expected_revision,
                      std::string* saved_json,
                      std::string* error) {
  Load();
  if (!Validate(design, error)) return false;
  if (!CatalogKeysAreKnown(design, error)) return false;
  const int current_revision = CurrentRevision();
  if (expected_revision >= 0 && expected_revision != current_revision) {
    if (error) *error = "revision-conflict";
    return false;
  }
  CefRefPtr<CefDictionaryValue> canonical = design->Copy(false);
  canonical->SetString("api", "rooted.design/v1");
  canonical->SetInt("revision", current_revision + 1);
  if (!Write(canonical, saved_json, error)) return false;
  CefRefPtr<CefDictionaryValue> appearance = canonical->GetDictionary("appearance");
  if (appearance)
    RootedStorage::SetAppearance(appearance->GetString("theme"),
                                 appearance->GetString("accent"));
  SyncActiveProfile(canonical);
  return true;
}

bool RootedDesignPatch(CefRefPtr<CefDictionaryValue> patch,
                       int expected_revision,
                       std::string* saved_json,
                       std::string* error) {
  Load();
  if (!patch) { if (error) *error = "patch must be an object"; return false; }
  CefRefPtr<CefDictionaryValue> current = ParseDictionary(g_json);
  if (!current) { if (error) *error = "active design is unavailable"; return false; }
  CefRefPtr<CefDictionaryValue> next = current->Copy(false);
  MergeDictionary(next, patch);
  next->SetString("api", "rooted.design/v1");
  next->SetInt("revision", CurrentRevision());
  return RootedDesignSave(next, expected_revision, saved_json, error);
}

bool RootedDesignReset(int expected_revision,
                       std::string* saved_json,
                       std::string* error) {
  Load();
  const int current_revision = CurrentRevision();
  if (expected_revision >= 0 && expected_revision != current_revision) {
    if (error) *error = "revision-conflict";
    return false;
  }
  CefRefPtr<CefDictionaryValue> fresh = ParseDictionary(kDefaultDesign);
  fresh->SetInt("revision", current_revision + 1);
  if (!Write(fresh, saved_json, error)) return false;
  RootedStorage::SetAppearance("dark", "mint");
  ClearActiveProfile();
  return true;
}

std::string RootedDesignProfilesJson() {
  return PublicProfiles(ProfilesRoot());
}

bool RootedDesignProfileSave(const std::string& requested_id,const std::string& name,
                             CefRefPtr<CefDictionaryValue> design,int expected_revision,
                             std::string* saved_design_json,std::string* profiles_json,std::string* error) {
  Load();
  if (!ProfileNameIsSafe(name)) { if (error) *error = "profile name must be 1 to 120 characters"; return false; }
  const std::string id = requested_id.empty() ? NewProfileId() : requested_id;
  if (!ProfileIdIsSafe(id)) { if (error) *error = "invalid profile id"; return false; }
  const int current_revision=CurrentRevision();if(expected_revision>=0&&expected_revision!=current_revision){if(error)*error="revision-conflict";return false;}
  CefRefPtr<CefDictionaryValue> snapshot = design ? design->Copy(false) : ParseDictionary(g_json);
  if (!snapshot || !Validate(snapshot, error)) return false;
  snapshot->SetInt("revision",current_revision+1);snapshot->SetString("api","rooted.design/v1");
  CefRefPtr<CefDictionaryValue> root = ProfilesRoot();
  CefRefPtr<CefDictionaryValue> previous_root=root->Copy(false);
  CefRefPtr<CefListValue> profiles = root->GetList("profiles");
  int index = FindProfile(profiles, id);
  if (index < 0) {
    if (profiles->GetSize() >= kMaxProfiles) { if (error) *error = "at most 64 design profiles are supported"; return false; }
    index = static_cast<int>(profiles->GetSize());
    profiles->SetDictionary(index, CefDictionaryValue::Create());
  }
  CefRefPtr<CefDictionaryValue> entry = profiles->GetDictionary(index);
  entry->SetString("id", id); entry->SetString("name", name);
  entry->SetDouble("updatedAt", static_cast<double>(std::time(nullptr)));
  entry->SetDictionary("design", snapshot->Copy(false));
  root->SetString("active", id); BumpProfiles(root);
  if (!WriteProfiles(root, error)) return false;
  if(!Write(snapshot,saved_design_json,error)){std::string ignored;WriteProfiles(previous_root,&ignored);return false;}
  if (profiles_json) *profiles_json = PublicProfiles(root);
  return true;
}

bool RootedDesignProfileRename(const std::string& id,
                               const std::string& name,
                               std::string* profiles_json,
                               std::string* error) {
  if (!ProfileIdIsSafe(id) || !ProfileNameIsSafe(name)) { if (error) *error = "invalid profile id or name"; return false; }
  CefRefPtr<CefDictionaryValue> root = ProfilesRoot();
  CefRefPtr<CefListValue> profiles = root->GetList("profiles");
  const int index = FindProfile(profiles, id);
  if (index < 0) { if (error) *error = "profile not found"; return false; }
  CefRefPtr<CefDictionaryValue> entry = profiles->GetDictionary(index);
  entry->SetString("name", name); entry->SetDouble("updatedAt", static_cast<double>(std::time(nullptr)));
  BumpProfiles(root); if (!WriteProfiles(root, error)) return false;
  if (profiles_json) *profiles_json = PublicProfiles(root);
  return true;
}

bool RootedDesignProfileDelete(const std::string& id,
                               std::string* profiles_json,
                               std::string* error) {
  if (!ProfileIdIsSafe(id)) { if (error) *error = "invalid profile id"; return false; }
  CefRefPtr<CefDictionaryValue> root = ProfilesRoot();
  CefRefPtr<CefListValue> profiles = root->GetList("profiles");
  if (FindProfile(profiles, id) < 0) { if (error) *error = "profile not found"; return false; }
  auto next = CefListValue::Create(); int n = 0;
  for (size_t i = 0; i < profiles->GetSize(); ++i) {
    CefRefPtr<CefDictionaryValue> entry = profiles->GetDictionary(i);
    if (entry && entry->GetString("id") != id) next->SetDictionary(n++, entry->Copy(false));
  }
  root->SetList("profiles", next);
  if (root->GetString("active") == id) root->SetString("active", "");
  BumpProfiles(root); if (!WriteProfiles(root, error)) return false;
  if (profiles_json) *profiles_json = PublicProfiles(root);
  return true;
}

bool RootedDesignProfileActivate(const std::string& id,
                                 int expected_design_revision,
                                 std::string* saved_design_json,
                                 std::string* profiles_json,
                                 std::string* error) {
  Load();
  if (!ProfileIdIsSafe(id)) { if (error) *error = "invalid profile id"; return false; }
  CefRefPtr<CefDictionaryValue> root = ProfilesRoot();
  CefRefPtr<CefListValue> profiles = root->GetList("profiles");
  const int index = FindProfile(profiles, id);
  if (index < 0) { if (error) *error = "profile not found"; return false; }
  const int current_revision = CurrentRevision();
  if (expected_design_revision >= 0 && expected_design_revision != current_revision) {
    if (error) *error = "revision-conflict";
    return false;
  }
  CefRefPtr<CefDictionaryValue> design = profiles->GetDictionary(index)->GetDictionary("design");
  if (!design || !Validate(design, error)) return false;
  CefRefPtr<CefDictionaryValue> canonical = design->Copy(false);
  canonical->SetString("api", "rooted.design/v1"); canonical->SetInt("revision", current_revision + 1);
  CefRefPtr<CefDictionaryValue> previous_root=root->Copy(false);
  root->SetString("active", id); BumpProfiles(root);
  if (!WriteProfiles(root, error)) return false;
  if (!Write(canonical, saved_design_json, error)){std::string ignored;WriteProfiles(previous_root,&ignored);return false;}
  CefRefPtr<CefDictionaryValue> appearance = canonical->GetDictionary("appearance");
  if (appearance) RootedStorage::SetAppearance(appearance->GetString("theme"), appearance->GetString("accent"));
  if (profiles_json) *profiles_json = PublicProfiles(root);
  return true;
}

RootedDesignGeometry RootedDesignCurrentGeometry() {
  return Snapshot()->geometry;
}

std::string RootedDesignToken(const std::string& name) {
  CefRefPtr<CefDictionaryValue> root = Snapshot()->root;
  CefRefPtr<CefDictionaryValue> tokens = root ? root->GetDictionary("tokens") : nullptr;
  return tokens && tokens->GetType(name) == VTYPE_STRING
             ? tokens->GetString(name).ToString()
             : std::string();
}

void RootedDesignIconPalette(std::string* foreground,std::string* background){
  const auto snapshot=Snapshot();if(!snapshot->root)return;
  if(foreground)*foreground=snapshot->icon_foreground;if(background)*background=snapshot->icon_background;
}
