#include "desktop_services.h"
#include "shell.h"
#include "storage.h"
#include "private_store.h"
#include "async_http.h"
#include "telegram_media.h"
#include <shellapi.h>
#include <algorithm>
#include <regex>
#include <cwchar>
#include <set>
#include <ctime>
#include <cmath>
#include <deque>
namespace {
CefRefPtr<CefDictionaryValue> settings;
bool healthy=true;
std::shared_ptr<RootedHttpRun> notificationRun=std::make_shared<RootedHttpRun>();
std::shared_ptr<RootedHttpRun> telegramRun=std::make_shared<RootedHttpRun>();
std::filesystem::path Path(){return std::filesystem::path(RootedStorage::DataDir())/L"notifications.dpapi";}
CefRefPtr<CefDictionaryValue> Load(){
 if(settings)return settings;settings=RootedPrivate::Read(Path(),healthy);if(!settings)return nullptr;
 if(!settings->HasKey("desktop"))settings->SetBool("desktop",true);
 for(const char* k:{"telegram","discord"})if(!settings->GetDictionary(k))settings->SetDictionary(k,CefDictionaryValue::Create());
 return settings;
}
std::string SafeTitle(const std::string& raw){std::wstring w=CefString(raw).ToWString();for(auto& c:w)if(c<L' ')c=L' ';if(w.size()>120)w.resize(120);if(!w.empty()&&w.back()>=0xd800&&w.back()<=0xdbff)w.pop_back();return CefString(w);}
std::string SafeSummary(const std::string& raw){auto w=CefString(raw).ToWString();if(w.size()>600)w.resize(600);if(!w.empty()&&w.back()>=0xd800&&w.back()<=0xdbff)w.pop_back();for(auto& c:w)if(c<L' ')c=L' ';return CefString(w);}
std::string Html(const std::string& s){std::string out;for(char c:s){if(c=='&')out+="&amp;";else if(c=='<')out+="&lt;";else if(c=='>')out+="&gt;";else out+=c;}return out;}
std::string Markdown(const std::string& s){std::string out;for(char c:s){if(std::string("\\`*_{}[]()#+-.!|>~").find(c)!=std::string::npos)out+='\\';out+=c;}return out;}
struct HttpResult{int status=0;std::string body,error;bool tooLarge=false;};
HttpResult Post(std::shared_ptr<RootedHttpRun> run,const std::wstring& host,const std::wstring& path,std::wstring headers,std::string body,size_t max_response=65536){
 HttpResult result;
 RootedHttpHandle session{WinHttpOpen(L"ROOTED/0.5 notifications",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,WINHTTP_FLAG_ASYNC)};
 if(!session.h){result.error="Системная сеть недоступна";return result;}
 WinHttpSetTimeouts(session,10000,10000,15000,20000);
 RootedHttpHandle connect{WinHttpConnect(session,host.c_str(),INTERNET_DEFAULT_HTTPS_PORT,0)};
 RootedHttpHandle request{WinHttpOpenRequest(connect,L"POST",path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE)};
 if(!request.h||!request.Track(run)){result.error="Уведомление отменено или сеть недоступна";return result;}
 request.SetDeadline(45000); // Total send + headers + all reads, not a per-chunk reset.
 DWORD disable=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;WinHttpSetOption(request,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable));
 headers+=L"Content-Type: application/json\r\nUser-Agent: ROOTED/0.5\r\n";
 bool sent=request.Send(headers,body.data(),static_cast<DWORD>(body.size()));SecureZeroMemory(headers.data(),headers.size()*sizeof(wchar_t));
 if(!sent){result.error=run->cancel?"Уведомление отменено":"Сетевая ошибка или таймаут; сообщение могло быть доставлено";return result;}
 DWORD status=0,len=sizeof(status);WinHttpQueryHeaders(request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&len,WINHTTP_NO_HEADER_INDEX);result.status=static_cast<int>(status);
 if(status<200||status>=300){result.error="HTTP "+std::to_string(status)+(status==429?" — лимит сервиса":"");return result;}
 char bytes[2048];DWORD count=0;
 while(!run->cancel){
  if(!request.Read(bytes,sizeof(bytes),count)){result.body.clear();result.error="Ответ сервиса оборвался; сообщение могло быть доставлено";return result;}
  if(!count)break;
  // Never return a truncated JSON prefix or grow the body beyond the cap.
  if(count>max_response-result.body.size()){result.body.clear();result.tooLarge=true;result.error="Ответ сервиса слишком велик";return result;}
  result.body.append(bytes,count);
 }
 if(run->cancel){result.body.clear();result.error="Уведомление отменено";}return result;
}
std::string SendRemote(std::shared_ptr<RootedHttpRun> run,CefRefPtr<CefDictionaryValue> config,const std::string& channel,const std::string& title,bool waiting,const std::string& summary,bool background=false){
 auto target=config->GetDictionary(channel);if(!target)return "Подключение не настроено";
 std::string token=target->GetString("token"),destination=target->GetString("target");
 struct Wipe{std::string& s;~Wipe(){SecureZeroMemory(s.data(),s.size());}}wipe{token};
 const bool include=!waiting&&config->GetBool("includeTitle");
 if(channel=="telegram"){
  // Telegram Bot API 10.3: true rich message, no parse_mode/sendMessage fallback.
  auto payload=CefDictionaryValue::Create(),rich=CefDictionaryValue::Create();payload->SetString("chat_id",destination);
  std::string html=waiting?"<h3>Нужен ваш ответ</h3><p>ROOTED AI · задача на паузе</p><blockquote>Агент ожидает уточнения. Откройте панель ИИ и ответьте на вопрос.</blockquote>":"<h3>Задача завершена</h3><p>ROOTED AI · ответ готов</p>";
  const bool withSummary=!waiting&&config->GetBool("includeSummary")&&!summary.empty();
  // Background task alert (ai.js bgTask): the user asked for this message, so
  // its title/text are always included.
  if(background)html="<h3>"+Html(SafeTitle(title))+"</h3><p>ROOTED AI · фоновая задача</p>"+(summary.empty()?std::string():"<blockquote>"+Html(SafeSummary(summary))+"</blockquote>");
  else if(withSummary)html+="<blockquote>"+Html(SafeSummary(summary))+"</blockquote>";
  else if(!waiting)html+="<p>Результат сохранён в вашем диалоге.</p>";
  if(include&&!background)html+="<details><summary>О задаче</summary><p>"+Html(SafeTitle(title))+"</p></details>";
  if(!background)html+="<hr/><footer>"+std::string(withSummary?"Кратко из ответа · Полный результат в ROOTED":"Откройте ROOTED → панель ИИ")+"</footer>";
  rich->SetString("html",html);payload->SetDictionary("rich_message",rich);
  auto response=Post(run,L"api.telegram.org",CefString("/bot"+token+"/sendRichMessage").ToWString(),L"",RootedPrivate::Json(payload));
  if(!response.error.empty())return response.error;auto d=RootedPrivate::Parse(response.body);
  if(d&&d->GetBool("ok"))return "";
  return "Telegram не подтвердил Rich Message. Проверьте доступ бота, Chat ID и поддержку Bot API 10.3 (HTTP "+std::to_string(response.status)+"). Повтор автоматически не отправлен.";
 }
 std::wstring auth=CefString("Authorization: Bot "+token+"\r\n").ToWString();
 if(target->GetString("targetType")=="user"){
  auto payload=CefDictionaryValue::Create();payload->SetString("recipient_id",destination);
  auto response=Post(run,L"discord.com",L"/api/v10/users/@me/channels",auth,RootedPrivate::Json(payload));
  if(!response.error.empty()){SecureZeroMemory(auth.data(),auth.size()*sizeof(wchar_t));return response.error;}
  auto d=RootedPrivate::Parse(response.body);destination=d?d->GetString("id").ToString():"";
  if(!std::regex_match(destination,std::regex("[0-9]{5,25}"))){SecureZeroMemory(auth.data(),auth.size()*sizeof(wchar_t));return "Сервис не вернул личный канал";}
 }
 auto payload=CefDictionaryValue::Create(),mentions=CefDictionaryValue::Create(),embed=CefDictionaryValue::Create();mentions->SetList("parse",CefListValue::Create());payload->SetDictionary("allowed_mentions",mentions);
 embed->SetString("title",background?SafeTitle(title):waiting?"ROOTED AI · ожидает уточнения":"ROOTED AI · ответ готов");embed->SetString("description",background?(summary.empty()?std::string("ROOTED AI · фоновая задача"):Markdown(SafeSummary(summary))):!waiting&&config->GetBool("includeSummary")&&!summary.empty()?Markdown(SafeSummary(summary)):(include?Markdown(SafeTitle(title)):"Откройте панель ИИ в браузере."));embed->SetInt("color",0xb6e9c7);auto embeds=CefListValue::Create();embeds->SetDictionary(0,embed);payload->SetList("embeds",embeds);
 auto response=Post(run,L"discord.com",CefString("/api/v10/channels/"+destination+"/messages").ToWString(),auth,RootedPrivate::Json(payload));SecureZeroMemory(auth.data(),auth.size()*sizeof(wchar_t));return response.error;
}
void ReplyOnUI(std::shared_ptr<RootedHttpRun> run,CefRefPtr<AiCallback> cb,HWND window,std::string error){
 if(run->cancel)return;
 auto d=CefDictionaryValue::Create();d->SetBool("ok",error.empty());d->SetString("message",error.empty()?"Сервис подтвердил отправку тестового уведомления":error);
 if(cb){cb->Success(RootedPrivate::Json(d));return;}
 if(error.empty())return;
 if(RootedShell* shell=RootedShell::ForWindow(window)){d->SetString("type","notificationResult");shell->AiEvent(RootedPrivate::Json(d));}
}
void Queue(CefRefPtr<CefDictionaryValue> config,const std::string& channel,const std::string& title,CefRefPtr<AiCallback> cb,HWND window,bool waiting=false,const std::string& summary="",bool background=false){
 auto snapshot=config->Copy(false);auto run=channel=="telegram"?telegramRun:notificationRun;
 AiRunWorker([snapshot,channel,title,cb,window,run,waiting,summary,background]{
  std::string error;try{error=SendRemote(run,snapshot,channel,title,waiting,summary,background);}catch(...){error="Ошибка уведомления; настройки сохранены";}
  // Never return remote response bodies: a server could echo credentials there.
  if(!error.empty())error=channel+": "+error;
  CefPostTask(TID_UI,base::BindOnce(&ReplyOnUI,run,cb,window,error));
 });
}
// Private-chat feedback and explicitly enabled control share one ordered poll.
// UI-owned routing; worker snapshots contain no shell pointers.
struct FeedbackWait {
  std::string id;
  int messageId=0;
  std::time_t since=0;
  std::vector<std::string> options;  // v8.9.3 — варианты askUser для списка и кнопок
  uint64_t serial=0;  // Distinguish a cancelled/re-registered question with the same ID.
  ULONGLONG started=0; // Monotonic lifetime, independent of wall-clock changes.
};
std::map<HWND,FeedbackWait> feedbackWaits;
uint64_t feedbackGeneration=0;
uint64_t feedbackSerial=0;
bool feedbackPolling=false;
bool feedbackScheduled=false;
int feedbackOffset=0;
int feedbackLimit=10;
// Updates after an unresolved early answer may be handled once without moving
// the acknowledgement offset past that answer. Bounded by the requested batch.
std::set<int> feedbackHandledAhead;
// A deferred plain answer belongs to the original question serial. Cancellation
// must not turn it into a new control command or an answer to a reused ID.
std::map<int,uint64_t> feedbackEarlyPlainAnswers;
constexpr ULONGLONG kQuestionSendDeadline=60000;
std::deque<std::string> telegramReplies;
bool telegramSending=false;
bool feedbackOversizedWarned=false;
// v8.9.3 — окна, которым разрешено принимать команды управления из Telegram.
std::set<HWND> controlWindows;
int controlFailures=0;
std::time_t controlAcceptSince=std::time(nullptr);
// Bounded retries continue while explicitly enabled, even after five failures.
int FeedbackRetryDelay() {
  const int base=feedbackWaits.empty()?4000:2000;
  const int shift=(std::min)(controlFailures,4);
  return (std::min)(60000,base*(1<<shift));
}
std::string SafeMessage(const std::string& raw,size_t limit=3500){
  std::wstring w=CefString(raw).ToWString();
  for(auto& c:w)if(c<L' '&&c!=L'\n')c=L' ';
  if(w.size()>limit){
    const std::wstring suffix=L"\n… [сокращено; полный текст в ROOTED]";
    w.resize(limit>suffix.size()?limit-suffix.size():0);
    if(!w.empty()&&w.back()>=0xd800&&w.back()<=0xdbff)w.pop_back();
    w+=suffix;
  }
  return CefString(w);
}
// Текст inline-кнопки Telegram: одна строка, до 48 символов.
std::string ShortOption(const std::string& raw){
  std::wstring w=CefString(raw).ToWString();
  for(auto& c:w)if(c<L' ')c=L' ';
  if(w.size()>48){w.resize(47);if(!w.empty()&&w.back()>=0xd800&&w.back()<=0xdbff)w.pop_back();w+=L'…';}
  return CefString(w);
}
std::string TelegramID(CefRefPtr<CefDictionaryValue> d,const char* key) {
  if(!d)return "";
  if(d->GetType(key)==VTYPE_INT)return std::to_string(d->GetInt(key));
  if(d->GetType(key)==VTYPE_DOUBLE){double n=d->GetDouble(key);if(n>0&&n<9007199254740992.0&&n==std::floor(n))return std::to_string(static_cast<int64_t>(n));}
  return "";
}
void FeedbackError(HWND hwnd,const std::string& message) {
  if(auto s=RootedShell::ForWindow(hwnd)) {
    auto e=CefDictionaryValue::Create();e->SetString("type","notificationResult");e->SetBool("ok",false);e->SetString("message",message);s->AiEvent(RootedPrivate::Json(e));
  }
}
void PollFeedback();
void ScheduleFeedback(int delay=2000);
void ScheduleNext();
void FeedbackUnavailable(HWND hwnd,const FeedbackWait& wait,const std::string& reason) {
  if(auto shell=RootedShell::ForWindow(hwnd)) {
    auto event=CefDictionaryValue::Create();event->SetString("type","aiTelegramFeedbackState");
    event->SetString("feedbackId",wait.id);event->SetString("state","unavailable");
    event->SetString("message",reason);shell->AiEvent(RootedPrivate::Json(event));
  }
}
void ResetFeedback() {
  telegramRun->Cancel();telegramRun=std::make_shared<RootedHttpRun>();
  if(notificationRun->cancel)telegramRun->Cancel();
  for(const auto& [hwnd,wait]:feedbackWaits)
    FeedbackUnavailable(hwnd,wait,"Настройки Telegram изменены или приложение завершает работу. Вопрос сохранён в ROOTED; ответьте в панели ИИ.");
  ++feedbackGeneration;feedbackWaits.clear();feedbackHandledAhead.clear();feedbackEarlyPlainAnswers.clear();telegramReplies.clear();
  feedbackOffset=0;feedbackLimit=10;controlFailures=0;feedbackOversizedWarned=false;
  controlAcceptSince=std::time(nullptr);
  // A running request owns feedbackPolling until its UI completion. No overlap.
  ScheduleNext();
}
void ScheduleFeedback(int delay) {
  if(feedbackScheduled)return;feedbackScheduled=true;  // один таймер на весь опрос
  CefPostDelayedTask(TID_UI,base::BindOnce(&PollFeedback),delay);
}
// Открытый вопрос опрашиваем часто (2 с), «холодное» управление — раз в 4 с.
void ScheduleNext() {
  if(!telegramRun->cancel&&(!feedbackWaits.empty()||!controlWindows.empty()))ScheduleFeedback(FeedbackRetryDelay());
}
// CEF's base::Bind accepts only empty callables: UI continuations live as
// free functions, state travels as bound arguments (see EmitOnUI in ai.cc).
void DeliverAnswer(HWND hwnd,const std::string& id,const std::string& text) {
  if(auto s=RootedShell::ForWindow(hwnd)) {
    auto e=CefDictionaryValue::Create();e->SetString("type","aiTelegramAnswer");e->SetString("feedbackId",id);e->SetString("text",text);s->AiEvent(RootedPrivate::Json(e));
  }
}
// «2» в ответ на вопрос с вариантами — это выбор варианта, а не текст ответа.
std::string OptionAnswer(const std::vector<std::string>& options,const std::string& text) {
  if(options.empty())return text;
  std::string trimmed=text;
  while(!trimmed.empty()&&(trimmed.front()==' '||trimmed.front()=='\t'||trimmed.front()=='\n'||trimmed.front()=='\r'))trimmed.erase(trimmed.begin());
  while(!trimmed.empty()&&(trimmed.back()==' '||trimmed.back()=='\t'||trimmed.back()=='\n'||trimmed.back()=='\r'||trimmed.back()=='.'||trimmed.back()==')'))trimmed.pop_back();
  if(trimmed.size()==1&&trimmed[0]>='1'&&trimmed[0]<='9') {
    const size_t index=static_cast<size_t>(trimmed[0]-'1');
    if(index<options.size())return options[index];
  }
  return text;
}
// Команда управления идёт первому живому окну: ИИ-чат один на приложение.
void DeliverControl(const std::string& text) {
  for(HWND hwnd:controlWindows)
    if(auto s=RootedShell::ForWindow(hwnd)){s->TelegramCommand(text);return;}
}
void CallbackAck(CefRefPtr<CefDictionaryValue> snapshot,std::string queryId,std::string note,int messageId) {
  if(queryId.empty()||queryId.size()>256)return;
  note=SafeMessage(note,200); // answerCallbackQuery text: at most 200 characters.
  const auto run=telegramRun;
  AiRunWorker([snapshot,queryId,note,messageId,run] {
    try {
      std::string token=snapshot->GetString("token");
      auto ack=CefDictionaryValue::Create();ack->SetString("callback_query_id",queryId);ack->SetString("text",note);
      Post(run,L"api.telegram.org",CefString("/bot"+token+"/answerCallbackQuery").ToWString(),L"",RootedPrivate::Json(ack));
      if(messageId>0) {  // вопрос закрыт — убираем кнопки, чтобы не нажали второй раз
        auto edit=CefDictionaryValue::Create();edit->SetString("chat_id",snapshot->GetString("target"));edit->SetInt("message_id",messageId);
        auto markup=CefDictionaryValue::Create();markup->SetList("inline_keyboard",CefListValue::Create());edit->SetDictionary("reply_markup",markup);
        Post(run,L"api.telegram.org",CefString("/bot"+token+"/editMessageReplyMarkup").ToWString(),L"",RootedPrivate::Json(edit));
      }
      SecureZeroMemory(token.data(),token.size());
    }catch(...){}
  });
}
// Нажатие inline-кнопки: callback_data = rfb:<feedbackId>:<номер варианта>.
void HandleCallback(CefRefPtr<CefDictionaryValue> snapshot,const std::string& target,CefRefPtr<CefDictionaryValue> query) {
  auto from=query->GetDictionary("from");auto message=query->GetDictionary("message");
  auto chat=message?message->GetDictionary("chat"):nullptr;
  if(!from||from->GetBool("is_bot")||TelegramID(from,"id")!=target||!chat||
     chat->GetString("type")!="private"||TelegramID(chat,"id")!=target)return;
  const std::string data=query->GetString("data"),queryId=query->GetString("id");
  if(queryId.empty()||queryId.size()>256||data.size()>64||data.rfind("rfb:",0)!=0)return;
  const size_t sep=data.rfind(':');if(sep<=3)return;
  const std::string wanted=data.substr(4,sep-4),digits=data.substr(sep+1);
  if(wanted.empty()||digits.size()!=1||digits[0]<'0'||digits[0]>'9')return;
  const size_t index=static_cast<size_t>(digits[0]-'0');
  const int messageId=message?message->GetInt("message_id"):0;
  for(auto it=feedbackWaits.begin();it!=feedbackWaits.end();++it) {
    if(it->second.id!=wanted)continue;
    const auto& wait=it->second;
    if(messageId<=0||messageId!=wait.messageId||std::time(nullptr)-wait.since>1800||
       GetTickCount64()-wait.started>=1800000||
       !RootedShell::ForWindow(it->first))return;
    if(index>=it->second.options.size()){CallbackAck(snapshot,queryId,"Вариант недоступен",0);return;}
    HWND hwnd=it->first;const std::string id=it->second.id,answer=it->second.options[index];
    feedbackWaits.erase(it); // At most once, including duplicate updates.
    DeliverAnswer(hwnd,id,answer);CallbackAck(snapshot,queryId,"Принято: "+answer,messageId);return;
  }
  CallbackAck(snapshot,queryId,"Вопрос уже закрыт",messageId);
}
// Only an authorized update that could answer an unfinished send is deferred.
// /stop, /status and unrelated commands must not wait for sendMessage's callback.
bool AwaitingQuestionId(CefRefPtr<CefDictionaryValue> update,const std::string& target) {
  if(auto query=update->GetDictionary("callback_query")) {
    auto message=query->GetDictionary("message"),from=query->GetDictionary("from");
    auto chat=message?message->GetDictionary("chat"):nullptr;
    if(!chat||!from||chat->GetString("type")!="private"||from->GetBool("is_bot")||
       TelegramID(chat,"id")!=target||TelegramID(from,"id")!=target)return false;
    const std::string data=query->GetString("data");
    for(const auto& [hwnd,wait]:feedbackWaits)
      if(wait.messageId==0&&data.rfind("rfb:"+wait.id+":",0)==0)return true;
    return false;
  }
  auto message=update->GetDictionary("message");
  if(!message||message->HasKey("forward_origin")||message->HasKey("forward_date"))return false;
  auto chat=message->GetDictionary("chat"),from=message->GetDictionary("from");
  if(!chat||!from||chat->GetString("type")!="private"||from->GetBool("is_bot")||
     TelegramID(chat,"id")!=target||TelegramID(from,"id")!=target)return false;
  const std::string text=message->GetString("text");
  if(text.empty()||text.size()>16000)return false;
  auto reply=message->GetDictionary("reply_to_message");
  // If it identifies an already registered question, process that answer now.
  if(reply)for(const auto& [hwnd,wait]:feedbackWaits)
    if(wait.messageId>0&&wait.messageId==reply->GetInt("message_id"))return false;
  for(const auto& [hwnd,wait]:feedbackWaits) {
    if(wait.messageId!=0||message->GetInt("date")<wait.since)continue;
    if(reply||(feedbackWaits.size()==1&&text.rfind('/',0)!=0))return true;
  }
  return false;
}
void PollFeedbackDone(CefRefPtr<CefDictionaryValue> snapshot,uint64_t generation,std::string body,std::string error,bool tooLarge,int limit){
  feedbackPolling=false;
  if(generation!=feedbackGeneration){ScheduleNext();return;}
  auto result=error.empty()?RootedPrivate::Parse(body):nullptr;
  auto updates=result?result->GetList("result"):nullptr;
  std::vector<CefRefPtr<CefDictionaryValue>> ordered;
  if(result&&result->GetBool("ok")&&updates&&updates->GetSize()<=static_cast<size_t>(limit)) {
    for(size_t i=0;i<updates->GetSize();++i) {
      auto update=updates->GetDictionary(i);
      if(!update||update->GetType("update_id")!=VTYPE_INT||update->GetInt("update_id")<0||update->GetInt("update_id")>=2147483647){error="Invalid Telegram update batch";break;}
      ordered.push_back(update);
    }
  } else if(error.empty())error="Invalid Telegram update response";
  if(!error.empty()) {
    // Retry smaller batches at the same offset. Even an oversized single update
    // is never silently acknowledged; it remains a bounded, retryable failure.
    if(tooLarge)feedbackLimit=(std::max)(1,limit/2);
    if(tooLarge&&limit==1&&!feedbackOversizedWarned) {
      feedbackOversizedWarned=true;
      const std::string warning="Telegram: даже одно обновление превышает безопасный лимит ответа. Оно не подтверждено и блокирует очередь. Ответьте в ROOTED; для восстановления Telegram нужно разобрать очередь бота. Автоматического удаления обновлений нет.";
      std::set<HWND> recipients=controlWindows;
      for(const auto& [hwnd,wait]:feedbackWaits)recipients.insert(hwnd);
      for(HWND hwnd:recipients)FeedbackError(hwnd,warning);
    }
    controlFailures=(std::min)(controlFailures+1,5);
    // Transport failures must not discard unanswered questions or reset offsets.
    if(controlFailures==1) {
      for(const auto& [hwnd,w]:feedbackWaits)FeedbackError(hwnd,"Telegram временно недоступен. Вопрос сохранён; опрос будет повторён. Можно ответить в ROOTED.");
      for(HWND hwnd:controlWindows)FeedbackError(hwnd,"Telegram: ошибка опроса. Повтор выполняется автоматически с увеличенной задержкой; проверьте токен и webhook.");
    }
    ScheduleNext();return;
  }
  controlFailures=0;feedbackOversizedWarned=false;
  std::stable_sort(ordered.begin(),ordered.end(),[](const auto& a,const auto& b){return a->GetInt("update_id")<b->GetInt("update_id");});
  const std::string target=snapshot->GetString("target");
  const bool feedback=snapshot->GetBool("feedback");
  const bool control=snapshot->GetBool("control")&&!controlWindows.empty();
  int deferred=-1,nextOffset=feedbackOffset;
  for(const auto& update:ordered) {
    if(generation!=feedbackGeneration){ScheduleNext();return;}
    const int uid=update->GetInt("update_id");if(uid<feedbackOffset)continue;
    nextOffset=(std::max)(nextOffset,uid+1);
    if(feedbackHandledAhead.count(uid))continue;
    auto early=feedbackEarlyPlainAnswers.find(uid);
    if(early!=feedbackEarlyPlainAnswers.end()) {
      const bool still_waiting=std::any_of(feedbackWaits.begin(),feedbackWaits.end(),
          [&](const auto& entry){return entry.second.serial==early->second;});
      if(!still_waiting){feedbackHandledAhead.insert(uid);continue;}
    }
    if(feedback&&AwaitingQuestionId(update,target)) {
      auto message=update->GetDictionary("message");
      if(message&&!message->GetDictionary("reply_to_message")&&feedbackWaits.size()==1)
        feedbackEarlyPlainAnswers.emplace(uid,feedbackWaits.begin()->second.serial);
      if(deferred<0)deferred=uid;
      continue;
    }
    feedbackHandledAhead.insert(uid);
    if(auto query=update->GetDictionary("callback_query")){if(feedback)HandleCallback(snapshot,target,query);continue;}
    auto m=update->GetDictionary("message");if(!m||m->HasKey("forward_origin")||m->HasKey("forward_date"))continue;
    auto chat=m->GetDictionary("chat"),from=m->GetDictionary("from"),reply=m->GetDictionary("reply_to_message");
    if(!chat||!from||chat->GetString("type")!="private"||from->GetBool("is_bot")||TelegramID(chat,"id")!=target||TelegramID(from,"id")!=target)continue;
    const std::string text=m->GetString("text");if(text.empty()||text.size()>16000)continue;
    bool answered=false;
    if(feedback&&reply)for(auto it=feedbackWaits.begin();it!=feedbackWaits.end();++it) {
      const auto& w=it->second;
      if(w.messageId<=0||reply->GetInt("message_id")!=w.messageId||m->GetInt("date")<w.since||std::time(nullptr)-w.since>1800||GetTickCount64()-w.started>=1800000)continue;
      HWND hwnd=it->first;const std::string id=w.id,answer=OptionAnswer(w.options,text);feedbackWaits.erase(it); // At most once, including duplicate updates.
      DeliverAnswer(hwnd,id,answer);answered=true;break;
    }
    if(answered)continue;
    // A reply to an old/unknown question must never become a new AI command.
    if(reply)continue;
    // Без Reply: сообщение закрывает единственный открытый вопрос, всё
    // остальное (и любые /команды) уходит в управление чатом, если включено.
    if(feedback&&feedbackWaits.size()==1&&text.rfind('/',0)!=0&&feedbackWaits.begin()->second.messageId>0&&
       m->GetInt("date")>=feedbackWaits.begin()->second.since&&std::time(nullptr)-feedbackWaits.begin()->second.since<=1800&&
       GetTickCount64()-feedbackWaits.begin()->second.started<1800000) {
      auto it=feedbackWaits.begin();HWND hwnd=it->first;const std::string id=it->second.id,answer=OptionAnswer(it->second.options,text);
      feedbackWaits.erase(it);DeliverAnswer(hwnd,id,answer);continue;
    }
    const auto sent=static_cast<std::time_t>(m->GetInt("date")),now=std::time(nullptr);
    if(control&&sent>controlAcceptSince&&sent<=now+30&&now-sent<=300)DeliverControl(text);
  }
  if(generation!=feedbackGeneration){ScheduleNext();return;}
  feedbackOffset=deferred<0?nextOffset:deferred;
  for(auto it=feedbackHandledAhead.begin();it!=feedbackHandledAhead.end()&&*it<feedbackOffset;)
    it=feedbackHandledAhead.erase(it);
  for(auto it=feedbackEarlyPlainAnswers.begin();it!=feedbackEarlyPlainAnswers.end()&&it->first<feedbackOffset;)
    it=feedbackEarlyPlainAnswers.erase(it);
  ScheduleNext();
}
void ExpireQuestionSend(HWND window,uint64_t generation,uint64_t serial) {
  if(generation!=feedbackGeneration)return;
  auto it=feedbackWaits.find(window);
  if(it==feedbackWaits.end()||it->second.serial!=serial||it->second.messageId>0)return;
  const auto elapsed=GetTickCount64()-it->second.started;
  if(elapsed<kQuestionSendDeadline) {
    CefPostDelayedTask(TID_UI,base::BindOnce(&ExpireQuestionSend,window,generation,serial),kQuestionSendDeadline-elapsed);return;
  }
  FeedbackUnavailable(window,it->second,"Telegram: подтверждение отправки не получено за 60 секунд. Вопрос сохранён в ROOTED; ответьте в панели ИИ. Автоповтора нет: сообщение могло быть доставлено.");
  feedbackWaits.erase(it);ScheduleNext();
}
void AskSent(HWND window,std::string id,uint64_t generation,uint64_t serial,int messageId){
  if(generation!=feedbackGeneration)return;
  auto it=feedbackWaits.find(window);
  if(it==feedbackWaits.end()||it->second.id!=id||it->second.serial!=serial||it->second.messageId>0)return;
  if(GetTickCount64()-it->second.started>=kQuestionSendDeadline){ExpireQuestionSend(window,generation,serial);return;}
  if(messageId<=0){
    FeedbackUnavailable(window,it->second,"Telegram не подтвердил отправку вопроса. Он сохранён в ROOTED; ответьте в панели ИИ. Автоповтора нет, чтобы не отправить дубликат.");
    feedbackWaits.erase(it);ScheduleNext();return;
  }
  it->second.messageId=messageId;ScheduleFeedback();
}
void PollFeedback() {
  feedbackScheduled=false;
  const auto now=std::time(nullptr);
  for(auto it=feedbackWaits.begin();it!=feedbackWaits.end();) {
    if(!RootedShell::ForWindow(it->first)||now-it->second.since>1800||GetTickCount64()-it->second.started>=1800000) {
      FeedbackUnavailable(it->first,it->second,"Telegram: время ответа истекло. Вопрос сохранён; ответьте в ROOTED.");it=feedbackWaits.erase(it);
    } else ++it;
  }
  for(auto it=controlWindows.begin();it!=controlWindows.end();)
    if(!RootedShell::ForWindow(*it))it=controlWindows.erase(it);else ++it;
  if(feedbackPolling||notificationRun->cancel)return;
  auto cfg=Load();auto tg=cfg?cfg->GetDictionary("telegram"):nullptr;
  if(!tg||!tg->GetBool("enabled"))return;
  if(!std::regex_match(tg->GetString("target").ToString(),std::regex("[1-9][0-9]{0,14}")))return;
  const bool waits=!feedbackWaits.empty()&&tg->GetBool("feedback");
  const bool control=tg->GetBool("control")&&!controlWindows.empty();
  if(!waits&&!control)return;
  feedbackPolling=true;
  const auto generation=feedbackGeneration;
  const auto snapshot=tg->Copy(false);
  const auto run=telegramRun;
  const int offset=feedbackOffset,limit=(std::clamp)(feedbackLimit,1,10);
  AiRunWorker([snapshot,generation,offset,limit,run] {
    std::string body,error;bool tooLarge=false;
    try {
      auto p=CefDictionaryValue::Create();p->SetInt("offset",offset);p->SetInt("limit",limit);p->SetInt("timeout",0);
      auto types=CefListValue::Create();types->SetString(0,"message");types->SetString(1,"callback_query");p->SetList("allowed_updates",types);
      std::string token=snapshot->GetString("token");
      auto r=Post(run,L"api.telegram.org",CefString("/bot"+token+"/getUpdates").ToWString(),L"",RootedPrivate::Json(p),2*1024*1024);
      SecureZeroMemory(token.data(),token.size());
      body=std::move(r.body);error=r.error;tooLarge=r.tooLarge;
    }catch(...){error="Сетевая ошибка Telegram";}
    CefPostTask(TID_UI,base::BindOnce(&PollFeedbackDone,snapshot,generation,std::move(body),std::move(error),tooLarge,limit));
  });
}

}
bool RootedNotificationSettings(CefRefPtr<CefDictionaryValue> d,CefRefPtr<AiCallback> cb){
 const std::string cmd=d->GetString("cmd");if(cmd!="notificationsGet"&&cmd!="notificationsSave"&&cmd!="notificationsTest")return false;
 if(!Load()||!healthy){cb->Failure(-1,"Настройки уведомлений не расшифрованы; файл не перезаписан");return true;}
 if(cmd=="notificationsGet"){
  auto clean=settings->Copy(false);for(const char* k:{"telegram","discord"}){auto p=clean->GetDictionary(k);p->SetBool("hasToken",!p->GetString("token").empty());p->Remove("token");}cb->Success(RootedPrivate::Json(clean));return true;
 }
 if(cmd=="notificationsTest"){
  const std::string channel=d->GetString("channel");if(channel!="telegram"&&channel!="discord"){cb->Failure(-2,"Неизвестный сервис");return true;}
  auto target=settings->GetDictionary(channel);if(!target->GetBool("enabled")||target->GetString("token").empty()||target->GetString("target").empty()){cb->Failure(-2,"Сначала сохраните и включите подключение");return true;}
  Queue(settings,channel,"Тестовое уведомление",cb,nullptr,false,"Настройки уведомлений работают. Это пример краткого итога; никакие данные вашего диалога в тест не включены.");return true;
 }
 auto incoming=d->GetDictionary("config");if(!incoming||incoming->GetInt("revision")!=settings->GetInt("revision")){cb->Failure(-9,"Настройки изменены в другом окне. Обновите страницу.");return true;}
 auto next=CefDictionaryValue::Create();next->SetInt("revision",settings->GetInt("revision")+1);
 for(const char* k:{"desktop","always","includeTitle","includeSummary"})next->SetBool(k,incoming->GetBool(k));
 for(const char* k:{"telegram","discord"}){
  auto p=incoming->GetDictionary(k),old=settings->GetDictionary(k);if(!p){cb->Failure(-2,"Некорректное подключение уведомлений");return true;}
  std::string token=p->HasKey("token")?p->GetString("token").ToString():old->GetString("token").ToString();if(p->GetBool("clearToken"))token.clear();
  std::string target=p->GetString("target"),kind=p->GetString("targetType");bool tg=std::string(k)=="telegram";
  if(!token.empty()&&!std::regex_match(token,std::regex(tg?"[0-9]{3,20}:[A-Za-z0-9_-]{15,180}":"[A-Za-z0-9._-]{15,512}"))){cb->Failure(-2,"Проверьте токен бота (без пробелов и префикса Bot)");return true;}
  if(!target.empty()&&!std::regex_match(target,std::regex(tg?"(-?[0-9]{1,25}|@[A-Za-z0-9_]{5,64})":"[0-9]{5,25}"))){cb->Failure(-2,"Проверьте ID получателя");return true;}
  if(!tg&&kind!="user"&&kind!="channel"){cb->Failure(-2,"Выберите канал или пользователя Discord");return true;}
  if(p->GetBool("enabled")&&(token.empty()||target.empty())){cb->Failure(-2,"Для включения нужны токен бота и получатель");return true;}
  if(tg&&p->GetBool("feedback")&&(!p->GetBool("enabled")||!std::regex_match(target,std::regex("[1-9][0-9]{0,14}")))) {
    cb->Failure(-2,"Обратная связь Telegram: включите доставку и укажите числовой ID личного чата.");return true;
  }
  if(tg&&p->GetBool("control")&&(!p->GetBool("enabled")||!std::regex_match(target,std::regex("[1-9][0-9]{0,14}")))) {
    cb->Failure(-2,"Управление из Telegram: включите доставку и укажите числовой ID личного чата.");return true;
  }
  auto clean=CefDictionaryValue::Create();clean->SetBool("feedback",tg&&p->GetBool("feedback"));clean->SetBool("control",tg&&p->GetBool("control"));clean->SetBool("enabled",p->GetBool("enabled"));clean->SetString("token",token);clean->SetString("target",target);clean->SetString("targetType",tg?"chat":kind);next->SetDictionary(k,clean);SecureZeroMemory(token.data(),token.size());
 }
 const bool telegramChanged=!settings->GetDictionary("telegram")->IsEqual(next->GetDictionary("telegram"));
 if(!RootedPrivate::Write(Path(),next)){cb->Failure(-1,"Не удалось сохранить уведомления DPAPI");return true;}
 settings=next;if(telegramChanged)ResetFeedback();
 // Галочка «Управление из Telegram» начинает действовать без перезапуска браузера.
 if(auto shell=RootedShell::Primary())RootedTelegramControlSync(shell->NativeWindow());
 cb->Success("{}");return true;
}
void RootedNotifyReply(RootedShell*,HWND window,bool hidden,const std::string& title,bool waiting,const std::string& summary){
 auto config=Load();if(!config||!healthy)return;
 if(hidden&&config->GetBool("desktop")){
  NOTIFYICONDATAW n{};n.cbSize=sizeof(n);n.hWnd=window;n.uID=1;n.uFlags=NIF_ICON|NIF_TIP|NIF_MESSAGE;n.uCallbackMessage=kRootedNotificationMessage;
  n.hIcon=reinterpret_cast<HICON>(GetClassLongPtrW(window,GCLP_HICON));if(!n.hIcon)n.hIcon=LoadIconW(nullptr,IDI_APPLICATION);wcscpy_s(n.szTip,waiting?L"ROOTED AI — ожидает уточнения":L"ROOTED AI — ответ готов");
  Shell_NotifyIconW(NIM_ADD,&n);n.uVersion=NOTIFYICON_VERSION_4;Shell_NotifyIconW(NIM_SETVERSION,&n);
  n.uFlags=NIF_INFO;wcscpy_s(n.szInfoTitle,waiting?L"ROOTED AI — ожидает уточнения":L"ROOTED AI — ответ готов");wcscpy_s(n.szInfo,waiting?L"Агент приостановлен. Откройте панель ИИ и ответьте на вопрос.":L"Откройте панель ИИ, чтобы прочитать ответ.");n.dwInfoFlags=NIIF_INFO;Shell_NotifyIconW(NIM_MODIFY,&n);
 }
 if(!hidden&&!config->GetBool("always"))return;
 for(const char* k:{"telegram","discord"}){auto p=config->GetDictionary(k);if(p&&p->GetBool("enabled"))Queue(config,k,title,nullptr,window,waiting,summary);}
}
void RootedRemoveNotification(HWND window){NOTIFYICONDATAW n{};n.cbSize=sizeof(n);n.hWnd=window;n.uID=1;Shell_NotifyIconW(NIM_DELETE,&n);}
namespace {
void RemoveModuleBalloon(HWND window){if(!window)return;NOTIFYICONDATAW n{};n.cbSize=sizeof(n);n.hWnd=window;n.uID=2;Shell_NotifyIconW(NIM_DELETE,&n);}
}
void RootedModuleNotify(const std::string& raw_title,const std::string& raw_text){
 auto shell=RootedShell::Primary();HWND window=shell?shell->NativeWindow():nullptr;if(!window)return;
 std::wstring title=CefString(SafeTitle(raw_title)).ToWString();
 std::wstring text=CefString(SafeSummary(raw_text)).ToWString();
 NOTIFYICONDATAW n{};n.cbSize=sizeof(n);n.hWnd=window;n.uID=2;
 n.uFlags=NIF_ICON|NIF_TIP;n.hIcon=reinterpret_cast<HICON>(GetClassLongPtrW(window,GCLP_HICON));
 if(!n.hIcon)n.hIcon=LoadIconW(nullptr,IDI_APPLICATION);wcscpy_s(n.szTip,L"ROOTED module");
 Shell_NotifyIconW(NIM_ADD,&n);n.uVersion=NOTIFYICON_VERSION_4;Shell_NotifyIconW(NIM_SETVERSION,&n);
 n.uFlags=NIF_INFO;wcsncpy_s(n.szInfoTitle,title.c_str(),_TRUNCATE);wcsncpy_s(n.szInfo,text.c_str(),_TRUNCATE);n.dwInfoFlags=NIIF_INFO;
 Shell_NotifyIconW(NIM_MODIFY,&n);CefPostDelayedTask(TID_UI,base::BindOnce(&RemoveModuleBalloon,window),10000);
}
// Background task alert (ai.js bgTask → mcpNotify): a tray balloon always,
// plus the user's notification bot channels (Telegram/Discord) when enabled.
void RootedNotifyBackground(const std::string& title,const std::string& text){
 RootedModuleNotify(title,text);
 auto shell=RootedShell::Primary();HWND window=shell?shell->NativeWindow():nullptr;
 auto config=Load();if(!config||!healthy||!window)return;
 for(const char* k:{"telegram","discord"}){auto p=config->GetDictionary(k);if(p&&p->GetBool("enabled"))Queue(config,k,title,nullptr,window,false,text,true);}
}
// Files use a separate explicit native approval and only the saved personal chat.
void RootedTelegramFile(HWND owner,CefRefPtr<CefDictionaryValue> args,std::shared_ptr<RootedHttpRun> taskRun,CefRefPtr<AiCallback> cb){
 CEF_REQUIRE_UI_THREAD();
 auto cfg=Load();auto tg=cfg?cfg->GetDictionary("telegram"):nullptr;
 if(!healthy||!tg||!tg->GetBool("enabled")||telegramRun->cancel){cb->Failure(-3,"Сначала включите Telegram в настройках уведомлений");return;}
 RootedSendTelegramFile(owner,args,tg->Copy(false),telegramRun,taskRun,cb);
}

