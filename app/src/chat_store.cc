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
CefRefPtr<CefDictionaryValue> Read(const std::filesystem::path& path){
  std::error_code ec;auto size=std::filesystem::file_size(path,ec);if(ec||size>40*1024*1024)return nullptr;
  std::ifstream f(path,std::ios::binary);std::string data((std::istreambuf_iterator<char>(f)),{});if(data.empty())return nullptr;
  DATA_BLOB in{static_cast<DWORD>(data.size()),reinterpret_cast<BYTE*>(data.data())},out{};
  if(!CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))return nullptr;
  auto value=CefParseJSON(std::string(reinterpret_cast<char*>(out.pbData),out.cbData),JSON_PARSER_RFC);SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);
  return value&&value->GetType()==VTYPE_DICTIONARY?value->GetDictionary()->Copy(false):nullptr;
}
bool Write(const std::filesystem::path& path,CefRefPtr<CefDictionaryValue> d){
  auto plain=JSON(d);if(plain.size()>32*1024*1024)return false;
  DATA_BLOB in{static_cast<DWORD>(plain.size()),reinterpret_cast<BYTE*>(plain.data())},out{};
  if(!CryptProtectData(&in,L"ROOTED conversation",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))return false;
  std::error_code ec;std::filesystem::create_directories(Dir(),ec);if(ec){LocalFree(out.pbData);return false;}
  auto tmp=path;tmp+=L".tmp";std::ofstream f(tmp,std::ios::binary|std::ios::trunc);f.write(reinterpret_cast<char*>(out.pbData),out.cbData);f.flush();bool ok=bool(f);f.close();SecureZeroMemory(plain.data(),plain.size());LocalFree(out.pbData);
  return ok&&MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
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
      auto row=CefDictionaryValue::Create();row->SetString("id",id);row->SetInt("revision",d->GetInt("revision"));row->SetString("title",doc->GetString("title"));row->SetString("updatedAt",doc->GetString("updatedAt"));list->SetDictionary(i++,row);
    }
    auto d=CefDictionaryValue::Create();d->SetList("chats",list);cb->Success(JSON(d));return true;
  }
  const std::string id=req->GetString("id");if(!ValidID(id)){cb->Failure(-2,"Некорректный идентификатор диалога");return true;}
  auto old=Read(Path(id));std::error_code ec;
  if(!old&&std::filesystem::exists(Path(id),ec)){cb->Failure(-1,"Диалог не расшифрован: файл сохранён без перезаписи");return true;}
  int revision=old?old->GetInt("revision"):0;
  if(cmd=="aiChatGet"){if(!old){cb->Failure(-1,"Диалог не найден");return true;}cb->Success(JSON(old));return true;}
  if(cmd=="aiChatExport"){
    if(!old){cb->Failure(-1,"Сначала сохраните диалог");return true;}
    const std::string content=req->GetString("markdown");if(content.empty()||content.size()>32*1024*1024){cb->Failure(-2,"Экспорт превышает 32 МБ");return true;}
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
    std::string title=req->GetString("title");if(title.empty()||title.size()>480){cb->Failure(-2,"Название: 1–120 символов");return true;}auto doc=old->GetDictionary("document");if(!doc){cb->Failure(-1,"Повреждённая структура диалога; файл не изменён");return true;}doc->SetString("title",title);old->SetInt("revision",revision+1);if(!Write(Path(id),old)){cb->Failure(-1,"Не удалось переименовать диалог");return true;}auto ack=CefDictionaryValue::Create();ack->SetInt("revision",revision+1);cb->Success(JSON(ack));return true;
  }
  if(cmd=="aiChatDraft"){
    if(!old||deleted.count(id)||req->GetInt("revision")!=revision){cb->Failure(-9,"Диалог изменён или удалён. Откройте его заново.");return true;}
    auto document=old->GetDictionary("document");
    const std::string draft=req->GetString("draft");
    if(!document||draft.size()>128000){cb->Failure(-2,"Некорректный черновик");return true;}
    document->SetString("draft",draft);document->SetString("updatedAt",req->GetString("updatedAt"));
    old->SetInt("revision",revision+1);
    if(!Write(Path(id),old)){cb->Failure(-1,"Не удалось сохранить черновик");return true;}
    auto ack=CefDictionaryValue::Create();ack->SetInt("revision",revision+1);cb->Success(JSON(ack));return true;
  }
  if(cmd=="aiChatPut"||cmd=="aiChatDelete"){
    if(req->GetInt("revision")!=revision||deleted.count(id)){cb->Failure(-9,"Диалог изменён или удалён в другом окне. Откройте его заново.");return true;}
    if(cmd=="aiChatDelete"){if(!RootedMemoryDelete(id)){cb->Failure(-1,"Не удалось удалить память диалога");return true;}RootedNetDeleteChat(id);std::filesystem::remove(Path(id),ec);if(ec){cb->Failure(-1,"Ошибка удаления диалога");return true;}deleted.insert(id);cb->Success("{}");return true;}
    if(!old){size_t total=0;std::error_code countError;if(std::filesystem::exists(Dir(),countError))for(const auto& entry:std::filesystem::directory_iterator(Dir()))if(entry.path().extension()==L".dpapi"&&ValidID(entry.path().stem().string()))++total;if(total>=200){cb->Failure(-2,"Максимум 200 диалогов: удалите ненужные вручную");return true;}}
    auto document=req->GetDictionary("document");if(!document||!document->GetList("messages")||document->GetList("messages")->GetSize()>4000){cb->Failure(-2,"Неподдерживаемый размер диалога");return true;}
    auto d=CefDictionaryValue::Create();d->SetInt("version",2);d->SetInt("revision",revision+1);d->SetDictionary("document",document);
    if(!Write(Path(id),d)){cb->Failure(-1,"Не удалось сохранить диалог (лимит 32 МБ)");return true;}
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
  if (cmd == "aiChatPut" || cmd == "aiChatDraft" || cmd == "aiChatGet" || cmd == "aiChatsList") {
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
void CancelChatSearch(RootedShell* owner) {
  if(owner){auto it=searches.find(owner);if(it!=searches.end()){++*it->second;searches.erase(it);}}
  else{for(auto& [s,g]:searches)++*g;searches.clear();}
}
bool HandleAIChats(CefRefPtr<CefDictionaryValue> req, CefRefPtr<AiCallback> cb, RootedShell* owner) {
  const std::string cmd = req->GetString("cmd");
  if (cmd.rfind("aiChat",0) != 0) return false;
  ChatJob job{req,cb};
  if(cmd=="aiChatsList"){
    auto& generation=searches[owner];if(!generation)generation=std::make_shared<std::atomic<unsigned>>(0);
    job.generation=generation;job.expected=++*generation;
  }
  chatJobs.push_back(std::move(job));
  StartChatJob();
  return true;
}
