// Production registration/retry functions; CEF/V8/clock/message services mocked.
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
using ULONGLONG=std::uint64_t;
template<class T>using CefRefPtr=std::shared_ptr<T>;
#define CEF_REQUIRE_RENDERER_THREAD() ((void)0)
constexpr int PID_BROWSER=0,TID_RENDERER=1;
constexpr char kSaveOpen[]="RootedPassword.SaveOpen",kPasswordPageAgent[]="TEST_SOURCE";
struct CefV8Context;struct CefV8Value;struct CefV8Exception{std::string GetMessage()const{return "fixture exception";}};
struct CefString {std::string text;std::string ToString()const{return text;}};
constexpr int V8_PROPERTY_ATTRIBUTE_NONE=0;
using CefV8ValueList=std::vector<CefRefPtr<CefV8Value>>;
struct SaveHandler {explicit SaveHandler(std::string){}};
struct CefV8Value {
 enum Type {String,Function,Bool};Type type=Bool;std::string text;bool boolean=false;CefV8Context* owner=nullptr;
 static CefRefPtr<CefV8Value> CreateString(const std::string& text){auto v=std::make_shared<CefV8Value>();v->type=String;v->text=text;return v;}
 static CefRefPtr<CefV8Value> CreateFunction(const char*,SaveHandler* handler){delete handler;auto v=std::make_shared<CefV8Value>();v->type=Function;return v;}
 // Model only the temporary CEF property and the dispatch type, not user data.
 bool writable=true;
 std::map<std::string,CefRefPtr<CefV8Value>> properties;
 bool IsValid()const{return true;}
 bool IsString()const{return type==String;}
 CefString GetStringValue()const{return {text};}
 bool SetValue(const char* key,CefRefPtr<CefV8Value> v,int attributes){
  if(!writable||!v||!v->IsFunction()||attributes!=V8_PROPERTY_ATTRIBUTE_NONE)return false;
  return properties.emplace(key,v).second;
 }
 bool DeleteValue(const char* key){return properties.erase(key)!=0;}
 bool IsFunction(){return type==Function;}bool IsBool(){return type==Bool;}bool GetBoolValue(){return boolean;}
 CefRefPtr<CefV8Value> ExecuteFunction(void*,const CefV8ValueList& args);
};
struct Arguments {std::map<int,std::string> strings;void SetString(int i,const std::string& v){strings[i]=v;}};
struct CefProcessMessage {
 CefRefPtr<Arguments> args=std::make_shared<Arguments>();
 static CefRefPtr<CefProcessMessage> Create(const char*){return std::make_shared<CefProcessMessage>();}
 CefRefPtr<Arguments> GetArgumentList(){return args;}
};
struct CefFrame {bool valid=true,main=true;std::string url="https://site.test/login";CefRefPtr<CefV8Context> context;std::vector<CefRefPtr<CefProcessMessage>> sent;bool IsValid(){return valid;}bool IsMain(){return main;}std::string GetURL(){return url;}CefRefPtr<CefV8Context> GetV8Context(){return context;}void SendProcessMessage(int,CefRefPtr<CefProcessMessage> value){sent.push_back(value);}};
struct CefBrowser{int id=1;int GetIdentifier(){return id;}};
int evaluations=0;std::string reason;
struct CefV8Context {
 bool valid=true,enter=true,eval_ok=true;std::string js_origin="https://site.test",captured_origin;
 bool IsValid(){return valid;}bool IsSame(CefRefPtr<CefV8Context> other){return other.get()==this;}bool Enter(){return enter;}void Exit(){}
 CefRefPtr<CefV8Value> global=std::make_shared<CefV8Value>();
 CefRefPtr<CefV8Value> GetGlobal(){return global;}
 bool ineligible=false;
 bool Eval(const char*,const char*,int,CefRefPtr<CefV8Value>& listener,CefRefPtr<CefV8Exception>&){
  ++evaluations;
  if(!eval_ok||!global||!global->properties.count("__rnmNativeSave"))return false;
  if(ineligible){listener=CefV8Value::CreateString("__rnm:ineligible");return true;}
  listener=std::make_shared<CefV8Value>();listener->type=CefV8Value::Function;
  listener->owner=this;return true;
 }
};
CefRefPtr<CefV8Value> CefV8Value::ExecuteFunction(void*,const CefV8ValueList& args){
 auto out=std::make_shared<CefV8Value>();

 out->type=Bool;out->boolean=args.size()==2&&args[0]->text=="activate"&&(owner->js_origin.rfind("https://",0)==0||owner->js_origin.rfind("http://",0)==0)&&args[1]->text==owner->js_origin&&(owner->captured_origin.empty()||owner->captured_origin==owner->js_origin);
 if(out->boolean)owner->captured_origin=owner->js_origin;
 return out;
}
namespace RootedStorage {std::string PasswordOrigin(const std::string& url){return (url.rfind("https://",0)==0||url.rfind("http://",0)==0)?url.substr(0,url.find('/',url.find("://")+3)):"";}}
std::string PasswordURL(const std::string& url){return RootedStorage::PasswordOrigin(url).empty()?"":url;}
bool PasswordReject(const char* value){reason=value;return false;}
void PasswordNote(const char*){}
std::string Token(){static int serial=0;return std::string(28,'a')+std::to_string(++serial+1000);}
std::vector<std::pair<int,std::function<void()>>> timers;
namespace base {template<class F,class... A>std::function<void()> BindOnce(F f,A... args){return [=]{f(args...);};}}
void CefPostDelayedTask(int,std::function<void()> callback,int delay){timers.emplace_back(delay,callback);}
// @@CONTEXT_STATE@@
// @@REFRESH_RETRY@@
// @@CONTEXT_CREATED@@
void check(bool value){if(!value)throw std::runtime_error("assertion failed: "+reason);}
int main(){
 int passed=0,failed=0;CefRefPtr<CefBrowser> b;CefRefPtr<CefFrame> frame;CefRefPtr<CefV8Context> context;
 auto test=[&](const char* name,std::function<void()> f){try{SaveContexts().clear();timers.clear();evaluations=0;reason.clear();b=std::make_shared<CefBrowser>();frame=std::make_shared<CefFrame>();context=std::make_shared<CefV8Context>();frame->context=context;f();++passed;std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& e){++failed;std::cout<<"FAIL "<<name<<": "<<e.what()<<'\n';}};
 auto create=[&]{RootedPasswordManagerContextCreated(b,frame,context);};
 auto retry=[&]{auto tasks=std::move(timers);timers.clear();for(auto& task:tasks)task.second();};
 test("HTTPS context captures once and schedules bounded retries",[&]{create();check(evaluations==1&&frame->sent.size()==1&&SaveContexts().size()==1);check(timers.size()==3&&timers[0].first==100&&timers[1].first==500&&timers[2].first==1500);});
 test("native about:blank URL catches up without another Eval",[&]{frame->url="about:blank";create();check(frame->sent.empty()&&evaluations==1);frame->url="https://site.test/login";retry();check(frame->sent.size()==3&&evaluations==1);});
 test("dormant blank context activates only after both origins agree",[&]{frame->url="about:blank";context->js_origin="null";create();check(frame->sent.empty());frame->url="https://site.test/login";check(!RefreshSaveContext(b,frame));context->js_origin="https://site.test";retry();check(frame->sent.size()==3&&evaluations==1);});
 test("native/JS origin disagreement rejects registration",[&]{context->js_origin="https://other.test";create();retry();check(frame->sent.empty());});
 test("old delayed callbacks never register replacement context",[&]{create();auto sent=frame->sent.size();frame->context=std::make_shared<CefV8Context>();retry();check(frame->sent.size()==sent&&evaluations==1);});
 test("destroyed original context invalidates retries",[&]{create();context->valid=false;auto sent=frame->sent.size();retry();check(frame->sent.size()==sent);});
 test("duplicate context callback never duplicates listeners",[&]{create();create();check(evaluations==1&&SaveContexts().size()==1&&timers.size()==3);});
 test("invalid frame ignored",[&]{frame->valid=false;create();check(evaluations==0&&SaveContexts().empty());});
 test("HTTP registers its own distinct origin",[&]{frame->url="http://site.test/login";context->js_origin="http://site.test";create();check(evaluations==1&&frame->sent.size()==1&&SaveContexts().begin()->second.origin=="http://site.test");});
 test("previous internal URL cannot suppress new HTTPS context",[&]{frame->url="rooted://app/newtab.html";create();check(evaluations==1&&frame->sent.empty());frame->url="https://site.test/login";retry();check(frame->sent.size()==3&&evaluations==1);});
 test("previous different HTTPS origin cannot poison activation",[&]{frame->url="https://previous.test/";create();check(evaluations==1&&frame->sent.empty());frame->url="https://site.test/login";retry();check(frame->sent.size()==3&&SaveContexts().begin()->second.origin=="https://site.test");});
 test("existing listener cannot migrate to another origin",[&]{create();frame->url="https://other.test/";context->js_origin="https://other.test";check(!RefreshSaveContext(b,frame));check(frame->sent.size()==1);});
 test("missing document-start listener does not trigger late Eval",[&]{check(!RefreshSaveContext(b,frame));check(evaluations==0&&frame->sent.empty());});
 test("registration retries reuse the same private document token",[&]{create();const auto token=frame->sent[0]->args->strings.at(0);retry();for(auto& message:frame->sent)check(message->args->strings.at(0)==token);check(evaluations==1);});
 test("subframe installs and refreshes its own context",[&]{frame->main=false;create();check(RefreshSaveContext(b,frame));check(evaluations==1&&frame->sent.size()==2);});
 test("sibling contexts have independent tokens and origins",[&]{create();auto sibling=std::make_shared<CefFrame>();sibling->main=false;sibling->url="https://other.test/login";sibling->context=std::make_shared<CefV8Context>();sibling->context->js_origin="https://other.test";RootedPasswordManagerContextCreated(b,sibling,sibling->context);check(SaveContexts().size()==2);check(frame->sent[0]->args->strings.at(0)!=sibling->sent[0]->args->strings.at(0));check(RefreshSaveContext(b,frame));check(frame->sent.back()->args->strings.at(1)=="https://site.test/login");});
 test("browser identity remains bound",[&]{create();auto other=std::make_shared<CefBrowser>();other->id=2;check(!RefreshSaveContext(other,frame));check(frame->sent.size()==1);});
 test("V8 entry failure never registers",[&]{context->enter=false;create();check(evaluations==0&&frame->sent.empty());});
 test("bootstrap failure is logged and not retried by late injection",[&]{context->eval_ok=false;create();check(SaveContexts().empty()&&timers.empty()&&reason=="registration-bootstrap-failed");check(!RefreshSaveContext(b,frame));check(evaluations==1);});
 test("temporary callback removed on success and failure",[&]{
  create();check(context->global->properties.empty());
  context=frame->context=std::make_shared<CefV8Context>();context->eval_ok=false;
  create();check(context->global->properties.empty()&&evaluations==2&&SaveContexts().size()==1);
 });
 test("failed publication skips Eval and retries",[&]{
  context->global->writable=false;create();
  check(!evaluations&&timers.empty()&&SaveContexts().empty()&&frame->sent.empty());
 });
 test("declined document is not registered",[&]{
  context->ineligible=true;create();
  check(reason=="registration-page-not-fillable"&&SaveContexts().empty()&&timers.empty());
  check(context->global->properties.empty()&&evaluations==1);
 });
 std::cout<<passed<<"/"<<passed+failed<<" production registration scenarios passed (CEF/V8 mocked)\n";return failed?1:0;
}
