#include "ai.h"
#include "memory_store.h"
#include "ai_network.h"
#include "private_store.h"
#include <algorithm>
#include <regex>
#include <map>
#include <memory>
#include <atomic>
#include <deque>
#include "shell.h"
#include "storage.h"
#include <windows.h>
#include <wincrypt.h>
#include <filesystem>
#include <fstream>
#include <set>
#include <vector>
#include <shellapi.h>
#include "mcp.h"
#include <type_traits>
#include "include/cef_parser.h"
namespace {
std::set<std::string> deleted;
std::map<RootedShell*,std::shared_ptr<std::atomic<unsigned>>> searches;
thread_local std::shared_ptr<std::atomic<unsigned>> searchGeneration;
thread_local unsigned searchExpected=0;
bool SearchCancelled(){return searchGeneration&&searchGeneration->load()!=searchExpected;}
std::string JSON(CefRefPtr<CefDictionaryValue> d){auto v=CefValue::Create();v->SetDictionary(d);return CefWriteJSON(v,JSON_WRITER_DEFAULT);}
bool ValidID(const std::string& s){if(s.size()!=36)return false;for(size_t i=0;i<s.size();++i){if(i==8||i==13||i==18||i==23){if(s[i]!='-')return false;}else if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;}return true;}
std::filesystem::path Dir(){return std::filesystem::path(RootedStorage::DataDir())/L"AIChats";}
std::filesystem::path Path(const std::string& id){return Dir()/(CefString(id).ToWString()+L".dpapi");}
// Whole file, no size cap: research chats may be large. Big tool results,
// media and code live in AIChats/<id>/ next to the conversation file.
bool ReadBytes(const std::filesystem::path& path,std::string* data){
  std::ifstream f(path,std::ios::binary);if(!f)return false;
  data->assign((std::istreambuf_iterator<char>(f)),{});return !data->empty();
}
// Why the last write on this thread failed (Windows error code), so the chat
// shows the real reason instead of guessing "no space or no access".
thread_local DWORD lastWriteError=0;
std::string WriteFailure(){return RootedPrivate::ErrorText(lastWriteError);}
bool WriteAtomic(const std::filesystem::path& path,const void* bytes,size_t size){
  lastWriteError=0;
  std::error_code ec;std::filesystem::create_directories(path.parent_path(),ec);if(ec){lastWriteError=static_cast<DWORD>(ec.value());return false;}
  const auto tmp=RootedPrivate::UniqueTemp(path);
  HANDLE file=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(file==INVALID_HANDLE_VALUE){lastWriteError=GetLastError();return false;}
  const char* p=static_cast<const char*>(bytes);size_t left=size;bool ok=true;
  while(ok&&left){DWORD chunk=static_cast<DWORD>(std::min<size_t>(left,64u*1024*1024)),written=0;ok=!!WriteFile(file,p,chunk,&written,nullptr)&&written==chunk;p+=written;left-=written;}
  if(ok)ok=!!FlushFileBuffers(file);
  if(!ok)lastWriteError=GetLastError();
  CloseHandle(file);
  if(!ok){std::filesystem::remove(tmp,ec);return false;}
  DWORD error=0;if(RootedPrivate::ReplaceWithRetry(tmp,path,&error))return true;
  lastWriteError=error;return false;
}
bool ReadProtected(const std::filesystem::path& path,std::string* plain){
  std::string data;if(!ReadBytes(path,&data))return false;
  DATA_BLOB in{static_cast<DWORD>(data.size()),reinterpret_cast<BYTE*>(data.data())},out{};
  if(!CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))return false;
  plain->assign(reinterpret_cast<char*>(out.pbData),out.cbData);SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);return true;
}
bool WriteProtected(const std::filesystem::path& path,std::string& plain){
  DATA_BLOB in{static_cast<DWORD>(plain.size()),reinterpret_cast<BYTE*>(plain.data())},out{};
  const bool encrypted=!!CryptProtectData(&in,L"ROOTED conversation",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out);
  if(!encrypted)lastWriteError=GetLastError();SecureZeroMemory(plain.data(),plain.size());if(!encrypted)return false;
  const bool ok=WriteAtomic(path,out.pbData,out.cbData);LocalFree(out.pbData);return ok;
}
CefRefPtr<CefDictionaryValue> Read(const std::filesystem::path& path){
  std::string plain;if(!ReadProtected(path,&plain))return nullptr;
  auto value=CefParseJSON(plain,JSON_PARSER_RFC);SecureZeroMemory(plain.data(),plain.size());
  return value&&value->GetType()==VTYPE_DICTIONARY?value->GetDictionary()->Copy(false):nullptr;
}
bool Write(const std::filesystem::path& path,CefRefPtr<CefDictionaryValue> d){
  auto plain=JSON(d);return WriteProtected(path,plain);
}
std::filesystem::path ChatDir(const std::string& id){return Dir()/CefString(id).ToWString();}
bool ValidKey(const std::string& k){if(k.size()!=32)return false;for(char c:k)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;return true;}
std::filesystem::path BlobPath(const std::string& id,const std::string& key){return ChatDir(id)/L"blobs"/CefString(key+".dpapi").ToWString();}
std::wstring LowerW(std::wstring w){if(!w.empty())CharLowerBuffW(w.data(),static_cast<DWORD>(w.size()));return w;}
std::wstring ExtOf(const std::wstring& name){const auto dot=name.rfind(L'.');return dot==std::wstring::npos?L"":LowerW(name.substr(dot+1));}
// Media written by the chat itself (screenshots, attached photos): fixed
// picture/video/audio formats only, flat names generated by ai.js.
bool ValidMediaName(const std::string& name){
  static const std::set<std::wstring> ext={L"png",L"jpg",L"jpeg",L"webp",L"gif",L"bmp",L"avif",L"mp4",L"webm",L"mov",L"mkv",L"mp3",L"wav",L"ogg",L"oga",L"opus",L"m4a",L"aac",L"flac"};
  if(name.empty()||name.size()>160||name[0]=='.')return false;
  for(char c:name)if(!((c>='0'&&c<='9')||(c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='.'||c=='-'||c=='_'))return false;
  return ext.count(ExtOf(CefString(name).ToWString()))>0;
}
// Re-inline tool results stored in blobs/ so the panel gets the full chat.
void InlineBlobs(const std::string& id,CefRefPtr<CefDictionaryValue> doc){
  auto ms=doc?doc->GetList("messages"):nullptr;if(!ms)return;
  for(size_t i=0;i<ms->GetSize();++i){
    auto m=ms->GetDictionary(i);if(!m)continue;auto data=m->GetDictionary("data");
    if(!data||data->GetType("__rootedBlob")!=VTYPE_STRING)continue;
    const std::string key=data->GetString("__rootedBlob");std::string text;
    if(ValidKey(key)&&ReadProtected(BlobPath(id,key),&text)){
      auto value=CefParseJSON(text,JSON_PARSER_RFC);SecureZeroMemory(text.data(),text.size());
      if(value){m->SetValue("data",value);continue;}
    }
    auto missing=CefDictionaryValue::Create();missing->SetString("error","Результат инструмента не найден на диске (AIChats/"+id+"/blobs/"+key+".dpapi)");m->SetDictionary("data",missing);
  }
}
}
std::wstring SearchLower(const std::string& s){auto w=CefString(s).ToWString();if(!w.empty())CharLowerBuffW(w.data(),static_cast<DWORD>(w.size()));return w;}
std::string SearchText(CefRefPtr<CefDictionaryValue> doc){std::string text=doc->GetString("title");auto ms=doc->GetList("messages");for(size_t i=0;ms&&i<ms->GetSize();++i){auto m=ms->GetDictionary(i);if(!m)continue;text+="\n"+m->GetString("text").ToString();if(auto data=m->GetDictionary("data"))text+="\n"+JSON(data);if(auto ctx=m->GetDictionary("context"))text+="\n"+JSON(ctx);}return text;}
extern std::wstring DownloadsDir();
bool HandleAIChatsImpl(CefRefPtr<CefDictionaryValue> req,CefRefPtr<AiCallback> cb){
  const std::string cmd=req->GetString("cmd");if(cmd.rfind("aiChat",0)!=0)return false;
  if(cmd=="aiChatsList"||cmd=="aiChatsClear"){
    auto list=CefListValue::Create();int i=0;std::error_code ec;
    if(std::filesystem::exists(Dir(),ec))for(auto const& item:std::filesystem::directory_iterator(Dir(),ec)){
      auto id=item.path().stem().string();if(item.path().extension()!=L".dpapi"||!ValidID(id))continue;
      if(cmd=="aiChatsClear"){if(!RootedMemoryDelete(id)){cb->Failure(-1,"Не удалось удалить память диалога");return true;}RootedNetDeleteChat(id);if(std::filesystem::remove(item.path(),ec))deleted.insert(id);if(ec){cb->Failure(-1,"Не удалось удалить историю");return true;}continue;}
      if(SearchCancelled())break;
      if(i>=200)break;auto d=Read(item.path());if(!d)continue;auto doc=d->GetDictionary("document");if(!doc)continue;
      std::string query=req->GetString("q");if(query.size()>2000){cb->Failure(-2,"Слишком длинный поиск");return true;}
      if(!query.empty()&&SearchLower(SearchText(doc)).find(SearchLower(query))==std::wstring::npos)continue;
      auto row=CefDictionaryValue::Create();row->SetString("id",id);row->SetInt("revision",d->GetInt("revision"));row->SetString("title",doc->GetString("title"));row->SetString("updatedAt",doc->GetString("updatedAt"));
      // History drawer shows a chat as a folder with its sub-agents.
      if(auto agents=doc->GetList("subagents"))row->SetInt("agents",static_cast<int>(agents->GetSize()));
      list->SetDictionary(i++,row);
    }
    if(cmd=="aiChatsClear"&&std::filesystem::exists(Dir(),ec)){
      // Per-chat folders (tool results, media, code) go with the history.
      std::vector<std::filesystem::path> folders;
      for(auto const& item:std::filesystem::directory_iterator(Dir(),ec))if(item.is_directory(ec)&&ValidID(item.path().filename().string()))folders.push_back(item.path());
      for(auto const& folder:folders)std::filesystem::remove_all(folder,ec);
    }
    auto d=CefDictionaryValue::Create();d->SetList("chats",list);cb->Success(JSON(d));return true;
  }
  const std::string id=req->GetString("id");if(!ValidID(id)){cb->Failure(-2,"Некорректный идентификатор диалога");return true;}
  auto old=Read(Path(id));std::error_code ec;
  if(!old&&std::filesystem::exists(Path(id),ec)){cb->Failure(-1,"Диалог не расшифрован: файл сохранён без перезаписи");return true;}
  int revision=old?old->GetInt("revision"):0;
  if(cmd=="aiChatGet"){if(!old){cb->Failure(-1,"Диалог не найден");return true;}InlineBlobs(id,old->GetDictionary("document"));cb->Success(JSON(old));return true;}
  if(cmd=="aiChatBlobGet"){
    const std::string key=req->GetString("key");std::string text;
    if(!ValidKey(key)||!ReadProtected(BlobPath(id,key),&text)){cb->Failure(-1,"Сохранённый результат не найден");return true;}
    auto out=CefDictionaryValue::Create();out->SetString("text",text);SecureZeroMemory(text.data(),text.size());cb->Success(JSON(out));return true;
  }
  if(cmd=="aiChatExport"){
    if(!old){cb->Failure(-1,"Сначала сохраните диалог");return true;}
    const std::string content=req->GetString("markdown");if(content.empty()){cb->Failure(-2,"Пустой экспорт");return true;}
    auto folder=std::filesystem::path(DownloadsDir());std::filesystem::create_directories(folder,ec);if(ec){cb->Failure(-1,"Папка загрузок недоступна");return true;}
    SYSTEMTIME now{};GetLocalTime(&now);wchar_t stamp[40];swprintf_s(stamp,L"ROOTED-chat-%04d%02d%02d-%02d%02d%02d",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond);
    for(int i=0;i<1000;++i){std::wstring name=std::wstring(stamp)+(i?L"-"+std::to_wstring(i):L"")+L".md";auto path=folder/name;
      HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE){if(GetLastError()==ERROR_FILE_EXISTS)continue;cb->Failure(-1,"Не удалось создать файл экспорта");return true;}
      const std::string utf8="\xEF\xBB\xBF"+content;DWORD written=0;bool ok=!!WriteFile(file,utf8.data(),static_cast<DWORD>(utf8.size()),&written,nullptr)&&written==utf8.size()&&FlushFileBuffers(file);CloseHandle(file);if(!ok){DeleteFileW(path.c_str());cb->Failure(-1,"Экспорт не записан полностью");return true;}
      RootedStorage::AddDownload(RootedStorage::NextDownloadId(),CefString(name).ToString(),CefString(path.wstring()).ToString());auto ack=CefDictionaryValue::Create();ack->SetString("name",CefString(name));cb->Success(JSON(ack));return true;
    }cb->Failure(-1,"Слишком много совпадающих имён");return true;
  }
  if(cmd=="aiChatRename"){
    if(!old||req->GetInt("revision")!=revision||deleted.count(id)){cb->Failure(-9,"Диалог изменён или удалён. Обновите историю.");return true;}
    std::string title=req->GetString("title");if(title.empty()||title.size()>480){cb->Failure(-2,"Название: 1–120 символов");return true;}auto doc=old->GetDictionary("document");if(!doc){cb->Failure(-1,"Повреждённая структура диалога; файл не изменён");return true;}doc->SetString("title",title);old->SetInt("revision",revision+1);if(!Write(Path(id),old)){cb->Failure(-1,"Не удалось переименовать диалог: "+WriteFailure());return true;}auto ack=CefDictionaryValue::Create();ack->SetInt("revision",revision+1);cb->Success(JSON(ack));return true;
  }
  if(cmd=="aiChatDraft"){
    if(!old||deleted.count(id)||req->GetInt("revision")!=revision){cb->Failure(-9,"Диалог изменён или удалён. Откройте его заново.");return true;}
    auto document=old->GetDictionary("document");
    const std::string draft=req->GetString("draft");
    if(!document||draft.size()>128000){cb->Failure(-2,"Некорректный черновик");return true;}
    document->SetString("draft",draft);document->SetString("updatedAt",req->GetString("updatedAt"));
    old->SetInt("revision",revision+1);
    if(!Write(Path(id),old)){cb->Failure(-1,"Не удалось сохранить черновик: "+WriteFailure());return true;}
    auto ack=CefDictionaryValue::Create();ack->SetInt("revision",revision+1);cb->Success(JSON(ack));return true;
  }
  if(cmd=="aiChatPut"||cmd=="aiChatDelete"){
    if(req->GetInt("revision")!=revision||deleted.count(id)){cb->Failure(-9,"Диалог изменён или удалён в другом окне. Откройте его заново.");return true;}
    if(cmd=="aiChatDelete"){if(!RootedMemoryDelete(id)){cb->Failure(-1,"Не удалось удалить память диалога");return true;}RootedNetDeleteChat(id);std::filesystem::remove(Path(id),ec);if(ec){cb->Failure(-1,"Ошибка удаления диалога");return true;}std::filesystem::remove_all(ChatDir(id),ec);deleted.insert(id);cb->Success("{}");return true;}
    if(!old){size_t total=0;std::error_code countError;if(std::filesystem::exists(Dir(),countError))for(const auto& entry:std::filesystem::directory_iterator(Dir()))if(entry.path().extension()==L".dpapi"&&ValidID(entry.path().stem().string()))++total;if(total>=200){cb->Failure(-2,"Максимум 200 диалогов: удалите ненужные вручную");return true;}}
    auto document=req->GetDictionary("document");if(!document||!document->GetList("messages")){cb->Failure(-2,"Некорректная структура диалога");return true;}
    // Large tool results arrive once as blobs (encrypted like the chat) and
    // photos/screenshots as plain media files; the document only references
    // them. Both are written before the document, so a reference never
    // points at a file that is not on disk.
    if(auto blobs=req->GetList("blobs"))for(size_t i=0;i<blobs->GetSize();++i){
      auto b=blobs->GetDictionary(i);const std::string key=b?b->GetString("key").ToString():"";
      if(!ValidKey(key)){cb->Failure(-2,"Некорректный ключ результата инструмента");return true;}
      const auto path=BlobPath(id,key);if(std::filesystem::exists(path,ec))continue;
      std::string text=b->GetString("text");
      if(!WriteProtected(path,text)){cb->Failure(-1,"Не удалось записать результат инструмента на диск (AIChats/"+id+"/blobs): "+WriteFailure());return true;}
    }
    if(auto media=req->GetList("media"))for(size_t i=0;i<media->GetSize();++i){
      auto m=media->GetDictionary(i);const std::string name=m?m->GetString("name").ToString():"";
      if(!ValidMediaName(name)){cb->Failure(-2,"Некорректное имя медиафайла");return true;}
      const auto path=ChatDir(id)/L"media"/CefString(name).ToWString();if(std::filesystem::exists(path,ec))continue;
      auto bytes=CefBase64Decode(m->GetString("base64"));
      if(!bytes||!bytes->GetSize()){cb->Failure(-2,"Пустой медиафайл: "+name);return true;}
      std::vector<char> raw(bytes->GetSize());bytes->GetData(raw.data(),raw.size(),0);
      if(!WriteAtomic(path,raw.data(),raw.size())){cb->Failure(-1,"Не удалось записать медиафайл на диск: "+name+": "+WriteFailure());return true;}
    }
    auto d=CefDictionaryValue::Create();d->SetInt("version",2);d->SetInt("revision",revision+1);d->SetDictionary("document",document);
    if(!Write(Path(id),d)){cb->Failure(-1,"Не удалось записать диалог на диск (AIChats): "+WriteFailure());return true;}
    auto ack=CefDictionaryValue::Create();ack->SetInt("revision",revision+1);cb->Success(JSON(ack));return true;
  }
  cb->Failure(-2,"Неизвестная операция с диалогом");return true;
}

