#include "telegram_media.h"
#include "telegram_media_protocol.h"
#include "shell.h"
#include "private_store.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_helpers.h"
#include "include/base/cef_bind.h"
#include <shobjidl.h>
#include <filesystem>
#include <regex>
namespace {
template<class T>struct Com {T* p=nullptr;~Com(){if(p)p->Release();}};
struct File {HANDLE h=INVALID_HANDLE_VALUE;~File(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}};
struct Wipe {std::string& s;~Wipe(){SecureZeroMemory(s.data(),s.size());}};
struct Modal {Modal(){CefSetOSModalLoop(true);}~Modal(){CefSetOSModalLoop(false);}};
void Reply(HWND owner,CefRefPtr<AiCallback> cb,std::string result,std::string error){
 if(!RootedShell::ForWindow(owner))return;
 if(error.empty())cb->Success(result);else cb->Failure(-2,error);
}
std::string Boundary(){
 GUID id{};if(FAILED(CoCreateGuid(&id)))throw std::runtime_error("Не удалось создать ID отправки");
 constexpr char hex[]="0123456789abcdef";std::string value="ROOTED-";
 for(auto c:std::string(reinterpret_cast<const char*>(&id),sizeof(id))){auto b=static_cast<unsigned char>(c);value+=hex[b>>4];value+=hex[b&15];}return value;
}
void UploadFile(HWND owner,std::shared_ptr<File> file,std::uint64_t size,std::string name,
    rooted::telegram::Upload upload,std::string caption,CefRefPtr<CefDictionaryValue> config,
    std::shared_ptr<RootedHttpRun> configRun,std::shared_ptr<RootedHttpRun> taskRun,CefRefPtr<AiCallback> cb){
 std::string error,result;bool attempted=false;
 try{
  auto cancelled=[&]{return taskRun->cancel||configRun->cancel;};
  if(cancelled())throw std::runtime_error("Отправка отменена до передачи файла");
  std::string bytes(static_cast<size_t>(size),'\0');Wipe wipeBytes{bytes};size_t offset=0;
  while(offset<bytes.size()){
   if(cancelled())throw std::runtime_error("Отправка отменена до передачи файла");
   DWORD count=0,want=static_cast<DWORD>((std::min)(bytes.size()-offset,size_t(1024*1024)));
   if(!ReadFile(file->h,bytes.data()+offset,want,&count,nullptr)||!count)throw std::runtime_error("Не удалось прочитать выбранный файл; ничего не отправлено");offset+=count;
  }
  std::string token=config->GetString("token");Wipe wipeToken{token};config->Remove("token");
  const auto boundary=Boundary();std::string body=rooted::telegram::Multipart(upload,boundary,config->GetString("target"),caption,name,bytes);Wipe wipeBody{body};
  SecureZeroMemory(bytes.data(),bytes.size());bytes.clear();
  RootedHttpHandle session{WinHttpOpen(L"ROOTED media",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,WINHTTP_FLAG_ASYNC)};
  if(!session.h)throw std::runtime_error("Системная сеть недоступна; ничего не отправлено");
  WinHttpSetTimeouts(session,10000,15000,120000,30000);
  RootedHttpHandle connection{WinHttpConnect(session,L"api.telegram.org",INTERNET_DEFAULT_HTTPS_PORT,0)};
  if(!connection.h)throw std::runtime_error("Соединение Telegram недоступно; ничего не отправлено");
  std::wstring endpoint=CefString("/bot"+token+"/"+upload.method).ToWString();
  RootedHttpHandle request{WinHttpOpenRequest(connection,L"POST",endpoint.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE)};
  SecureZeroMemory(endpoint.data(),endpoint.size()*sizeof(wchar_t));
  request.SetCancellationPeer(configRun);
  if(!request.h||!request.Track(taskRun)||cancelled())throw std::runtime_error("Отправка отменена до передачи файла");
  request.SetDeadline(180000);
  DWORD disable=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
  if(!WinHttpSetOption(request,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)))throw std::runtime_error("Не удалось отключить перенаправления; ничего не отправлено");
  std::wstring headers=CefString("Content-Type: multipart/form-data; boundary="+boundary+"\r\n").ToWString();
  attempted=true;
  if(!request.Send(headers,body.data(),static_cast<DWORD>(body.size())))throw std::runtime_error("Отмена, таймаут или сетевая ошибка Telegram");
  DWORD status=0,len=sizeof(status);
  if(!WinHttpQueryHeaders(request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&len,WINHTTP_NO_HEADER_INDEX))throw std::runtime_error("Не получен статус Telegram");
  if(status<200||status>=300)throw std::runtime_error("Telegram HTTP "+std::to_string(status));
  std::string response;char chunk[4096];DWORD count=0;
  for(;;){if(!request.Read(chunk,sizeof(chunk),count))throw std::runtime_error("Ответ Telegram оборвался");if(!count)break;if(response.size()+count>65536)throw std::runtime_error("Ответ Telegram слишком велик");response.append(chunk,count);}
  auto data=RootedPrivate::Parse(response);auto message=data?data->GetDictionary("result"):nullptr;
  if(!data||!data->GetBool("ok")||!message||message->GetInt("message_id")<=0)throw std::runtime_error("Telegram не подтвердил отправку файла");
  auto out=CefDictionaryValue::Create();out->SetBool("ok",true);out->SetString("name",name);out->SetString("kind",upload.kind);
  out->SetDouble("bytes",static_cast<double>(size));out->SetInt("messageId",message->GetInt("message_id"));out->SetString("delivery","confirmed");
  out->SetString("target",config->GetString("target"));result=RootedPrivate::Json(out);
 }catch(const std::exception& e){error=e.what();}catch(...){error="Ошибка подготовки или отправки файла Telegram";}
 config->Remove("token");
 if(!error.empty()&&attempted)error+=". Файл мог быть доставлен. Автоповтора нет; проверьте чат перед новой отправкой.";
 CefPostTask(TID_UI,base::BindOnce(&Reply,owner,cb,std::move(result),std::move(error)));
}
}
void RootedSendTelegramFile(HWND owner,CefRefPtr<CefDictionaryValue> args,CefRefPtr<CefDictionaryValue> config,
    std::shared_ptr<RootedHttpRun> configRun,std::shared_ptr<RootedHttpRun> taskRun,CefRefPtr<AiCallback> cb){
 CEF_REQUIRE_UI_THREAD();
 auto current=[&]{return RootedShell::ForWindow(owner)&&IsWindow(owner)&&!taskRun->cancel&&!configRun->cancel;};
 if(!current()){cb->Failure(-2,"Отправка отменена");return;}
 // The model supplies neither a filesystem path nor a recipient/token/URL.
 CefDictionaryValue::KeyList keys;args->GetKeys(keys);
 for(const auto& key:keys)if(key!="kind"&&key!="caption"&&key!="task"){cb->Failure(-2,"Путь и получатель не принимаются: выберите файл в нативном диалоге");return;}
 for(const auto* key:{"kind","caption","task"})if(args->HasKey(key)&&args->GetType(key)!=VTYPE_STRING){cb->Failure(-2,"Параметры файла должны быть строками");return;}
 const std::string kind=args->HasKey("kind")?args->GetString("kind").ToString():"auto",caption=args->GetString("caption");
 const std::wstring wideCaption=CefString(caption).ToWString();
 if(wideCaption.size()>1024||caption.find('\0')!=std::string::npos){cb->Failure(-2,"Подпись: не более 1024 символов UTF-16, без NUL");return;}
 const auto target=config->GetString("target").ToString();std::string token=config->GetString("token");Wipe wipeToken{token};
 if(!rooted::telegram::PrivateChat(target)||!std::regex_match(token,std::regex("[0-9]+:[A-Za-z0-9_-]{10,256}"))){cb->Failure(-2,"Настройте Telegram и личный Chat ID в уведомлениях");return;}
 Com<IFileOpenDialog> dialog;Com<IShellItem> item;
 if(FAILED(CoCreateInstance(__uuidof(FileOpenDialog),nullptr,CLSCTX_INPROC_SERVER,__uuidof(IFileOpenDialog),reinterpret_cast<void**>(&dialog.p)))){cb->Failure(-2,"Диалог выбора файла недоступен");return;}
 DWORD options=0;dialog.p->GetOptions(&options);
 dialog.p->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR|FOS_DONTADDTORECENT|FOS_NODEREFERENCELINKS);
 dialog.p->SetTitle(L"ROOTED · выберите медиа или архив для отправки в Telegram");
 COMDLG_FILTERSPEC filters[]={{L"Все файлы — фото, видео, аудио, архивы",L"*.*"}};dialog.p->SetFileTypes(1,filters);
 HRESULT shown;{Modal modal;shown=dialog.p->Show(owner);}
 if(FAILED(shown)||!current()){cb->Failure(-2,"Выбор отменён; файл не отправлен");return;}
 PWSTR raw=nullptr;
 if(FAILED(dialog.p->GetResult(&item.p))||FAILED(item.p->GetDisplayName(SIGDN_FILESYSPATH,&raw))||!raw){cb->Failure(-2,"Не получен локальный файл");return;}
 std::wstring path=raw;CoTaskMemFree(raw);
 if(path.size()<4||path[1]!=L':'||path[2]!=L'\\'||path.find(L':',2)!=std::wstring::npos){cb->Failure(-2,"Выберите обычный файл на локальном диске, не сетевой путь или поток");return;}
 auto file=std::make_shared<File>();
 // Keep this handle through confirmation/read: concurrent writes/deletes are denied.
 file->h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
 BY_HANDLE_FILE_INFORMATION info{};LARGE_INTEGER size{};
 if(file->h==INVALID_HANDLE_VALUE||GetFileType(file->h)!=FILE_TYPE_DISK||!GetFileInformationByHandle(file->h,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||!GetFileSizeEx(file->h,&size)){
  cb->Failure(-2,"Не удалось открыть обычный файл; закройте приложение, которое его записывает");return;
 }
 const std::string name=CefString(std::filesystem::path(path).filename().wstring());rooted::telegram::Upload upload;
 try{upload=rooted::telegram::Plan(kind,name,static_cast<std::uint64_t>(size.QuadPart));}catch(...){cb->Failure(-2,"Недопустимый тип/размер: файл 1–50 МБ; фото до 10 МБ. Для прочих форматов выберите document.");return;}
 std::wstring prompt=L"Отправить выбранный файл в ваш настроенный Telegram?\n\n"+path+L"\nChat ID: "+CefString(target).ToWString()+L"\nТип: "+CefString(upload.kind).ToWString()+L"\nБайт: "+std::to_wstring(size.QuadPart);
 if(!caption.empty())prompt+=L"\n\nПодпись: "+wideCaption;
 prompt+=L"\n\nФайл будет передан Telegram. Не отправляйте пароли и секретные ключи.";
 int answer;{Modal modal;answer=MessageBoxW(owner,prompt.c_str(),L"ROOTED · подтвердить отправку файла",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2);}
 if(answer!=IDYES||!current()){cb->Failure(-3,"Отправка отменена; файл не передан");return;}
 AiRunWorker([owner,file,size,name,upload,caption,config,configRun,taskRun,cb]{UploadFile(owner,file,static_cast<std::uint64_t>(size.QuadPart),name,upload,caption,config,configRun,taskRun,cb);});
}
