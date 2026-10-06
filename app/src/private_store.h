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
// Atomic replace that survives short-lived locks. Antivirus, Windows Search
// and cloud-sync clients (OneDrive, Яндекс Диск…) open freshly written files
// for a moment; MoveFileEx then fails with ACCESS_DENIED/SHARING_VIOLATION
// although disk and permissions are fine. Each write uses its own temp name
// (a locked old .tmp never blocks the next save) and the rename is retried
// for about two seconds before it is reported, with the real Windows reason.
inline std::filesystem::path UniqueTemp(const std::filesystem::path& path){
 static volatile LONG counter=0;auto tmp=path;
 tmp+=L"."+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(InterlockedIncrement(&counter))+L".tmp";return tmp;
}
inline bool TransientLock(DWORD e){return e==ERROR_ACCESS_DENIED||e==ERROR_SHARING_VIOLATION||e==ERROR_LOCK_VIOLATION||e==ERROR_USER_MAPPED_FILE||e==ERROR_DELETE_PENDING;}
inline bool ReplaceWithRetry(const std::filesystem::path& tmp,const std::filesystem::path& path,DWORD* error=nullptr){
 DWORD e=0;
 for(int attempt=0;attempt<16;++attempt){
  if(MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
  e=GetLastError();
  if(e==ERROR_ACCESS_DENIED&&ReplaceFileW(path.c_str(),tmp.c_str(),nullptr,REPLACEFILE_IGNORE_MERGE_ERRORS,nullptr,nullptr))return true;
  if(!TransientLock(e))break;
  Sleep(static_cast<DWORD>(attempt<4?20:attempt<10?80:250));
 }
 if(error)*error=e;std::error_code ec;std::filesystem::remove(tmp,ec);return false;
}
inline std::string ErrorText(DWORD e){
 if(!e)return "неизвестная ошибка";
 wchar_t* text=nullptr;
 const DWORD n=FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER|FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,e,0,reinterpret_cast<wchar_t*>(&text),0,nullptr);
 std::wstring w=n&&text?std::wstring(text,n):L"";if(text)LocalFree(text);
 while(!w.empty()&&(w.back()==L'\r'||w.back()==L'\n'||w.back()==L' '||w.back()==L'.'))w.pop_back();
 if(w.empty())w=L"ошибка Windows";
 return CefString(w).ToString()+" (код "+std::to_string(e)+")";
}
inline bool Write(const std::filesystem::path& path,CefRefPtr<CefDictionaryValue> d){
 std::string plain=Json(d);if(plain.size()>30*1024*1024){SecureZeroMemory(plain.data(),plain.size());return false;}
 DATA_BLOB in{static_cast<DWORD>(plain.size()),reinterpret_cast<BYTE*>(plain.data())},out{};
 bool encrypted=!!CryptProtectData(&in,L"ROOTED private settings",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out);SecureZeroMemory(plain.data(),plain.size());if(!encrypted)return false;
 std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);if(ec){SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);return false;}
 auto tmp=UniqueTemp(path);std::ofstream f(tmp,std::ios::binary|std::ios::trunc);f.write(reinterpret_cast<char*>(out.pbData),out.cbData);f.flush();bool ok=bool(f);f.close();ok=ok&&!f.fail();SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);
 if(!ok){std::filesystem::remove(tmp,ec);return false;}return ReplaceWithRetry(tmp,path);
}
inline double Number(CefRefPtr<CefDictionaryValue> d,const char* key){if(!d)return 0;auto t=d->GetType(key);return t==VTYPE_INT?d->GetInt(key):t==VTYPE_DOUBLE?d->GetDouble(key):0;}
}
