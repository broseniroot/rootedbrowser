// Executes extracted production desktop_services.cc feedback/poll/reply code.
// Platform, transport, scheduling and CEF values are fakes; no Telegram traffic.
#include <algorithm>
#include <cwchar>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <cmath>
#include <deque>
#include <functional>
#include <iostream>
#include <locale>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
using HWND=int;
using ULONGLONG=std::uint64_t;
template<class T>using CefRefPtr=std::shared_ptr<T>;
// Keep one Windows UTF-16 code unit per wchar_t even on 32-bit-wchar hosts.
// The standard char16_t facet converts UTF-8 without deprecated wstring_convert.
using UTF16 = std::codecvt<char16_t,char,std::mbstate_t>;
static std::string ToUtf8(const std::wstring& value) {
 const std::u16string units(value.begin(),value.end());
 std::string out(units.size()*3, '\0');
 std::mbstate_t state{};
 const char16_t* next=nullptr;char* end=nullptr;
 const auto& facet=std::use_facet<UTF16>(std::locale::classic());
 if(facet.out(state,units.data(),units.data()+units.size(),next,out.data(),out.data()+out.size(),end)!=UTF16::ok
    ||next!=units.data()+units.size())throw std::range_error("invalid UTF-16 fixture");
 out.resize(end-out.data());return out;
}
static std::wstring FromUtf8(const std::string& value) {
 std::u16string out(value.size(),u'\0');
 std::mbstate_t state{};
 const char* next=nullptr;char16_t* end=nullptr;
 const auto& facet=std::use_facet<UTF16>(std::locale::classic());
 if(facet.in(state,value.data(),value.data()+value.size(),next,out.data(),out.data()+out.size(),end)!=UTF16::ok
    ||next!=value.data()+value.size())throw std::range_error("invalid UTF-8 fixture");
 return {out.data(),end};
}
struct CefString:std::string {
 using std::string::string;
 CefString()=default;
 CefString(const std::string& s):std::string(s){}
 CefString(const std::wstring& s):std::string(ToUtf8(s)){}
 std::string ToString()const{return *this;}
 std::wstring ToWString()const{return FromUtf8(*this);}
};
enum {VTYPE_INVALID,VTYPE_INT,VTYPE_DOUBLE,VTYPE_STRING,VTYPE_BOOL,VTYPE_DICTIONARY,VTYPE_LIST};
struct CefDictionaryValue;
struct CefListValue;
struct Value {
 int type=VTYPE_INVALID;int integer=0;double number=0;bool flag=false;std::string text;
 CefRefPtr<CefDictionaryValue> dictionary;CefRefPtr<CefListValue> list;
};
struct CefListValue {
 std::vector<Value> values;
 static auto Create(){return std::make_shared<CefListValue>();}
 size_t GetSize()const{return values.size();}
 Value& At(size_t i){if(values.size()<=i)values.resize(i+1);return values[i];}
 void SetString(size_t i,const std::string& s){auto& v=At(i);v.type=VTYPE_STRING;v.text=s;}
 void SetDictionary(size_t i,CefRefPtr<CefDictionaryValue> d){auto& v=At(i);v.type=VTYPE_DICTIONARY;v.dictionary=d;}
 void SetList(size_t i,CefRefPtr<CefListValue> d){auto& v=At(i);v.type=VTYPE_LIST;v.list=d;}
 CefRefPtr<CefDictionaryValue> GetDictionary(size_t i)const{return i<values.size()?values[i].dictionary:nullptr;}
 CefRefPtr<CefListValue> GetList(size_t i)const{return i<values.size()?values[i].list:nullptr;}
};
struct CefDictionaryValue {
 std::map<std::string,Value> values;
 static auto Create(){return std::make_shared<CefDictionaryValue>();}
 int GetType(const std::string& k)const{auto it=values.find(k);return it==values.end()?VTYPE_INVALID:it->second.type;}
 bool HasKey(const std::string& k)const{return values.count(k);}
 void SetString(const std::string& k,const std::string& s){auto& v=values[k];v.type=VTYPE_STRING;v.text=s;}
 CefString GetString(const std::string& k)const{auto it=values.find(k);return it==values.end()?CefString{}:CefString(it->second.text);}
 void SetInt(const std::string& k,int n){auto& v=values[k];v.type=VTYPE_INT;v.integer=n;}
 int GetInt(const std::string& k)const{auto it=values.find(k);return it==values.end()?0:it->second.integer;}
 void SetDouble(const std::string& k,double n){auto& v=values[k];v.type=VTYPE_DOUBLE;v.number=n;}
 double GetDouble(const std::string& k)const{auto it=values.find(k);return it==values.end()?0:it->second.number;}
 void SetBool(const std::string& k,bool n){auto& v=values[k];v.type=VTYPE_BOOL;v.flag=n;}
 bool GetBool(const std::string& k)const{auto it=values.find(k);return it!=values.end()&&it->second.flag;}
 void SetDictionary(const std::string& k,CefRefPtr<CefDictionaryValue> d){auto& v=values[k];v.type=VTYPE_DICTIONARY;v.dictionary=d;}
 CefRefPtr<CefDictionaryValue> GetDictionary(const std::string& k)const{auto it=values.find(k);return it==values.end()?nullptr:it->second.dictionary;}
 void SetList(const std::string& k,CefRefPtr<CefListValue> d){auto& v=values[k];v.type=VTYPE_LIST;v.list=d;}
 CefRefPtr<CefListValue> GetList(const std::string& k)const{auto it=values.find(k);return it==values.end()?nullptr:it->second.list;}
 CefRefPtr<CefDictionaryValue> Copy(bool)const{auto d=Create();d->values=values;for(auto& [k,v]:d->values)if(v.dictionary)v.dictionary=v.dictionary->Copy(false);return d;}
};
using Dict=CefRefPtr<CefDictionaryValue>;
namespace RootedPrivate {
std::map<std::string,Dict> json;
std::string Json(Dict d){auto key=std::to_string(json.size()+1);json[key]=d;return key;}
Dict Parse(const std::string& s){auto it=json.find(s);return it==json.end()?nullptr:it->second;}
}
std::vector<std::pair<HWND,Dict>> events;
std::vector<std::string> commands;
struct RootedShell {
 HWND window=0;static std::map<HWND,RootedShell> windows;
 static RootedShell* ForWindow(HWND h){auto it=windows.find(h);return it==windows.end()?nullptr:&it->second;}
 void AiEvent(const std::string& json){events.emplace_back(window,RootedPrivate::Parse(json));}
 void TelegramCommand(const std::string& text){commands.push_back(text);}
};
std::map<HWND,RootedShell> RootedShell::windows;
ULONGLONG tick=100;
ULONGLONG GetTickCount64(){return tick;}
void SecureZeroMemory(void* p,size_t n){std::memset(p,0,n);}
struct RootedHttpRun{bool cancel=false;void Cancel(){cancel=true;}};
std::shared_ptr<RootedHttpRun> notificationRun=std::make_shared<RootedHttpRun>(),telegramRun=std::make_shared<RootedHttpRun>();
bool healthy=true;
Dict config;
Dict Load(){return config;}
std::deque<std::function<void()>> workers,ui;
std::vector<std::pair<ULONGLONG,std::function<void()>>> delayed;
void AiRunWorker(std::function<void()> fn){workers.push_back(std::move(fn));}
constexpr int TID_UI=0;
namespace base {template<class F,class...Args>auto BindOnce(F fn,Args...args){return std::bind(fn,std::move(args)...);}}
void CefPostTask(int,std::function<void()> fn){ui.push_back(std::move(fn));}
void CefPostDelayedTask(int,std::function<void()> fn,ULONGLONG delay){delayed.emplace_back(delay,std::move(fn));}
struct HttpResult{int status=200;std::string body,error;bool tooLarge=false;};
std::vector<std::pair<std::wstring,Dict>> requests;
std::string transportError;
int returnedMessage=500;
HttpResult Post(std::shared_ptr<RootedHttpRun> run,const std::wstring&,const std::wstring& path,const std::wstring&,std::string body,size_t=65536){
 if(run->cancel)return {0,"","cancelled",false};
 requests.emplace_back(path,RootedPrivate::Parse(body));
 auto d=CefDictionaryValue::Create();d->SetBool("ok",true);auto m=CefDictionaryValue::Create();m->SetInt("message_id",returnedMessage);d->SetDictionary("result",m);
 return {200,RootedPrivate::Json(d),transportError,false};
}
// @@FEEDBACK@@
// @@OUTGOING@@
void check(bool value){if(!value)throw std::runtime_error("assertion failed");}
void work(){check(!workers.empty());auto fn=std::move(workers.front());workers.pop_front();fn();while(!ui.empty()){auto done=std::move(ui.front());ui.pop_front();done();}}
Dict tg(){return config->GetDictionary("telegram");}
Dict message(int id,const std::string& text,int reply=0,int sender=123){
 auto u=CefDictionaryValue::Create(),m=CefDictionaryValue::Create(),chat=CefDictionaryValue::Create(),from=CefDictionaryValue::Create();
 u->SetInt("update_id",id);u->SetDictionary("message",m);m->SetString("text",text);m->SetInt("date",static_cast<int>(std::time(nullptr)));chat->SetInt("id",sender);chat->SetString("type","private");from->SetInt("id",sender);m->SetDictionary("chat",chat);m->SetDictionary("from",from);
 if(reply){auto r=CefDictionaryValue::Create();r->SetInt("message_id",reply);m->SetDictionary("reply_to_message",r);}return u;
}
Dict callback(int uid,const std::string& id,int message_id,int option=0,int sender=123){
 auto u=CefDictionaryValue::Create(),q=CefDictionaryValue::Create(),m=CefDictionaryValue::Create(),chat=CefDictionaryValue::Create(),from=CefDictionaryValue::Create();
 u->SetInt("update_id",uid);u->SetDictionary("callback_query",q);q->SetString("id","query");q->SetString("data","rfb:"+id+":"+std::to_string(option));q->SetDictionary("message",m);q->SetDictionary("from",from);m->SetInt("message_id",message_id);m->SetDictionary("chat",chat);chat->SetInt("id",sender);chat->SetString("type","private");from->SetInt("id",sender);return u;
}
void poll(std::vector<Dict> batch,const std::string& error="",bool large=false,int limit=10,std::uint64_t generation=0){
 auto r=CefDictionaryValue::Create();r->SetBool("ok",true);auto rows=CefListValue::Create();for(auto d:batch)rows->SetDictionary(rows->GetSize(),d);r->SetList("result",rows);feedbackPolling=true;PollFeedbackDone(tg()->Copy(false),generation,RootedPrivate::Json(r),error,large,limit);
}
size_t count(const std::string& type){return std::count_if(events.begin(),events.end(),[&](const auto& e){return e.second->GetString("type")==type;});}
void wait(int message_id=0,std::uint64_t serial=1,const std::string& id="q"){feedbackWaits[1]={id,message_id,std::time(nullptr),{"One","Two"},serial,tick};}
void setup(){
 workers.clear();ui.clear();delayed.clear();events.clear();commands.clear();requests.clear();RootedPrivate::json.clear();RootedShell::windows={{1,{1}}};tick=100;transportError.clear();returnedMessage=500;healthy=true;
 notificationRun=std::make_shared<RootedHttpRun>();telegramRun=std::make_shared<RootedHttpRun>();feedbackWaits.clear();feedbackGeneration=0;feedbackSerial=0;feedbackPolling=false;feedbackScheduled=false;feedbackOffset=0;feedbackLimit=10;feedbackHandledAhead.clear();feedbackEarlyPlainAnswers.clear();telegramReplies.clear();telegramSending=false;feedbackOversizedWarned=false;controlWindows={1};controlFailures=0;controlAcceptSince=std::time(nullptr)-1;
 config=CefDictionaryValue::Create();auto t=CefDictionaryValue::Create();t->SetString("target","123");t->SetString("token","123:fixture_not_a_real_token");t->SetBool("enabled",true);t->SetBool("feedback",true);t->SetBool("control",true);config->SetDictionary("telegram",t);
}
int main(){int passed=0,failed=0;auto test=[&](const char* name,const std::function<void()>& run){try{setup();run();++passed;std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& e){++failed;std::cout<<"FAIL "<<name<<": "<<e.what()<<'\n';}};
 test("UTF-8 fixture uses Windows UTF-16 code units",[]{
  const CefString sample("Я🔑");const auto units=sample.ToWString();
  check(units.size()==3&&CefString(units)==sample&&CefString("").ToWString().empty());
 });
 test("early Reply retains offset but stop/status run once",[]{wait();auto a=message(10,"Two",500);poll({a,message(11,"/stop"),message(12,"/status")});check(feedbackOffset==10);check(commands==std::vector<std::string>({"/stop","/status"}));poll({a,message(11,"/stop"),message(12,"/status")});check(commands.size()==2);AskSent(1,"q",0,1,500);poll({a,message(11,"/stop"),message(12,"/status")});check(feedbackOffset==13);check(count("aiTelegramAnswer")==1);});
 test("early plain answer cannot become command after cancel",[]{wait();auto a=message(10,"do something");poll({a});check(feedbackOffset==10);RootedCancelFeedback(1);poll({a});check(feedbackOffset==11);check(commands.empty());check(count("aiTelegramAnswer")==0);});
 test("early answer cannot target re-registered identical ID",[]{wait();auto a=message(10,"Two");poll({a});wait(600,2);poll({a});check(feedbackWaits.size()==1);check(commands.empty());check(count("aiTelegramAnswer")==0);});
 test("early plain answer is delivered when original send confirms",[]{wait();auto a=message(10,"2");poll({a});AskSent(1,"q",0,1,500);poll({a});check(count("aiTelegramAnswer")==1);check(events.back().second->GetString("text")=="Two");check(feedbackEarlyPlainAnswers.empty());});
 test("question send timeout is independent of polling",[]{wait();feedbackPolling=true;tick=60100;ExpireQuestionSend(1,0,1);check(feedbackWaits.empty());check(count("aiTelegramFeedbackState")==1);check(workers.empty());AskSent(1,"q",0,1,500);check(feedbackWaits.empty());});
 test("late AskSent is rejected even before timeout task dispatch",[]{wait();tick=60100;AskSent(1,"q",0,1,500);check(feedbackWaits.empty());check(count("aiTelegramFeedbackState")==1);});
 test("send deadline exact boundary and no early expiry",[]{wait();tick=60099;ExpireQuestionSend(1,0,1);check(feedbackWaits.size()==1);check(delayed.back().first==1);tick=60100;ExpireQuestionSend(1,0,1);check(feedbackWaits.empty());});
 test("stale send callbacks and timers ignore new serial/generation",[]{wait(0,2);AskSent(1,"q",0,1,500);tick=60100;ExpireQuestionSend(1,0,1);check(feedbackWaits.at(1).messageId==0);AskSent(1,"q",1,2,500);check(feedbackWaits.at(1).messageId==0);});
 test("duplicate AskSent cannot replace assigned message",[]{wait();AskSent(1,"q",0,1,500);AskSent(1,"q",0,1,600);check(feedbackWaits.at(1).messageId==500);});
 test("question registers its own finite send watchdog",[]{RootedStartFeedback(1,"q","Question",{"One"});check(delayed.front().first==60000);check(workers.size()==1);work();check(feedbackWaits.at(1).messageId==500);tick=60100;ExpireQuestionSend(1,0,1);check(feedbackWaits.size()==1);});
 test("failed question send not retried",[]{RootedStartFeedback(1,"q","Question",{});transportError="ambiguous timeout";work();check(feedbackWaits.empty());check(requests.size()==1);check(workers.empty());check(count("aiTelegramFeedbackState")==1);});
 test("closed window rejects registration and delayed send",[]{RootedShell::windows.clear();RootedStartFeedback(1,"q","Question",{});check(feedbackWaits.empty());check(workers.empty());});
 test("duplicate text/callback updates deliver only once",[]{wait(500);poll({message(10,"2",500),message(10,"2",500),callback(11,"q",500)});check(count("aiTelegramAnswer")==1);check(feedbackOffset==12);});
 test("authorized callback before message ID waits then resolves",[]{wait();auto u=callback(10,"q",500,1);poll({u});check(feedbackOffset==10);check(count("aiTelegramAnswer")==0);AskSent(1,"q",0,1,500);poll({u});check(count("aiTelegramAnswer")==1);});
 test("foreign/forwarded/old replies are not controls",[]{wait(500);auto f=message(10,"hack",0,999),forwarded=message(11,"hack");forwarded->GetDictionary("message")->SetString("forward_origin","x");poll({f,forwarded,message(12,"old",400),callback(13,"q",500,0,999)});check(commands.empty());check(count("aiTelegramAnswer")==0);check(feedbackWaits.size()==1);});
 test("stale and future controls are ignored",[]{auto old=message(10,"/stop"),future=message(11,"/ask bad");old->GetDictionary("message")->SetInt("date",static_cast<int>(std::time(nullptr))-301);future->GetDictionary("message")->SetInt("date",static_cast<int>(std::time(nullptr))+31);poll({old,future});check(commands.empty());});
 test("monotonic question expiry tolerates wall-clock rollback",[]{wait(500);tick=1800100;poll({message(10,"One",500)});check(count("aiTelegramAnswer")==0);PollFeedback();check(feedbackWaits.empty());});
 test("oversized responses reduce batch without moving offset",[]{feedbackOffset=10;for(int limit:{10,5,2,1,1})poll({},"too large",true,limit);check(feedbackLimit==1);check(feedbackOffset==10);check(feedbackOversizedWarned);check(controlFailures==5);check(FeedbackRetryDelay()==60000);});
 test("transport failures preserve waits and recover after five",[]{wait(500);feedbackOffset=10;for(int i=0;i<8;++i)poll({},"offline");check(feedbackWaits.size()==1);check(feedbackOffset==10);check(feedbackScheduled);poll({message(10,"One",500)});check(controlFailures==0);check(count("aiTelegramAnswer")==1);});
 test("invalid late row cannot partially execute earlier commands",[]{auto bad=message(11,"/stop");bad->SetString("update_id","not-int");poll({message(10,"/ask text"),bad});check(commands.empty());check(feedbackOffset==0);});
 test("unordered update batch is processed in ID order",[]{poll({message(12,"/status"),message(10,"/stop"),message(11,"/new")});check(commands==std::vector<std::string>({"/stop","/new","/status"}));check(feedbackOffset==13);});
 test("old poll generation cannot mutate new routing",[]{wait(500);poll({message(10,"Two",500)},"",false,10,99);check(feedbackWaits.size()==1);check(feedbackOffset==0);check(count("aiTelegramAnswer")==0);});
 test("FIFO replies stay single-flight",[]{RootedTelegramReply("one");RootedTelegramReply("two");RootedTelegramReply("three");check(workers.size()==1);work();check(workers.size()==1);work();work();check(requests.size()==3);check(requests[0].second->GetString("text")=="one");check(requests[1].second->GetString("text")=="two");check(requests[2].second->GetString("text")=="three");check(!telegramSending);});
 test("reply queue overflow explicitly rejects newest",[]{for(int i=0;i<34;++i)RootedTelegramReply(std::to_string(i));check(telegramReplies.size()==32);check(workers.size()==1);check(count("notificationResult")==1);});
 test("ambiguous reply failure is not automatically retried",[]{RootedTelegramReply("one");transportError="timeout";work();check(requests.size()==1);check(workers.empty());check(count("notificationResult")==1);});
 test("config reset cancels old queue and permits only new reply",[]{RootedTelegramReply("old in flight");RootedTelegramReply("old queued");auto old=telegramRun;ResetFeedback();check(old->cancel);check(telegramReplies.empty());RootedTelegramReply("new");check(workers.size()==1);work();check(requests.empty());work();check(requests.size()==1);check(requests[0].second->GetString("text")=="new");});
 test("callback acknowledgement obeys 200 UTF-16 units",[]{CallbackAck(tg(),"query",std::string(500,'x')+"🔑",0);work();check(requests.size()==1);auto text=requests[0].second->GetString("text");check(text.ToWString().size()<=200);check(text.find("сокращено")!=std::string::npos);});
 test("text shortening does not split surrogate pairs",[]{std::string s;for(int i=0;i<3000;++i)s+="🔑";auto text=SafeMessage(s);auto w=CefString(text).ToWString();check(w.size()<=3500);check(text.find("сокращено")!=std::string::npos);check(CefString(w)==text);});
 test("question and button fields obey service limits",[]{std::string option;for(int i=0;i<200;++i)option+="🔑";RootedStartFeedback(1,std::string(48,'q'),std::string(9000,'x'),{option,option,option,option,option});work();auto p=requests.front().second;check(p->GetString("text").ToWString().size()<=4096);auto rows=p->GetDictionary("reply_markup")->GetList("inline_keyboard");check(rows->GetSize()==5);for(size_t i=0;i<5;++i){auto b=rows->GetList(i)->GetDictionary(0);check(b->GetString("text").ToWString().size()<=48);check(b->GetString("callback_data").size()<=64);}check(feedbackWaits.at(1).options.front()==option);});
 test("numeric/button answer retains full original option",[]{std::string option(500,'x');RootedStartFeedback(1,"q","Question",{option});work();poll({message(10,"1",500)});check(events.back().second->GetString("text")==option);});
 test("long feedback ID uses force_reply rather than oversized callback_data",[]{RootedStartFeedback(1,std::string(100,'q'),"Question",{"One"});work();auto markup=requests.front().second->GetDictionary("reply_markup");check(markup->GetBool("force_reply"));check(!markup->GetList("inline_keyboard"));});
 std::cout<<"RESULT "<<passed<<" passed, "<<failed<<" failed\n";return failed?1:0;}
