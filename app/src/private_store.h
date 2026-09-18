#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <filesystem>
#include <fstream>
#include <string>
#include "include/cef_parser.h"
#include "include/cef_values.h"
// Native-only storage. There is no model-facing file/decryption command.
namespace RootedPrivate {
inline std::string Json(CefRefPtr<CefDictionaryValue> d){auto v=CefValue::Create();v->SetDictionary(d);return CefWriteJSON(v,JSON_WRITER_DEFAULT);}
inline CefRefPtr<CefDictionaryValue> Parse(const std::string& text){auto v=CefParseJSON(text,JSON_PARSER_RFC);return v&&v->GetType()==VTYPE_DICTIONARY?v->GetDictionary()->Copy(false):nullptr;}
inline CefRefPtr<CefDictionaryValue> Read(const std::filesystem::path& path,bool& healthy){
 healthy=true;std::error_code ec;const bool exists=std::filesystem::exists(path,ec);if(ec){healthy=false;return nullptr;}if(!exists)return CefDictionaryValue::Create();
 auto size=std::filesystem::file_size(path,ec);if(ec||!size||size>32*1024*1024){healthy=false;return nullptr;}
 std::ifstream f(path,std::ios::binary);if(!f){healthy=false;return nullptr;}std::string bytes((std::istreambuf_iterator<char>(f)),{});if(f.bad()||bytes.size()!=size){healthy=false;return nullptr;}
 DATA_BLOB in{static_cast<DWORD>(bytes.size()),reinterpret_cast<BYTE*>(bytes.data())},out{};
 if(!CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)){healthy=false;return nullptr;}
 std::string plain(reinterpret_cast<char*>(out.pbData),out.cbData);SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);
 auto result=Parse(plain);SecureZeroMemory(plain.data(),plain.size());healthy=!!result;return result;
}
inline bool Write(const std::filesystem::path& path,CefRefPtr<CefDictionaryValue> d){
 std::string plain=Json(d);if(plain.size()>30*1024*1024){SecureZeroMemory(plain.data(),plain.size());return false;}
 DATA_BLOB in{static_cast<DWORD>(plain.size()),reinterpret_cast<BYTE*>(plain.data())},out{};
 bool encrypted=!!CryptProtectData(&in,L"ROOTED private settings",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out);SecureZeroMemory(plain.data(),plain.size());if(!encrypted)return false;
 std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);if(ec){SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);return false;}
 auto tmp=path;tmp+=L".tmp";std::ofstream f(tmp,std::ios::binary|std::ios::trunc);f.write(reinterpret_cast<char*>(out.pbData),out.cbData);f.flush();bool ok=bool(f);f.close();ok=ok&&!f.fail();SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);
 if(ok)ok=!!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);if(!ok)std::filesystem::remove(tmp,ec);return ok;
}
inline double Number(CefRefPtr<CefDictionaryValue> d,const char* key){if(!d)return 0;auto t=d->GetType(key);return t==VTYPE_INT?d->GetInt(key):t==VTYPE_DOUBLE?d->GetDouble(key):0;}
}