void RootedNotificationsCancel(){notificationRun->Cancel();ResetFeedback();}
void RootedCancelFeedback(HWND window) {feedbackWaits.erase(window);}
void RootedTelegramWindowClosed(HWND window) {feedbackWaits.erase(window);controlWindows.erase(window);}
void RootedStartFeedback(HWND window,const std::string& id,const std::string& question,const std::vector<std::string>& options) {
  if(!RootedShell::ForWindow(window)||id.empty()||id.size()>100||question.empty()||question.size()>10000)return;
  auto cfg=Load();auto tg=cfg?cfg->GetDictionary("telegram"):nullptr;
  if(!healthy||!tg||!tg->GetBool("enabled")||!tg->GetBool("feedback"))return;
  if(!std::regex_match(tg->GetString("target").ToString(),std::regex("[1-9][0-9]{0,14}")))return;
  auto existing=feedbackWaits.find(window);if(existing!=feedbackWaits.end()&&existing->second.id==id)return;
  // Keep exact option values for the answer. Only their displayed labels are
  // shortened; a numeric/button choice must not silently alter the option text.
  std::vector<std::string> safe;
  for(const auto& option:options){
    if(option.empty()||option.size()>4096)continue;
    safe.push_back(option);
    if(safe.size()>=5)break;
  }
  // callback_data в Telegram — до 64 байт, поэтому длинные id идут без кнопок.
  const bool buttons=!safe.empty()&&id.size()<=48;
  const uint64_t serial=++feedbackSerial;
  feedbackWaits[window]={id,0,std::time(nullptr),safe,serial,GetTickCount64()};
  const auto generation=feedbackGeneration;const auto snapshot=tg->Copy(false);const auto run=telegramRun;
  CefPostDelayedTask(TID_UI,base::BindOnce(&ExpireQuestionSend,window,generation,serial),kQuestionSendDeadline);
  // Feedback-only mode has no registered control window. Start its own poll,
  // including expiry processing when a send's completion is delayed.
  ScheduleNext();
  AiRunWorker([window,id,question,safe,buttons,generation,serial,snapshot,run] {
    int messageId=0;
    try {
      auto p=CefDictionaryValue::Create();p->SetString("chat_id",snapshot->GetString("target"));
      // Reserve space for five 120-unit options, instructions and expiry.
      // Budget is UTF-16 (conservative for Telegram) and never splits a pair.
      std::string text="ROOTED AI · уточнение\n\n"+SafeMessage(question,2200);
      if(!safe.empty()) {
        text+="\n\nВарианты ответа:";
        for(size_t i=0;i<safe.size();++i)text+="\n"+std::to_string(i+1)+") "+SafeMessage(safe[i],120);
        text+=buttons?"\n\nНажмите кнопку, пришлите номер варианта или свой текст ответом на это сообщение.":"\n\nПришлите номер варианта или свой текст ответом на это сообщение.";
      } else text+="\n\nОтветьте именно на это сообщение (Reply).";
      text+="\nСрок — 30 минут, ответ продолжит текущую задачу. Не присылайте пароли или ключи. Для отмены используйте Stop в ROOTED.";
      p->SetString("text",SafeMessage(text,4096));
      auto markup=CefDictionaryValue::Create();
      if(buttons) {
        auto rows=CefListValue::Create();
        for(size_t i=0;i<safe.size();++i) {
          auto button=CefDictionaryValue::Create();
          button->SetString("text",ShortOption(safe[i]));
          button->SetString("callback_data","rfb:"+id+":"+std::to_string(i));
          auto row=CefListValue::Create();row->SetDictionary(0,button);
          rows->SetList(rows->GetSize(),row);
        }
        markup->SetList("inline_keyboard",rows);
      } else markup->SetBool("force_reply",true);
      p->SetDictionary("reply_markup",markup);
      std::string token=snapshot->GetString("token");
      auto r=Post(run,L"api.telegram.org",CefString("/bot"+token+"/sendMessage").ToWString(),L"",RootedPrivate::Json(p));SecureZeroMemory(token.data(),token.size());
      auto result=RootedPrivate::Parse(r.body);auto m=result?result->GetDictionary("result"):nullptr;
      if(r.error.empty()&&result&&result->GetBool("ok")&&m)messageId=m->GetInt("message_id");
    }catch(...){}
    CefPostTask(TID_UI,base::BindOnce(&AskSent,window,id,generation,serial,messageId));
  });
}
void RootedNotificationsResume(){
  if(notificationRun->cancel)notificationRun=std::make_shared<RootedHttpRun>();
  if(telegramRun->cancel)telegramRun=std::make_shared<RootedHttpRun>();
  ScheduleNext();
}
namespace {
void DrainTelegramReplies();
void TelegramReplyDone(uint64_t generation,std::string error) {
  // One worker owns this flag, even if its configuration was cancelled.
  telegramSending=false;
  if(generation==feedbackGeneration&&!error.empty())
    for(HWND hwnd:controlWindows)FeedbackError(hwnd,error+" Автоповтора нет: сообщение могло быть доставлено.");
  DrainTelegramReplies();
}
void DrainTelegramReplies() {
  if(telegramSending||telegramReplies.empty()||telegramRun->cancel)return;
  auto cfg=Load();auto tg=cfg?cfg->GetDictionary("telegram"):nullptr;
  if(!healthy||!tg||!tg->GetBool("enabled")||!tg->GetBool("control")) {telegramReplies.clear();return;}
  const auto snapshot=tg->Copy(false);const auto run=telegramRun;const auto generation=feedbackGeneration;
  const std::string text=std::move(telegramReplies.front());telegramReplies.pop_front();telegramSending=true;
  AiRunWorker([snapshot,text,run,generation] {
    std::string error;
    try {
      auto payload=CefDictionaryValue::Create();payload->SetString("chat_id",snapshot->GetString("target"));payload->SetString("text",text);
      std::string token=snapshot->GetString("token");
      struct Wipe{std::string& s;~Wipe(){SecureZeroMemory(s.data(),s.size());}}wipe{token};
      auto result=Post(run,L"api.telegram.org",CefString("/bot"+token+"/sendMessage").ToWString(),L"",RootedPrivate::Json(payload));
      auto response=result.error.empty()?RootedPrivate::Parse(result.body):nullptr;
      if(!result.error.empty())error="Telegram: "+result.error;
      else if(!response||!response->GetBool("ok"))error="Telegram не подтвердил отправку ответа.";
    }catch(...){error="Сетевая ошибка Telegram при отправке ответа.";}
    CefPostTask(TID_UI,base::BindOnce(&TelegramReplyDone,generation,std::move(error)));
  });
}
}
// Ответы и подтверждения идут последовательно; смена конфигурации отменяет
// старую очередь. Сокращение всегда явно помечено и безопасно для Unicode.
void RootedTelegramReply(const std::string& raw) {
  const std::string text=SafeMessage(raw);if(text.empty())return;
  auto cfg=Load();auto tg=cfg?cfg->GetDictionary("telegram"):nullptr;
  if(!healthy||!tg||!tg->GetBool("enabled")||!tg->GetBool("control")||telegramRun->cancel)return;
  if(!std::regex_match(tg->GetString("target").ToString(),std::regex("[1-9][0-9]{0,14}")))return;
  if(telegramReplies.size()>=32) {
    for(HWND hwnd:controlWindows)FeedbackError(hwnd,"Очередь ответов Telegram заполнена. Новый ответ не отправлен; полный текст сохранён в ROOTED.");
    return;
  }
  telegramReplies.push_back(text);DrainTelegramReplies();
}
// Регистрация/снятие окна для приёма команд: вызывается на aiReady и после
// сохранения настроек. Без включённого управления опрос Telegram не запускается.
void RootedTelegramControlSync(HWND window) {
  if(!window)return;
  auto cfg=Load();auto tg=cfg?cfg->GetDictionary("telegram"):nullptr;
  const bool on=healthy&&tg&&tg->GetBool("enabled")&&tg->GetBool("control")&&
    std::regex_match(tg->GetString("target").ToString(),std::regex("[1-9][0-9]{0,14}"));
  if(on){if(controlWindows.empty())controlAcceptSince=std::time(nullptr);controlWindows.insert(window);ScheduleNext();}
  else controlWindows.erase(window);
}