namespace {
// Single FIFO shared by all windows. No concurrent revision checks, writes or
// deletes. Work touching memory/download UI state stays on UI; chat I/O does not.
struct ChatJob {
  CefRefPtr<CefDictionaryValue> request; CefRefPtr<AiCallback> callback;
  std::shared_ptr<std::atomic<unsigned>> generation; unsigned expected=0;
};
std::deque<ChatJob> chatJobs;
bool chatJobRunning = false;
void StartChatJob();
void FinishChatJob() { chatJobs.pop_front(); chatJobRunning = false; StartChatJob(); }
class ChatReply : public AiCallback {
 public:
  explicit ChatReply(CefRefPtr<AiCallback> callback) : callback_(callback) {}
  void Success(const CefString& value) override {
    CefPostTask(TID_UI, base::BindOnce(&ChatReply::Deliver, callback_, 0, value.ToString()));
  }
  void Success(const void* data, size_t size) override {
    Success(std::string(static_cast<const char*>(data), size));
  }
  void Failure(int code, const CefString& value) override {
    CefPostTask(TID_UI, base::BindOnce(&ChatReply::Deliver, callback_, code ? code : -1, value.ToString()));
  }
 private:
  static void Deliver(CefRefPtr<AiCallback> callback, int code, std::string text) {
    if (code) callback->Failure(code, text); else callback->Success(text);
    FinishChatJob();
  }
  CefRefPtr<AiCallback> callback_;
  IMPLEMENT_REFCOUNTING(ChatReply);
};
static_assert(!std::is_abstract_v<ChatReply>, "ChatReply must implement every method in the actual CEF Callback interface");
void RunChatJob(CefRefPtr<CefDictionaryValue> req, CefRefPtr<AiCallback> reply) {
  try { HandleAIChatsImpl(req, reply); }
  catch (...) { reply->Failure(-1, "Ошибка хранилища диалогов; проверьте сохранение"); }
}
void StartChatJob() {
  if (chatJobRunning || chatJobs.empty()) return;
  chatJobRunning = true;
  auto job = chatJobs.front();
  CefRefPtr<AiCallback> reply = new ChatReply(job.callback);
  const std::string cmd = job.request->GetString("cmd");
  if (cmd == "aiChatPut" || cmd == "aiChatDraft" || cmd == "aiChatGet" || cmd == "aiChatsList" || cmd == "aiChatBlobGet") {
    // AiRunWorker is UI-owned and shutdown joins all accepted I/O work.
    AiRunWorker([job,reply] {
      searchGeneration=job.generation;searchExpected=job.expected;
      if(SearchCancelled())reply->Success("{\"chats\":[],\"cancelled\":true}");
      else RunChatJob(job.request,reply);
      searchGeneration.reset();
    });
  } else {
    // No worker is touching chat files now. Export registers downloads and
    // delete/clear touch the existing UI-owned memory store.
    RunChatJob(job.request, reply);
  }
}
}
namespace {
// Replies from a worker thread on the UI thread (no chat-queue bookkeeping).
class UiReply : public AiCallback {
 public:
  explicit UiReply(CefRefPtr<AiCallback> callback) : callback_(callback) {}
  void Success(const CefString& value) override {
    CefPostTask(TID_UI, base::BindOnce(&UiReply::Deliver, callback_, 0, value.ToString()));
  }
  void Success(const void* data, size_t size) override {
    Success(std::string(static_cast<const char*>(data), size));
  }
  void Failure(int code, const CefString& value) override {
    CefPostTask(TID_UI, base::BindOnce(&UiReply::Deliver, callback_, code ? code : -1, value.ToString()));
  }
 private:
  static void Deliver(CefRefPtr<AiCallback> callback, int code, std::string text) {
    if (code) callback->Failure(code, text); else callback->Success(text);
  }
  CefRefPtr<AiCallback> callback_;
  IMPLEMENT_REFCOUNTING(UiReply);
};
static_assert(!std::is_abstract_v<UiReply>, "UiReply must implement every method in the actual CEF Callback interface");

// AIChats/<id>/code: the agent may only save, list and read files here.
// Nothing in ROOTED opens, runs or unpacks them (file tools are confined to
// the MCP workspace/Downloads, tabs accept only HTTP(S)). Formats that Windows
// runs on double click are refused; every saved file gets Mark-of-the-Web so
// SmartScreen/Office treat a manual launch as a download. .js is allowed by
// the owner's decision.
const std::set<std::wstring>& BlockedCodeExtensions() {
  static const std::set<std::wstring> blocked = {
      L"exe", L"com", L"scr", L"pif", L"msi", L"msp", L"mst", L"msu", L"bat", L"cmd", L"lnk", L"url",
      L"hta", L"reg", L"vbs", L"vbe", L"vb", L"jse", L"wsf", L"wsh", L"wsc", L"ws", L"sct", L"ps1",
      L"ps1xml", L"ps2", L"ps2xml", L"psc1", L"psc2", L"psm1", L"psd1", L"msh", L"msh1", L"msh2",
      L"mshxml", L"msh1xml", L"msh2xml", L"cpl", L"inf", L"ins", L"isp", L"scf", L"msc", L"shb", L"shs",
      L"application", L"appref-ms", L"appinstaller", L"appx", L"appxbundle", L"msix", L"msixbundle",
      L"gadget", L"jar", L"dll", L"sys", L"ocx", L"drv", L"xll", L"xbap", L"chm", L"hlp", L"website",
      L"library-ms", L"search-ms", L"searchconnector-ms", L"settingcontent-ms", L"diagcab", L"theme",
      L"themepack", L"iso", L"img", L"vhd", L"vhdx"};
  return blocked;
}
bool CodeRelative(const std::string& name, std::filesystem::path* rel, std::string* why) {
  std::wstring w = CefString(name).ToWString();
  for (auto& c : w) if (c == L'\\') c = L'/';
  if (w.empty() || w.size() > 240) { *why = "Имя файла: от 1 до 240 символов"; return false; }
  if (w[0] == L'/') { *why = "Нужен относительный путь внутри папки code"; return false; }
  static const std::set<std::wstring> devices = {L"con", L"prn", L"aux", L"nul", L"com1", L"com2", L"com3", L"com4", L"com5", L"com6", L"com7", L"com8", L"com9", L"lpt1", L"lpt2", L"lpt3", L"lpt4", L"lpt5", L"lpt6", L"lpt7", L"lpt8", L"lpt9"};
  std::filesystem::path out;
  size_t start = 0;
  while (true) {
    const size_t slash = w.find(L'/', start);
    const std::wstring part = w.substr(start, slash == std::wstring::npos ? std::wstring::npos : slash - start);
    if (part.empty() || part == L"." || part == L"..") { *why = "Некорректный путь: пустые сегменты, «.» и «..» запрещены"; return false; }
    for (wchar_t c : part) if (c < 32 || wcschr(L"<>:\"|?*", c)) { *why = "Недопустимый символ в имени (< > : \" | ? *)"; return false; }
    if (part.back() == L'.' || part.back() == L' ') { *why = "Имя не может заканчиваться точкой или пробелом"; return false; }
    if (devices.count(LowerW(part.substr(0, part.find(L'.'))))) { *why = "Зарезервированное имя Windows"; return false; }
    out /= part;
    if (slash == std::wstring::npos) break;
    start = slash + 1;
  }
  const std::wstring ext = ExtOf(out.filename().wstring());
  if (BlockedCodeExtensions().count(ext)) { *why = "Формат ." + CefString(ext).ToString() + " не сохраняется: Windows запускает его двойным кликом"; return false; }
  *rel = out;
  return true;
}
void MarkFromInternet(const std::filesystem::path& path) {
  const std::wstring stream = path.wstring() + L":Zone.Identifier";
  HANDLE h = CreateFileW(stream.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  static const char zone[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
  DWORD written = 0;
  WriteFile(h, zone, sizeof(zone) - 1, &written, nullptr);
  CloseHandle(h);
}
std::string Generic(const std::filesystem::path& p) { return CefString(p.generic_wstring()).ToString(); }
bool Inside(const std::filesystem::path& path, const std::filesystem::path& root) {
  std::error_code ec;
  const auto a = LowerW(std::filesystem::weakly_canonical(path, ec).wstring());
  const auto b = LowerW(std::filesystem::weakly_canonical(root, ec).wstring());
  return !ec && a.size() > b.size() && a.compare(0, b.size(), b) == 0 && (a[b.size()] == L'\\' || a[b.size()] == L'/');
}
void RunCodeOp(CefRefPtr<CefDictionaryValue> req, CefRefPtr<AiCallback> reply) {
  const std::string id = req->GetString("id"), op = req->GetString("op");
  if (!ValidID(id)) { reply->Failure(-2, "Некорректный идентификатор диалога"); return; }
  const auto root = ChatDir(id) / L"code";
  std::error_code ec;
  auto out = CefDictionaryValue::Create();
  out->SetString("folder", CefString(root.wstring()));
  if (op == "list") {
    auto files = CefListValue::Create();
    bool truncated = false;
    if (std::filesystem::exists(root, ec))
      for (auto it = std::filesystem::recursive_directory_iterator(root, std::filesystem::directory_options::skip_permission_denied, ec);
           !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        if (files->GetSize() >= 5000) { truncated = true; break; }
        auto row = CefDictionaryValue::Create();
        row->SetString("name", Generic(std::filesystem::relative(it->path(), root, ec)));
        row->SetDouble("size", static_cast<double>(it->file_size(ec)));
        files->SetDictionary(files->GetSize(), row);
      }
    out->SetList("files", files);
    out->SetBool("truncated", truncated);
    reply->Success(JSON(out));
    return;
  }
  std::filesystem::path rel;
  std::string why;
  if (!CodeRelative(req->GetString("name"), &rel, &why)) { reply->Failure(-2, why); return; }
  auto target = root / rel;
  if (op == "save") {
    std::string bytes;
    if (req->GetType("base64") == VTYPE_STRING) {
      auto bin = CefBase64Decode(req->GetString("base64"));
      if (!bin) { reply->Failure(-2, "base64 не декодируется"); return; }
      bytes.resize(bin->GetSize());
      if (!bytes.empty()) bin->GetData(bytes.data(), bytes.size(), 0);
    } else {
      bytes = req->GetString("text").ToString();
    }
    if (!req->GetBool("overwrite") && std::filesystem::exists(target, ec)) {
      const std::wstring stem = target.stem().wstring(), ext = target.extension().wstring();
      for (int i = 1; i < 10000 && std::filesystem::exists(target, ec); ++i)
        target = target.parent_path() / (stem + L"-" + std::to_wstring(i) + ext);
    }
    std::filesystem::create_directories(root, ec);
    if (!Inside(target, root)) { reply->Failure(-2, "Путь выходит за папку code"); return; }
    if (!WriteAtomic(target, bytes.data(), bytes.size())) { reply->Failure(-1, "Не удалось записать файл в папку code"); return; }
    MarkFromInternet(target);
    out->SetString("name", Generic(std::filesystem::relative(target, root, ec)));
    out->SetString("path", CefString(target.wstring()));
    out->SetDouble("size", static_cast<double>(bytes.size()));
    out->SetString("note", "Файл только сохранён: ROOTED его не запускает и не распаковывает. Открыть папку можно из меню чата → «Данные и память чатов».");
    reply->Success(JSON(out));
    return;
  }
  if (op == "read") {
    if (!Inside(target, root) || !std::filesystem::is_regular_file(target, ec)) { reply->Failure(-1, "Файл не найден в папке code: " + Generic(rel)); return; }
    const auto size = std::filesystem::file_size(target, ec);
    out->SetString("name", Generic(rel));
    out->SetDouble("size", static_cast<double>(size));
    static const std::set<std::wstring> archives = {L"zip", L"rar", L"7z", L"tar", L"gz", L"tgz", L"bz2", L"tbz2", L"xz", L"txz", L"cab", L"apk", L"ipa"};
    if (archives.count(ExtOf(target.filename().wstring())) || req->GetBool("list")) {
      std::string listing, error;
      if (!RootedArchiveListing(target.wstring(), &listing, &error)) { reply->Failure(-1, error); return; }
      if (listing.size() > 200000) { listing.resize(200000); listing += "\n…(обрезано)"; }
      out->SetBool("archive", true);
      out->SetString("listing", RootedCleanUtf8(listing));
      if (!error.empty()) out->SetString("error", error);
      out->SetString("note", "Только список содержимого: архив не распаковывается.");
      reply->Success(JSON(out));
      return;
    }
    auto num = [&](const char* k, double d) { const auto t = req->GetType(k); return t == VTYPE_INT ? req->GetInt(k) : t == VTYPE_DOUBLE ? req->GetDouble(k) : d; };
    const uintmax_t offset = static_cast<uintmax_t>((std::max)(0.0, num("offset", 0)));
    const size_t max = static_cast<size_t>((std::clamp)(num("maxBytes", 200000), 1000.0, 2000000.0));
    std::ifstream f(target, std::ios::binary);
    if (!f) { reply->Failure(-1, "Не удалось открыть файл"); return; }
    f.seekg(static_cast<std::streamoff>(offset));
    std::string chunk(max, '\0');
    f.read(chunk.data(), static_cast<std::streamsize>(max));
    chunk.resize(static_cast<size_t>(f.gcount()));
    if (chunk.find('\0') != std::string::npos) {
      out->SetBool("binary", true);
      out->SetString("hint", "Двоичный файл: текст не показывается. Для архивов передай list:true.");
    } else {
      out->SetString("text", RootedCleanUtf8(chunk));
      out->SetDouble("offset", static_cast<double>(offset));
      const uintmax_t next = offset + chunk.size();
      if (next < size) out->SetDouble("nextOffset", static_cast<double>(next));
      out->SetBool("truncated", next < size);
    }
    reply->Success(JSON(out));
    return;
  }
  reply->Failure(-2, "op: save | list | read");
}
}  // namespace

void CancelChatSearch(RootedShell* owner) {
  if(owner){auto it=searches.find(owner);if(it!=searches.end()){++*it->second;searches.erase(it);}}
  else{for(auto& [s,g]:searches)++*g;searches.clear();}
}
bool HandleAIChats(CefRefPtr<CefDictionaryValue> req, CefRefPtr<AiCallback> cb, RootedShell* owner) {
  const std::string cmd = req->GetString("cmd");
  if (cmd.rfind("aiChat",0) != 0) return false;
  if (cmd == "aiChatCode") {
    // Separate from the chat FIFO: an archive listing must not delay saves.
    CefRefPtr<AiCallback> reply = new UiReply(cb);
    AiRunWorker([req, reply] {
      try { RunCodeOp(req, reply); }
      catch (...) { reply->Failure(-1, "Ошибка папки code"); }
    });
    return true;
  }
  if (cmd == "aiChatsOpenFolder") {
    // Only the user's menu click sends this; the model has no tool for it.
    std::error_code ec;
    // A rich «file» card may ask for its own chat folder (AIChats/<id>).
    const std::string id = req->GetString("id");
    auto dir = Dir();
    if (ValidID(id) && std::filesystem::is_directory(ChatDir(id), ec)) dir = ChatDir(id);
    std::filesystem::create_directories(dir, ec);
    ::ShellExecuteW(nullptr, L"explore", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    cb->Success("{}");
    return true;
  }
  ChatJob job{req,cb};
  if(cmd=="aiChatsList"){
    auto& generation=searches[owner];if(!generation)generation=std::make_shared<std::atomic<unsigned>>(0);
    job.generation=generation;job.expected=++*generation;
  }
  chatJobs.push_back(std::move(job));
  StartChatJob();
  return true;
}
