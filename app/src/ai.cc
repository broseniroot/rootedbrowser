#include "async_http.h"
#include "desktop_services.h"
#include "design.h"
#include "private_store.h"
#include "browser_help.generated.h"
#include "api_contract.generated.h"
#include <cwctype>
#include "ai.h"
#include "voice_input.h"
#include "ai_network.h"
#include "memory_store.h"
#include "modules.h"
#include "shell.h"
#include "storage.h"
#include "dom_tools.generated.h"
#include <winhttp.h>
#include <wincrypt.h>
#include <algorithm>
#include <atomic>
#include <exception>
#include <vector>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include "include/cef_devtools_message_observer.h"
#include "include/cef_parser.h"

namespace {
std::string J(CefRefPtr<CefDictionaryValue> d){auto v=CefValue::Create();v->SetDictionary(d);return CefWriteJSON(v,JSON_WRITER_DEFAULT);}
CefRefPtr<CefDictionaryValue> D(const std::string& s){auto v=CefParseJSON(s,JSON_PARSER_RFC);return v&&v->GetType()==VTYPE_DICTIONARY?v->GetDictionary()->Copy(false):nullptr;}
std::string Q(const std::string& s){auto v=CefValue::Create();v->SetString(s);return CefWriteJSON(v,JSON_WRITER_DEFAULT);}
using Run=RootedHttpRun;
struct State {std::shared_ptr<Run> run=std::make_shared<Run>();std::map<std::string,std::shared_ptr<Run>> requests;std::string mode="full",chatId,interaction="background";bool memory=true;};
std::map<RootedShell*,State> states;
struct Worker{std::thread thread;std::shared_ptr<std::atomic<bool>> done;};
std::vector<Worker> workers;
std::atomic<bool> shuttingDown{false};
CefRefPtr<CefDictionaryValue> config;

bool SaveConfig(CefRefPtr<CefDictionaryValue> d){
  std::string plain=J(d);DATA_BLOB input{static_cast<DWORD>(plain.size()),reinterpret_cast<BYTE*>(plain.data())},out{};
  if(!CryptProtectData(&input,L"ROOTED AI providers",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))return false;
  auto path=RootedStorage::DataDir()+L"\\ai-config.dpapi";std::ofstream f(path+L".tmp",std::ios::binary|std::ios::trunc);f.write(reinterpret_cast<char*>(out.pbData),out.cbData);f.flush();bool ok=static_cast<bool>(f);f.close();LocalFree(out.pbData);SecureZeroMemory(plain.data(),plain.size());
  return ok&&MoveFileExW((path+L".tmp").c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
}
CefRefPtr<CefDictionaryValue> Config(){
  if(config)return config;config=CefDictionaryValue::Create();config->SetList("providers",CefListValue::Create());
  std::ifstream f(RootedStorage::DataDir()+L"\\ai-config.dpapi",std::ios::binary);std::string data((std::istreambuf_iterator<char>(f)),{});
  if(data.empty()||data.size()>1024*1024)return config;
  DATA_BLOB in{static_cast<DWORD>(data.size()),reinterpret_cast<BYTE*>(data.data())},out{};
  if(CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)){
    auto x=D(std::string(reinterpret_cast<char*>(out.pbData),out.cbData));SecureZeroMemory(out.pbData,out.cbData);LocalFree(out.pbData);if(x&&x->GetList("providers"))config=x;
  }return config;
}
bool Endpoint(const std::string& u){CefURLParts p;if(!CefParseURL(u,p))return false;std::string scheme=CefString(&p.scheme),host=CefString(&p.host);
  return !host.empty()&&CefString(&p.username).empty()&&CefString(&p.password).empty()&&CefString(&p.query).empty()&&CefString(&p.fragment).empty()&&(scheme=="https"||(scheme=="http"&&(host=="127.0.0.1"||host=="localhost"||host=="[::1]")));
}
// CEF's base::Bind accepts only empty callables, so the closure lives in a
// free function and the captured state travels as bound arguments.
void EmitOnUI(RootedShell* shell,std::shared_ptr<Run> run,std::string type,std::string req,std::string value){
  if(shuttingDown||run->cancel)return;
  if(type=="aiDone"||type=="aiError"){
    auto state=states.find(shell);
    if(state==states.end())return;
    auto request=state->second.requests.find(req);
    if(request==state->second.requests.end()||request->second!=run)return;
    state->second.requests.erase(request);
  }
  auto d=CefDictionaryValue::Create();d->SetString("type",type);d->SetString("requestId",req);d->SetString("data",value);
  shell->AiEvent(J(d));
}
void Emit(RootedShell* shell,std::shared_ptr<Run> run,const std::string& type,const std::string& req,const std::string& value){
  if(shuttingDown||run->cancel)return;
  CefPostTask(TID_UI,base::BindOnce(&EmitOnUI,shell,run,type,req,value));
}
using HttpHandle=RootedHttpHandle;
void Stream(RootedShell* s,std::shared_ptr<Run> run,std::string id,std::string url,std::string token,std::string kind,std::string body,std::string auth){
  auto error=[&](const std::string& message,int status=0,const std::string& code="",const std::string& retry=""){
    auto d=CefDictionaryValue::Create();d->SetString("message",message);d->SetInt("status",status);d->SetString("code",code);d->SetString("retryAfter",retry);Emit(s,run,"aiError",id,J(d));
  };
  std::wstring wide=CefString(url).ToWString();URL_COMPONENTS u{};u.dwStructSize=sizeof(u);u.dwHostNameLength=u.dwUrlPathLength=u.dwExtraInfoLength=static_cast<DWORD>(-1);
  if(!WinHttpCrackUrl(wide.c_str(),0,0,&u)){error("Invalid endpoint");return;}
  HttpHandle session{WinHttpOpen(L"ROOTED/0.3",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,WINHTTP_FLAG_ASYNC)};
  if(!session.h){error("WinHTTP initialization failed");return;}
  WinHttpSetTimeouts(session,10000,15000,120000,180000);
  HttpHandle connect{WinHttpConnect(session,std::wstring(u.lpszHostName,u.dwHostNameLength).c_str(),u.nPort,0)};
  std::wstring path(u.lpszUrlPath,u.dwUrlPathLength);if(path.empty())path=L"/";
  HttpHandle request{WinHttpOpenRequest(connect,L"POST",path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,u.nScheme==INTERNET_SCHEME_HTTPS?WINHTTP_FLAG_SECURE:0)};
  if(!request.h||!request.Track(run)){error("Cannot create HTTP request or cancelled");return;}
  DWORD disable=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;WinHttpSetOption(request,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable));
  std::wstring headers=L"Content-Type: application/json\r\nAccept: text/event-stream, application/json\r\n";
  if(auth.empty())auth=kind=="anthropic"?"x-api-key":"bearer";
  if(kind=="anthropic")headers+=L"anthropic-version: 2023-06-01\r\n";
  if(!token.empty()&&auth!="none")headers+=CefString(auth=="x-api-key"?"x-api-key: "+token+"\r\n":"Authorization: Bearer "+token+"\r\n").ToWString();
  std::string redactToken=token;
  bool ok=!run->cancel&&request.Send(headers,body.data(),static_cast<DWORD>(body.size()));
  SecureZeroMemory(token.data(),token.size());SecureZeroMemory(headers.data(),headers.size()*sizeof(wchar_t));
  if(!ok){if(!run->cancel)error("Network error or timeout ("+std::to_string(GetLastError())+")",0,"network");return;}
  DWORD status=0,len=sizeof(status);WinHttpQueryHeaders(request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&len,WINHTTP_NO_HEADER_INDEX);
  if(status<200||status>=300){
    wchar_t retry[128]={};DWORD n=sizeof(retry);if(!WinHttpQueryHeaders(request,WINHTTP_QUERY_CUSTOM,L"Retry-After",retry,&n,WINHTTP_NO_HEADER_INDEX))retry[0]=0;
    std::string detail;char small[2048];DWORD read=0;while(detail.size()<16384&&!run->cancel&&request.Read(small,sizeof(small),read)&&read)detail.append(small,read);
    std::string message="HTTP "+std::to_string(status);auto parsed=D(detail);auto err=parsed?parsed->GetDictionary("error"):nullptr;if(err&&!err->GetString("message").empty())message+=" — "+err->GetString("message").ToString().substr(0,800);
    if(!redactToken.empty()){size_t at=0;const std::string hidden="[ключ скрыт]";while((at=message.find(redactToken,at))!=std::string::npos){message.replace(at,redactToken.size(),hidden);at+=hidden.size();}}
    if(status==429)message+=". Лимит провайдера; история сохранена.";
    if(retry[0])message+=" Retry-After: "+CefString(retry).ToString();error(message,static_cast<int>(status),"http",retry[0]?CefString(retry).ToString():"");SecureZeroMemory(redactToken.data(),redactToken.size());return;
  }
  SecureZeroMemory(redactToken.data(),redactToken.size());
  size_t total=0;ULONGLONG start=GetTickCount64();char buf[8192];DWORD count=0;
  while(!run->cancel&&!shuttingDown){
    if(!request.Read(buf,sizeof(buf),count)){error("Response stream interrupted",0,"network");return;}
    if(!count){Emit(s,run,"aiDone",id,"");return;}
    total+=count;if(total>32*1024*1024||GetTickCount64()-start>900000){error("Response limit exceeded");return;}
    Emit(s,run,"aiChunk",id,CefBase64Encode(buf,count));
  }
}

// One observer per operation, timeout and cancellation-bound; never a public CDP socket.
class Cdp;
std::set<Cdp*> cdpJobs;
// Tabs created by the agent's openTab in this session (closeTab allowlist).
// 8.9.9.0: each tab remembers its task (chatId or chatId:subagentId) and marks:
// read (only read), local (page modified locally: setHTML/styles/evaluate/cdp),
// acted (click/fill/select: forms, cart, results), handoff (user must act),
// keep (agent/user asked to keep). scope:"task" closes only the task's
// read-only tabs; marked tabs need force:true.
struct AgentTab {std::string chat,task;std::set<std::string> marks;};
std::map<int,AgentTab> agentTabs;
bool TaskOwnsTab(const AgentTab& t,const std::string& chat,const std::string& task){
  if(t.chat!=chat)return false;
  return t.task==task||t.task.rfind(task+":",0)==0;
}
void MarkTab(int tab,const std::string& mark){auto it=agentTabs.find(tab);if(it!=agentTabs.end())it->second.marks.insert(mark);}
std::string KeepReason(const AgentTab& t){
  for(const char* m:{"handoff","keep","local","acted"})if(t.marks.count(m))return m;
  return "";
}
class Cdp : public CefDevToolsMessageObserver {
 public:
  using Done=std::function<void(bool,CefRefPtr<CefDictionaryValue>)>;
  Cdp(CefRefPtr<CefBrowser> b,std::shared_ptr<Run> r):b_(b),run_(r){cdpJobs.insert(this);}
  ~Cdp() override {cdpJobs.erase(this);}
  int BrowserId() const {return b_?b_->GetIdentifier():0;}
  bool UsesRun(const std::shared_ptr<Run>& r) const {return run_==r;}
  void Abort(){aborted_=true;Finish(false,D("{\"error\":\"Tool cancelled\"}"));reg_=nullptr;b_=nullptr;}

  void Call(const std::string& method,CefRefPtr<CefDictionaryValue> params,Done done){
    done_=std::move(done);if(aborted_||run_->cancel||!b_){Finish(false,D("{\"error\":\"Tool cancelled\"}"));return;}if(!reg_)reg_=b_->GetHost()->AddDevToolsMessageObserver(this);
    id_=RootedDevToolsNextId();int serial=id_;  // shared with the network recorder
    if(!b_->GetHost()->ExecuteDevToolsMethod(id_,method,params)){Finish(false,D("{\"error\":\"CDP method unavailable\"}"));return;}
    CefRefPtr<Cdp> self=this;CefPostDelayedTask(TID_UI,base::BindOnce(&Cdp::Timeout,self,serial),10000);
  }
  static void Timeout(CefRefPtr<Cdp> self,int serial){
    if(self->id_==serial&&self->done_)self->Finish(false,D("{\"error\":\"Tool timeout\"}"));
  }
  void OnDevToolsMethodResult(CefRefPtr<CefBrowser>,int id,bool ok,const void* data,size_t size) override {
    if(id!=id_||!done_)return;if(size>8*1024*1024){Finish(false,D("{\"error\":\"Tool result too large\"}"));return;}auto result=D(std::string(static_cast<const char*>(data),size));
    Finish(ok&&!run_->cancel,result?result:D("{}"));
  }
  void Finish(bool ok,CefRefPtr<CefDictionaryValue> d){CefRefPtr<Cdp> keepAlive=this;if(!done_)return;auto f=std::move(done_);done_=nullptr;f(ok,d);if(!done_){reg_=nullptr;b_=nullptr;}}
 private:
  CefRefPtr<CefBrowser> b_;CefRefPtr<CefRegistration> reg_;std::shared_ptr<Run> run_;int id_=0;Done done_;bool aborted_=false;
  IMPLEMENT_REFCOUNTING(Cdp);
};
void CancelCdp(int browserId=0,std::shared_ptr<Run> run=nullptr){std::vector<CefRefPtr<Cdp>> jobs;for(auto* job:cdpJobs)if((browserId&&job->BrowserId()==browserId)||(run&&job->UsesRun(run))||(!browserId&&!run))jobs.push_back(job);for(auto& job:jobs)job->Abort();}
bool WebTab(CefRefPtr<CefBrowser> b){if(!b||!b->IsValid())return false;std::string url=b->GetMainFrame()->GetURL();return url.rfind("https://",0)==0||url.rfind("http://",0)==0;}
// Bounded, per-tab DevTools event buffer. Nothing is broadcast to other tabs.
class PageMonitor : public CefDevToolsMessageObserver {
 public:
  struct Entry {std::string method,json;};
  CefRefPtr<CefRegistration> registration;std::vector<Entry> events;
  void OnDevToolsEvent(CefRefPtr<CefBrowser>,const CefString& method,const void* params,size_t size) override {
    const std::string m=method;
    if(m.rfind("Network.",0)!=0&&m!="Runtime.consoleAPICalled"&&m!="Runtime.exceptionThrown"&&m!="Debugger.scriptParsed"&&m!="Log.entryAdded")return;
    if(size>128*1024)return;
    events.push_back({m,std::string(static_cast<const char*>(params),size)});
    if(events.size()>600)events.erase(events.begin(),events.begin()+100);
  }
  IMPLEMENT_REFCOUNTING(PageMonitor);
};
std::map<int,CefRefPtr<PageMonitor>> monitors;
void StopMonitors(){for(auto& e:monitors)e.second->registration=nullptr;monitors.clear();}
std::string SliceResult(CefRefPtr<CefDictionaryValue> r,const std::string& key,CefRefPtr<CefDictionaryValue> a){
  std::string text=r->GetString(key);size_t offset=static_cast<size_t>((std::max)(0,a->GetInt("offset")));size_t limit=static_cast<size_t>((std::max)(1,(std::min)(200000,a->HasKey("limit")?a->GetInt("limit"):60000)));
  auto out=CefDictionaryValue::Create();out->SetString(key,text.substr((std::min)(offset,text.size()),limit));out->SetInt("totalCharacters",static_cast<int>(text.size()));if(offset+limit<text.size())out->SetInt("nextOffset",static_cast<int>(offset+limit));else out->SetNull("nextOffset");out->SetBool("base64Encoded",r->GetBool("base64Encoded"));out->SetBool("untrusted",true);return J(out);
}
// BUGS-r8955 §20: explain WHY a DevTools call failed. «Page changed or tool
// cancelled» after exactly 10 s was really a timeout: with Debugger enabled a
// site's `debugger;` statement paused the renderer, so every later
// getFrameTree/evaluate hung. Pauses are now skipped (setSkipAllPauses) and a
// real navigation is reported immediately and distinctly.
std::string CdpWhy(CefRefPtr<CefDictionaryValue> r,bool nav_changed,const std::string& base){
  if(nav_changed)return base+": the page navigated (document changed) during the call; re-read the page before retrying";
  std::string e=r?r->GetString("error"):std::string();if(e.empty()&&r)e=r->GetString("message");
  if(e=="Tool timeout")return base+": the page did not answer DevTools within 10 s (renderer busy or paused); retry re-reads the current state";
  return e.empty()?base:base+": "+e;
}
bool AdvancedTool(RootedShell* s,CefRefPtr<CefBrowser> b,std::shared_ptr<Run> run,const std::string& op,CefRefPtr<CefDictionaryValue> a,CefRefPtr<AiCallback> cb,int tab){
  if(op=="devtools"){s->ActivateTab(tab);s->ShowDevTools();cb->Success("{\"opened\":true}");return true;}
  const int bid=b->GetIdentifier();
  if(op=="consoleLog"&&!monitors.count(bid)){
    if(monitors.size()>=16){auto old=monitors.begin();old->second->registration=nullptr;monitors.erase(old);}
    CefRefPtr<PageMonitor> monitor=new PageMonitor();monitor->registration=b->GetHost()->AddDevToolsMessageObserver(monitor);monitors[bid]=monitor;
    CefRefPtr<Cdp> job=new Cdp(b,run);int version=s->NavVersion(tab);
    job->Call("Runtime.enable",nullptr,[s,b,run,a,cb,tab,version,job,bid](bool ok,CefRefPtr<CefDictionaryValue>){
      if(!ok||s->NavVersion(tab)!=version){AiTabClosing(bid);cb->Failure(-1,"Console unavailable or page changed");return;}
      job->Call("Log.enable",nullptr,[s,b,run,a,cb,tab,version](bool,CefRefPtr<CefDictionaryValue>){if(run->cancel||s->NavVersion(tab)!=version){cb->Failure(-1,"Console cancelled or page changed");return;}AdvancedTool(s,b,run,"consoleLog",a,cb,tab);});
    });return true;
  }
  if(op=="networkLog"||op=="consoleLog"||op=="sourceResources"){
    auto it=monitors.find(bid);if(it==monitors.end()){cb->Failure(-1,"Call networkStart first; only subsequent events are captured");return true;}
    auto list=CefListValue::Create();int matched=0,n=0,offset=(std::max)(0,a->GetInt("offset")),limit=(std::max)(1,(std::min)(100,a->HasKey("limit")?a->GetInt("limit"):40));
    for(const auto& e:it->second->events){bool match=op=="networkLog"?e.method.rfind("Network.",0)==0:op=="sourceResources"?e.method=="Debugger.scriptParsed":(e.method.rfind("Runtime.",0)==0||e.method=="Log.entryAdded");if(!match)continue;if(matched++<offset||n>=limit)continue;auto x=CefDictionaryValue::Create();x->SetString("method",e.method);x->SetDictionary("params",D(e.json));list->SetDictionary(n++,x);}
    auto out=CefDictionaryValue::Create();out->SetList("events",list);out->SetInt("retained",matched);if(offset+n<matched)out->SetInt("nextOffset",offset+n);out->SetBool("untrusted",true);out->SetString("note","Bounded rolling log: up to 600 events. Console monitoring starts automatically; Chromium may replay buffered messages. Earlier/evicted messages are not guaranteed.");cb->Success(J(out));return true;
  }
  std::string method;auto params=CefDictionaryValue::Create();
  if(op=="networkStart"){
    if(!monitors.count(bid)){if(monitors.size()>=16){auto oldest=monitors.begin();oldest->second->registration=nullptr;monitors.erase(oldest);}CefRefPtr<PageMonitor> m=new PageMonitor();m->registration=b->GetHost()->AddDevToolsMessageObserver(m);monitors[bid]=m;}
    CefRefPtr<Cdp> job=new Cdp(b,run);
    job->Call("Network.enable",D("{\"maxTotalBufferSize\":16000000,\"maxResourceBufferSize\":2000000}"),[job,cb](bool ok,CefRefPtr<CefDictionaryValue>){if(!ok){cb->Failure(-1,"Network monitor unavailable");return;}job->Call("Runtime.enable",nullptr,[job,cb](bool ok,CefRefPtr<CefDictionaryValue>){if(!ok){cb->Failure(-1,"Console monitor unavailable");return;}job->Call("Debugger.enable",nullptr,[job,cb](bool ok,CefRefPtr<CefDictionaryValue>){if(ok)job->Call("Debugger.setSkipAllPauses",D("{\"skip\":true}"),[](bool,CefRefPtr<CefDictionaryValue>){});if(ok)cb->Success("{\"monitoring\":true,\"note\":\"Only subsequent events; reload to capture page load\"}");else cb->Failure(-1,"Script monitor unavailable");});});});return true;
  }
  if(op=="evaluate"){method="Runtime.evaluate";std::string expr=a->GetString("expression");if(expr.empty()||expr.size()>512000){cb->Failure(-2,"Expression must be 1–512000 bytes");return true;}params->SetString("expression",expr);params->SetBool("awaitPromise",true);params->SetBool("returnByValue",true);params->SetBool("userGesture",true);params->SetDouble("timeout",8000);}
  else if(op=="cookies"){method="Network.getCookies";auto urls=CefListValue::Create();urls->SetString(0,b->GetMainFrame()->GetURL());params->SetList("urls",urls);}
  else if(op=="setCookie"||op=="deleteCookie"){method=op=="setCookie"?"Network.setCookie":"Network.deleteCookies";params=a->Copy(false);params->Remove("task");params->Remove("silent");params->Remove("tabId");params->SetString("url",b->GetMainFrame()->GetURL());if(params->GetString("name").empty()){cb->Failure(-2,"Cookie name required");return true;}}
  else if(op=="responseBody"){method="Network.getResponseBody";params->SetString("requestId",a->GetString("requestId"));}
  else if(op=="scriptSource"){method="Debugger.getScriptSource";params->SetString("scriptId",a->GetString("scriptId"));}
  else if(op=="cdp"){
    method=a->GetString("method");auto raw=a->GetDictionary("params");params=raw?raw->Copy(false):CefDictionaryValue::Create();
    // Do not expose browser targets, native storage, files or password-manager APIs.
    const auto dot=method.find('.');std::string domain=method.substr(0,dot);
    static const std::set<std::string> domains={"Runtime","DOM","CSS","Network","Page","Debugger","Log","Input","Emulation","Accessibility","DOMSnapshot","Animation","Overlay","Performance"};
    static const std::set<std::string> blocked={"Page.setDownloadBehavior","Page.navigate","Page.navigateToHistoryEntry","Page.createIsolatedWorld","Page.addScriptToEvaluateOnNewDocument","Page.crash","Page.close","Debugger.pause","Network.getAllCookies","Network.setCookies","Network.clearBrowserCookies","Network.clearBrowserCache","Emulation.setAutomationOverride"};
    if(!domains.count(domain)||blocked.count(method)){cb->Failure(-3,"Method is outside this web tab capability. Use navigate/cookies/setCookie tools for scoped operations.");return true;}
    if(method=="Network.getCookies"||method=="Network.setCookie"||method=="Network.deleteCookies"){cb->Failure(-3,"Use scoped cookies/setCookie/deleteCookie tools");return true;}
  }else return false;
  CefRefPtr<Cdp> job=new Cdp(b,run);int version=s->NavVersion(tab);
  job->Call(method,params,[s,tab,version,cb,a,op,job,method](bool ok,CefRefPtr<CefDictionaryValue> r){if(!ok||s->NavVersion(tab)!=version){cb->Failure(-1,CdpWhy(r,s->NavVersion(tab)!=version,"DevTools failed, was cancelled or document changed; verify before retrying"));return;}if(method=="Debugger.enable")job->Call("Debugger.setSkipAllPauses",D("{\"skip\":true}"),[](bool,CefRefPtr<CefDictionaryValue>){});if(op=="responseBody"||op=="scriptSource"){cb->Success(SliceResult(r,op=="responseBody"?"body":"scriptSource",a));return;}if(op=="evaluate"&&r->HasKey("exceptionDetails")){cb->Failure(-1,J(r));return;}cb->Success(J(r));});return true;
}

void JsonReplyOnUI(std::shared_ptr<Run> run,CefRefPtr<AiCallback> cb,std::string result,std::string error){if(shuttingDown)return;if(run->cancel){cb->Failure(-1,"Cancelled");return;}if(error.empty())cb->Success(result);else cb->Failure(-1,error);}
void FetchJson(std::shared_ptr<Run> run,CefRefPtr<AiCallback> cb,std::string url,std::string token,std::string auth,std::string kind){
  std::string result,error;auto finish=[&](){SecureZeroMemory(token.data(),token.size());CefPostTask(TID_UI,base::BindOnce(&JsonReplyOnUI,run,cb,result,error));};
  std::wstring wide=CefString(url).ToWString();URL_COMPONENTS u{};u.dwStructSize=sizeof(u);u.dwHostNameLength=u.dwUrlPathLength=u.dwExtraInfoLength=static_cast<DWORD>(-1);
  if(!WinHttpCrackUrl(wide.c_str(),0,0,&u)){error="Invalid catalog URL";finish();return;}
  HttpHandle session{WinHttpOpen(L"ROOTED/0.4",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,WINHTTP_FLAG_ASYNC)};
  if(!session.h){error="HTTP initialization failed";finish();return;}WinHttpSetTimeouts(session,10000,15000,15000,30000);
  HttpHandle connection{WinHttpConnect(session,std::wstring(u.lpszHostName,u.dwHostNameLength).c_str(),u.nPort,0)};
  std::wstring path(u.lpszUrlPath,u.dwUrlPathLength);if(u.dwExtraInfoLength)path+=std::wstring(u.lpszExtraInfo,u.dwExtraInfoLength);
  HttpHandle request{WinHttpOpenRequest(connection,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,u.nScheme==INTERNET_SCHEME_HTTPS?WINHTTP_FLAG_SECURE:0)};
  if(!request.h||!request.Track(run)){error="Cannot open catalog request or cancelled";finish();return;}
  DWORD disable=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;WinHttpSetOption(request,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable));
  std::wstring headers=L"Accept: application/json\r\n";if(kind=="anthropic")headers+=L"anthropic-version: 2023-06-01\r\n";if(!token.empty()&&auth!="none")headers+=CefString(auth=="x-api-key"?"x-api-key: "+token+"\r\n":"Authorization: Bearer "+token+"\r\n").ToWString();
  bool ok=!run->cancel&&request.Send(headers,nullptr,0);SecureZeroMemory(headers.data(),headers.size()*sizeof(wchar_t));
  DWORD status=0,len=sizeof(status);if(ok)WinHttpQueryHeaders(request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&len,WINHTTP_NO_HEADER_INDEX);
  if(!ok||status<200||status>=300){error="Catalog HTTP "+std::to_string(status)+". Existing models have not changed.";finish();return;}
  char bytes[16384];DWORD n=0;ULONGLONG start=GetTickCount64();
  while(!run->cancel){if(!request.Read(bytes,sizeof(bytes),n)){error="Catalog download interrupted";break;}if(!n)break;result.append(bytes,n);if(result.size()>32*1024*1024||GetTickCount64()-start>90000){error="Catalog exceeds download limit";break;}}
  if(error.empty()&&!D(result))error="Catalog did not return a JSON object";finish();
}

// 8.9.9.0: in Confirm mode the panel shows its in-chat card first and sends
// confirmed:true. The native dialog stays as a fallback, now owned by the
// browser window instead of floating ownerless behind it.
bool Confirm(RootedShell* s,bool preconfirmed,const std::string& text,const wchar_t* title,UINT icon){
  if(preconfirmed)return true;
  CefSetOSModalLoop(true);int yes=MessageBoxW(s?s->NativeWindow():nullptr,CefString(text).ToWString().c_str(),title,MB_YESNO|icon|MB_DEFBUTTON2);CefSetOSModalLoop(false);
  return yes==IDYES;
}
void Tool(RootedShell* s,CefRefPtr<CefDictionaryValue> d,CefRefPtr<AiCallback> cb){
  auto& state=states[s];auto run=state.run;std::string op=d->GetString("op");auto a=d->GetDictionary("args");if(!a)a=CefDictionaryValue::Create();
  const bool preconfirmed=d->GetBool("confirmed");
  // Task identity for tab ownership / network watches: chatId or chatId:subagentId.
  std::string taskKey=d->GetString("taskId");if(taskKey.empty()||taskKey.size()>120||taskKey.rfind(state.chatId,0)!=0)taskKey=state.chatId;
  if(op=="netRecordStart"||op=="netRecordStop"||op=="netFiles"||op=="netRead"||op=="netGrep"||op=="netExportHar"||op=="netWatch"||op=="netWatchList"||op=="netWatchStop"||op=="netWait"){
    // Network observation is reading: allowed in every mode, never confirmed.
    if(run->cancel){cb->Failure(-1,"Cancelled");return;}
    RootedNetTool(s,state.chatId,taskKey,op,a,d->GetInt("tabId"),cb);return;
  }
  if(op=="telegramSendFile"){
    if(state.mode=="read"){cb->Failure(-3,"Read-only mode: Telegram file sending requires Confirm or Full access");return;}
    if(run->cancel){cb->Failure(-1,"Cancelled");return;}
    RootedTelegramFile(s->NativeWindow(),a,run,cb);return;
  }
  if(op=="memoryList"||op=="memoryRead"||op=="memoryWrite"){
    if(!state.memory){cb->Failure(-3,"Memory disabled by user");return;}
    RootedMemory(state.chatId,op,a,cb,false);return;
  }
  static const std::map<std::string,std::string> module_ops={
    {"modulesList","modules.list"},{"modulesReadCode","modules.readCode"},
    {"modulesAnalyzeCode","modules.analyzeCode"},{"modulesWrite","modules.write"},
    {"modulesCreate","modules.create"}};
  if(auto module=module_ops.find(op);module!=module_ops.end()){
    const bool write=module->second=="modules.write"||module->second=="modules.create";
    if(write&&state.mode=="read"){cb->Failure(-3,"Read-only mode. Module writes require Confirm or Full access.");return;}
    if(run->cancel){cb->Failure(-1,"Cancelled");return;}
    std::string result,message;int code=0;
    if(!RootedModulesAiTool(module->second,a,&result,&code,&message)){cb->Failure(-3,"Unknown module tool");return;}
    if(code)cb->Failure(code,message);else cb->Success(result);
    return;
  }
  const bool design_write=op=="designPatch"||op=="designReplace"||op=="designReset"||op=="designProfileSave"||op=="designProfileRename"||op=="designProfileDelete"||op=="designProfileActivate";
  const bool design_tool=design_write||op=="designGet"||op=="designProfiles";
  if(design_tool){
    if(design_write&&state.mode=="read"){cb->Failure(-3,"Read-only mode. Design changes require Confirm or Full access.");return;}
    if(design_write&&state.mode=="confirm"){std::string label=op;if(!a->GetString("name").empty())label+=" — "+a->GetString("name").ToString();if(!Confirm(s,preconfirmed,"ИИ хочет изменить оформление браузера: "+label+".\n\nРазрешить одно действие?",L"ROOTED — Design API",MB_ICONWARNING)){cb->Failure(-3,"User denied design action");return;}}
    if(run->cancel){cb->Failure(-1,"Cancelled");return;}
    if(op=="designGet"){auto out=CefDictionaryValue::Create();out->SetDictionary("design",D(RootedDesignJson()));out->SetDictionary("profiles",D(RootedDesignProfilesJson()));out->SetString("api","rooted.design/v1");cb->Success(J(out));return;}
    if(op=="designProfiles"){cb->Success(RootedDesignProfilesJson());return;}
    const int expected=a->HasKey("expectedRevision")?a->GetInt("expectedRevision"):-1;std::string saved,profiles,error;bool ok=false;
    if(op=="designPatch")ok=RootedDesignPatch(a->GetDictionary("patch"),expected,&saved,&error);else if(op=="designReplace")ok=RootedDesignSave(a->GetDictionary("design"),expected,&saved,&error);else if(op=="designReset")ok=RootedDesignReset(expected,&saved,&error);else if(op=="designProfileSave")ok=RootedDesignProfileSave(a->GetString("id"),a->GetString("name"),nullptr,-1,&saved,&profiles,&error);else if(op=="designProfileRename")ok=RootedDesignProfileRename(a->GetString("id"),a->GetString("name"),&profiles,&error);else if(op=="designProfileDelete")ok=RootedDesignProfileDelete(a->GetString("id"),&profiles,&error);else if(op=="designProfileActivate")ok=RootedDesignProfileActivate(a->GetString("id"),expected,&saved,&profiles,&error);
    if(!ok){cb->Failure(error=="revision-conflict"?-9:-2,error);return;}s->SettingsChanged();if(op=="designProfileActivate"){auto out=CefDictionaryValue::Create();out->SetDictionary("design",D(saved));out->SetDictionary("profiles",D(profiles));cb->Success(J(out));return;}cb->Success(!saved.empty()?saved:profiles);return;
  }
  if(op=="apiSchema"){
    const std::string surface=a->HasKey("surface")?a->GetString("surface").ToString():"module";
    if(surface!="module"&&surface!="automation"&&surface!="ai"){cb->Failure(-32602,"surface must be module, automation or ai");return;}
    cb->Success(RootedApiSchemaJson(surface));return;
  }
  if(op=="browserHelp"){
    auto root=RootedPrivate::Parse(RootedBrowserHelpJson()),out=CefDictionaryValue::Create();auto topics=root->GetList("topics"),result=CefListValue::Create();
    auto lower=[](std::string s){std::wstring w=CefString(s).ToWString();if(!w.empty())CharLowerBuffW(w.data(),static_cast<DWORD>(w.size()));return w;};
    std::wstring query=lower(a->GetString("query").ToString().substr(0,2048));std::vector<std::wstring> words;std::wstring word;for(auto c:query){if(c<=L' '||std::wstring(L",.:;?!/()[]").find(c)!=std::wstring::npos){if(word.size()>2)words.push_back(word);word.clear();}else word+=c;}if(word.size()>2)words.push_back(word);if(words.size()>32)words.resize(32);
    std::vector<std::pair<int,int>> ranked;std::string topic=a->GetString("topic");
    for(size_t i=0;i<topics->GetSize();++i){auto t=topics->GetDictionary(i);int score=topic==t->GetString("id").ToString()?100:0;auto text=lower(t->GetString("keywords").ToString()+" "+t->GetString("title").ToString()+" "+t->GetString("text").ToString());for(auto& w:words)if(text.find(w)!=std::wstring::npos)++score;if(score)ranked.push_back({score,static_cast<int>(i)});}
    std::sort(ranked.rbegin(),ranked.rend());int n=0;for(auto [score,i]:ranked){if(n==3)break;auto t=topics->GetDictionary(i)->Copy(false);t->Remove("keywords");result->SetDictionary(n++,t);}
    if(!n)for(size_t i=0;i<topics->GetSize();++i){auto t=topics->GetDictionary(i),x=CefDictionaryValue::Create();x->SetString("id",t->GetString("id"));x->SetString("title",t->GetString("title"));result->SetDictionary(n++,x);}
    out->SetList("topics",result);
    out->SetString("apiRevision",kRootedApiRevision);
    out->SetString("helpRevision",root->GetString("apiRevision"));
    out->SetBool("revisionMatches",root->GetString("apiRevision")==kRootedApiRevision);
    out->SetBool("automaticallyRegenerated",true);
    out->SetString("source","Generated ROOTED help; exact schemas: system.list / app.apiSchema (AI tool: apiSchema)");
    cb->Success(J(out));return;
  }
  if(op=="tabs"){cb->Success(s->TabsForAI());return;}
  if(op=="openTab"){
    if(state.mode=="read"){cb->Failure(-3,"Read-only mode");return;}
    const std::string url=a->GetString("url");CefURLParts parts;
    if(!CefParseURL(url,parts)||!CefString(&parts.username).empty()||!CefString(&parts.password).empty()||(CefString(&parts.scheme)!="http"&&CefString(&parts.scheme)!="https")){cb->Failure(-3,"Only HTTP(S) URLs without credentials");return;}
    if(state.mode=="confirm"&&!Confirm(s,preconfirmed,"ИИ хочет открыть вкладку: "+url,L"ROOTED — открыть вкладку",0)){cb->Failure(-3,"User denied action");return;}
    if(run->cancel){cb->Failure(-1,"Cancelled");return;}
    // Presentation preference, NOT a permission check. Explicit openTab choice wins.
    const bool background=a->HasKey("background") ? a->GetBool("background")
      : (a->GetBool("silent") || state.interaction!="visible");
    const auto id=s->NewTab(url,!background);if(!id){cb->Failure(-1,"Could not create tab");return;}
    agentTabs[static_cast<int>(id)]=AgentTab{state.chatId,taskKey,{"read"}};
    auto out=CefDictionaryValue::Create();out->SetInt("tabId",static_cast<int>(id));out->SetBool("background",background);out->SetString("note","Tab created; navigation is asynchronous. Refresh snapshot; do not create another tab as a loading retry.");cb->Success(J(out));return;
  }
  if(op=="closeTab"){
    // BUGS-r8955 §14: agents may close ONLY tabs they opened via openTab in
    // this browser session. User tabs are refused, never silently closed.
    // 8.9.9.0: scope:"task" = this task's tabs (main task includes its
    // subagents). Tabs marked local/acted/handoff/keep stay open unless force.
    if(state.mode=="read"){cb->Failure(-3,"Read-only mode");return;}
    const bool force=a->GetBool("force");
    std::vector<int> ids;
    if(a->GetString("scope")=="task")for(auto& [id,t]:agentTabs)if(TaskOwnsTab(t,state.chatId,taskKey))ids.push_back(id);
    std::set<int> explicitIds;
    if(auto list=a->GetList("tabIds"))for(size_t i=0;i<list->GetSize()&&i<100;++i){ids.push_back(list->GetInt(i));explicitIds.insert(list->GetInt(i));}
    if(a->HasKey("tabId")){ids.push_back(a->GetInt("tabId"));explicitIds.insert(a->GetInt("tabId"));}
    std::sort(ids.begin(),ids.end());ids.erase(std::unique(ids.begin(),ids.end()),ids.end());
    if(ids.empty()){
      if(a->GetString("scope")=="task"){auto out=CefDictionaryValue::Create();out->SetList("closed",CefListValue::Create());out->SetList("kept",CefListValue::Create());out->SetList("refused",CefListValue::Create());out->SetString("note","This task has no open agent tabs");cb->Success(J(out));return;}
      cb->Failure(-2,"Pass tabId, tabIds or scope:\"task\"");return;
    }
    if(run->cancel){cb->Failure(-1,"Cancelled");return;}
    auto closed=CefListValue::Create(),refused=CefListValue::Create(),kept=CefListValue::Create();int nc=0,nr=0,nk=0;std::vector<int> closing,foreign;
    for(int id:ids){
      auto o=RootedShell::OwnerForTab(id);auto it=agentTabs.find(id);
      // 8.9.10.1 (owner notes 8.9.9.9 §4): a direct user request («закрой
      // вкладку 5») = explicit tabId/tabIds + force:true. Then a user tab or a
      // tab of another chat is closed too (Ask first still asks, Read only is
      // refused above). Without force the old rule stays: own tabs only.
      const bool asked=force&&explicitIds.count(id);
      std::string why=!o?"missing or already closed":asked?"":it==agentTabs.end()?"not opened by the agent: closed only on the user's direct request (pass force:true with this tabId)":it->second.chat!=state.chatId?"opened by another chat's task: closed only on the user's direct request (pass force:true with this tabId)":!TaskOwnsTab(it->second,state.chatId,taskKey)&&taskKey!=state.chatId?"opened by another task (subagent)":"";
      if(!why.empty()){auto x=CefDictionaryValue::Create();x->SetInt("tabId",id);x->SetString("reason",why);refused->SetDictionary(nr++,x);if(!o)agentTabs.erase(id);continue;}
      if(asked&&(it==agentTabs.end()||it->second.chat!=state.chatId)){foreign.push_back(id);closing.push_back(id);continue;}
      const std::string keep=force?std::string():KeepReason(it->second);
      if(!keep.empty()){auto x=CefDictionaryValue::Create();x->SetInt("tabId",id);x->SetString("mark",keep);x->SetString("reason",keep=="handoff"?"user handoff tab: never closed automatically":keep=="keep"?"marked keep":keep=="local"?"page modified locally for the user":"agent acted here (form/cart/result)");kept->SetDictionary(nk++,x);continue;}
      closing.push_back(id);
    }
    if(!closing.empty()&&state.mode=="confirm"){
      std::string text=foreign.empty()?"ИИ хочет закрыть открытые им вкладки: "+std::to_string(closing.size()):"ИИ хочет закрыть вкладки по вашей просьбе: "+std::to_string(closing.size())+" (из них не открытых этим чатом: "+std::to_string(foreign.size())+")";
      if(!Confirm(s,preconfirmed,text,L"ROOTED — закрыть вкладки",0)){cb->Failure(-3,"User denied action");return;}
    }
    for(int id:closing){auto o=RootedShell::OwnerForTab(id);if(o)o->CloseTab(id);agentTabs.erase(id);closed->SetInt(nc++,id);}
    int remaining=0;for(auto& [id,t]:agentTabs)if(TaskOwnsTab(t,state.chatId,taskKey))++remaining;
    auto out=CefDictionaryValue::Create();out->SetList("closed",closed);out->SetList("kept",kept);out->SetList("refused",refused);out->SetInt("remainingTaskTabs",remaining);
    if(nr&&!nc)out->SetString("note","Nothing was closed. Tell the user plainly which tabs were NOT closed and why; never report this as success.");
    else if(nk)out->SetString("note","Kept tabs stay open for the user; list them in the final answer. Pass force:true only when the user asked to close them.");
    else if(nr)out->SetString("note","Some tabs were not closed (see refused); tell the user which and why.");
    cb->Success(J(out));return;
  }
  if(op=="keepTab"){
    // Marks an agent tab so cleanup never closes it (keep / handoff), or clears keep.
    const int id=a->GetInt("tabId");auto it=agentTabs.find(id);
    if(it==agentTabs.end()||it->second.chat!=state.chatId){cb->Failure(-2,"Only tabs opened by this chat's agent can be marked; user tabs are never closed by the agent anyway");return;}
    std::string mark=a->GetString("mark");if(mark.empty())mark="keep";
    if(mark!="keep"&&mark!="handoff"){cb->Failure(-2,"mark must be keep or handoff");return;}
    if(a->HasKey("keep")&&!a->GetBool("keep"))it->second.marks.erase(mark);else it->second.marks.insert(mark);
    auto out=CefDictionaryValue::Create();auto marks=CefListValue::Create();int n=0;for(auto& m:it->second.marks)marks->SetString(n++,m);
    out->SetInt("tabId",id);out->SetList("marks",marks);out->SetString("task",it->second.task);cb->Success(J(out));return;
  }
  const int tab=d->GetInt("tabId");auto owner=RootedShell::OwnerForTab(tab);
  if(!owner){cb->Failure(-4,"TAB_CLOSED_OR_MISSING: task continues. Call tabs and explicitly choose a tabId, or openTab. Never substitute the user's active tab.");return;}
  auto b=owner->BrowserForAI(tab);
  if(!b){cb->Failure(-5,"TAB_LOADING: browser is attaching. Retry snapshot, not openTab.");return;}
  // No activity/visibility gate. silent only suppresses incidental scrolling
  // in structured DOM tools; it never disables JavaScript, CDP or mutations.
  a=a->Copy(false);a->Remove("tabId");
  if(!a->HasKey("silent"))a->SetBool("silent",state.interaction!="visible");
  if(!WebTab(b)){cb->Failure(-3,"Only HTTP(S) tabs are available. Local files and internal pages are blocked.");return;}
  static const std::set<std::string> methods={"selection","snapshot","extract","query","inspect","designElement","findText","waitFor","scroll","styles","click","fill","select","screenshot","frames","navigate","activate","back","reload","source","setHTML","setStyles","injectCSS","removeElement","removeAds","evaluate","cdp","networkStart","networkLog","responseBody","cookies","setCookie","deleteCookie","consoleLog","sourceResources","scriptSource","devtools","clickAt","handoffProbe"};
  if(!methods.count(op)){cb->Failure(-3,"Unknown browser tool. Password manager and internal pages are unavailable.");return;}
  // 8.9.9.0: network/source observation (networkStart/networkLog/responseBody,
  // sourceResources/scriptSource) is reading: no confirmation, allowed in read mode.
  static const std::set<std::string> restricted={"click","clickAt","fill","select","navigate","back","reload","setHTML","setStyles","injectCSS","removeElement","removeAds","evaluate","cdp","cookies","setCookie","deleteCookie"};
  if(restricted.count(op)){
    if(state.mode=="read"){cb->Failure(-3,"Read-only mode. Choose Full browser access or Confirm actions.");return;}
    if(state.mode=="confirm"&&!Confirm(owner,preconfirmed,"ИИ хочет выполнить "+op+" во вкладке "+std::to_string(tab)+".\n\nАргументы: "+J(a)+"\n\nРазрешить одно действие? Оно может отправить данные или изменить страницу.",L"ROOTED — подтверждение действия",MB_ICONWARNING)){cb->Failure(-3,"User denied action");return;}
    if(run->cancel||!WebTab(b)){cb->Failure(-1,"Cancelled or tab unavailable");return;}
  }
  {
    static const std::set<std::string> local={"setHTML","setStyles","injectCSS","removeElement","removeAds","evaluate","cdp"};
    static const std::set<std::string> acted={"click","clickAt","fill","select"};
    if(local.count(op))MarkTab(tab,"local");else if(acted.count(op))MarkTab(tab,"acted");
  }
  if(op=="clickAt"){
    // Real pointer input at viewport CSS pixels (image captchas, canvas widgets).
    const double x=a->GetType("x")==VTYPE_INT?a->GetInt("x"):a->GetDouble("x"),y=a->GetType("y")==VTYPE_INT?a->GetInt("y"):a->GetDouble("y");
    if(x<0||y<0||x>20000||y>20000){cb->Failure(-2,"x/y must be viewport CSS pixels from a screenshot");return;}
    CefRefPtr<Cdp> job=new Cdp(b,run);int version=owner->NavVersion(tab);
    auto ev=[x,y](const char* type){auto p=CefDictionaryValue::Create();p->SetString("type",type);p->SetDouble("x",x);p->SetDouble("y",y);p->SetString("button",std::string(type)=="mouseMoved"?"none":"left");p->SetInt("clickCount",std::string(type)=="mouseMoved"?0:1);if(std::string(type)=="mousePressed")p->SetInt("buttons",1);return p;};
    job->Call("Input.dispatchMouseEvent",ev("mouseMoved"),[job,ev,cb,owner,tab,version,x,y](bool ok,CefRefPtr<CefDictionaryValue>){
      if(!ok){cb->Failure(-1,"Pointer input failed");return;}
      job->Call("Input.dispatchMouseEvent",ev("mousePressed"),[job,ev,cb,owner,tab,version,x,y](bool ok2,CefRefPtr<CefDictionaryValue>){
        if(!ok2){cb->Failure(-1,"Pointer input failed");return;}
        job->Call("Input.dispatchMouseEvent",ev("mouseReleased"),[cb,owner,tab,version,x,y](bool ok3,CefRefPtr<CefDictionaryValue>){
          if(!ok3){cb->Failure(-1,"Pointer input failed");return;}
          auto out=CefDictionaryValue::Create();out->SetDouble("x",x);out->SetDouble("y",y);out->SetBool("clicked",true);out->SetBool("navigated",owner->NavVersion(tab)!=version);out->SetString("note","Trusted pointer click dispatched; take a screenshot to verify the widget state.");cb->Success(J(out));
        });
      });
    });return;
  }
  if(AdvancedTool(owner,b,run,op,a,cb,tab))return;
  if(op=="activate"){owner->ActivateTab(tab);cb->Success("{\"activated\":true}");return;}
  if(op=="back"){b->GoBack();cb->Success("{\"navigationStarted\":true}");return;}
  if(op=="reload"){b->Reload();cb->Success("{\"navigationStarted\":true}");return;}
  if(op=="navigate"){
    std::string url=a->GetString("url");CefURLParts p;if(!CefParseURL(url,p)||!CefString(&p.username).empty()||!CefString(&p.password).empty()||(CefString(&p.scheme)!="https"&&CefString(&p.scheme)!="http")){cb->Failure(-3,"Only HTTP(S) navigation without credentials is allowed");return;}
    b->GetMainFrame()->LoadURL(url);cb->Success("{\"navigationStarted\":true}");return;
  }
  CefRefPtr<Cdp> job=new Cdp(b,run);std::string original=b->GetMainFrame()->GetURL();int version=s->NavVersion(tab);
  if(op=="frames"){
    job->Call("Page.getFrameTree",nullptr,[cb](bool ok,CefRefPtr<CefDictionaryValue> r){
      // Return only frame IDs, parent IDs and origins, never raw URLs with tokens.
      auto out=CefDictionaryValue::Create();auto list=CefListValue::Create();int i=0;
      std::function<void(CefRefPtr<CefDictionaryValue>)> visit=[&](auto node){if(!node)return;auto frame=node->GetDictionary("frame");if(frame){auto x=CefDictionaryValue::Create();x->SetString("id",frame->GetString("id"));x->SetString("parentId",frame->GetString("parentId"));x->SetString("origin",frame->GetString("securityOrigin"));list->SetDictionary(i++,x);}auto children=node->GetList("childFrames");for(size_t j=0;children&&j<children->GetSize();++j)visit(children->GetDictionary(j));};
      visit(r->GetDictionary("frameTree"));out->SetList("frames",list);if(ok)cb->Success(J(out));else cb->Failure(-1,"Cannot read frames");
    });return;
  }
  job->Call("Page.getFrameTree",nullptr,[job,b,run,op,a,cb,original,s,tab,version](bool ok,CefRefPtr<CefDictionaryValue> r){
    if(!ok||run->cancel||!WebTab(b)||s->NavVersion(tab)!=version||b->GetMainFrame()->GetURL()!=original){cb->Failure(-1,run->cancel?std::string("Page changed or tool cancelled: cancelled"):CdpWhy(r,s->NavVersion(tab)!=version||!WebTab(b)||b->GetMainFrame()->GetURL()!=original,"Page changed or tool cancelled"));return;}
    auto tree=r->GetDictionary("frameTree");if(!tree){cb->Failure(-1,"Missing frame tree");return;}
    std::string frameId=a->GetString("frameId");std::string frameUrl=a->GetString("frameUrl");
    if(frameId.empty()&&!frameUrl.empty()){std::vector<std::string> matches;std::function<void(CefRefPtr<CefDictionaryValue>)> find=[&](auto n){if(!n)return;auto f=n->GetDictionary("frame");if(f&&f->GetString("url")==frameUrl)matches.push_back(f->GetString("id"));auto ch=n->GetList("childFrames");for(size_t i=0;ch&&i<ch->GetSize();++i)find(ch->GetDictionary(i));};find(tree);if(matches.size()!=1){cb->Failure(-1,"Source frame changed or is ambiguous; select text again");return;}frameId=matches[0];}
    if(frameId.empty())frameId=tree->GetDictionary("frame")->GetString("id");
    bool found=false;std::function<void(CefRefPtr<CefDictionaryValue>)> check=[&](auto n){if(!n)return;auto f=n->GetDictionary("frame");if(f&&f->GetString("id")==frameId){std::string u=f->GetString("url");found=u.rfind("https://",0)==0||u.rfind("http://",0)==0;}auto ch=n->GetList("childFrames");for(size_t i=0;ch&&i<ch->GetSize();++i)check(ch->GetDictionary(i));};check(tree);
    if(!found){cb->Failure(-3,"Frame is unavailable or non-web");return;}
    auto p=CefDictionaryValue::Create();p->SetString("frameId",frameId);p->SetString("worldName","ROOTED_PAGE_TOOLS_V4");p->SetBool("grantUniveralAccess",false);
    job->Call("Page.createIsolatedWorld",p,[job,b,run,op,a,cb,original,s,tab,version](bool ok,CefRefPtr<CefDictionaryValue> r){
      if(!ok||run->cancel||!WebTab(b)||s->NavVersion(tab)!=version||b->GetMainFrame()->GetURL()!=original){cb->Failure(-1,"Cannot create page tool context");return;}
      int context=r->GetInt("executionContextId");if(context<=0){cb->Failure(-1,"Missing isolated execution context");return;}auto p=CefDictionaryValue::Create();
      std::string name=op=="screenshot"?"mask":op;
      p->SetString("expression",std::string("(")+kRootedDOM+")("+Q(name)+","+J(a)+")");p->SetInt("contextId",context);p->SetBool("returnByValue",true);p->SetBool("awaitPromise",true);
      job->Call("Runtime.evaluate",p,[job,b,run,op,a,cb,original,context,s,tab,version](bool ok,CefRefPtr<CefDictionaryValue> r){
        if(run->cancel){cb->Failure(-1,"Page tool cancelled");return;}
        if(s->NavVersion(tab)!=version){cb->Failure(-1,"Page navigated during tool execution; refresh context");return;}
        if(!ok){cb->Failure(-1,"CDP evaluation failed: "+J(r).substr(0,1800));return;}
        if(r->HasKey("exceptionDetails")){auto e=r->GetDictionary("exceptionDetails");std::string why=e->GetString("text");auto ex=e->GetDictionary("exception");if(ex&&!ex->GetString("description").empty())why=ex->GetString("description");cb->Failure(-1,"DOM tool "+op+": "+why.substr(0,1600));return;}
        if(op!="screenshot"){auto result=r->GetDictionary("result");auto value=result?result->GetValue("value"):nullptr;cb->Success(value?CefWriteJSON(value,JSON_WRITER_DEFAULT).ToString():"{}");return;}
        if(s->NavVersion(tab)!=version||b->GetMainFrame()->GetURL()!=original){cb->Failure(-1,"Navigation during screenshot");return;}
        auto capture=D("{\"format\":\"jpeg\",\"quality\":70,\"captureBeyondViewport\":false}");
        if(auto clip=a->GetDictionary("clip")){auto c=CefDictionaryValue::Create();for(const char* k:{"x","y","width","height"})c->SetDouble(k,clip->GetType(k)==VTYPE_INT?clip->GetInt(k):clip->GetDouble(k));c->SetDouble("scale",1);if(c->GetDouble("width")>0&&c->GetDouble("height")>0)capture->SetDictionary("clip",c);}
        job->Call("Page.captureScreenshot",capture,[job,a,cb,context,run,s,tab,version](bool ok,CefRefPtr<CefDictionaryValue> image){
          auto unmask=CefDictionaryValue::Create();unmask->SetString("expression","globalThis.__rootedDOMState?.restore?.();true");unmask->SetInt("contextId",context);unmask->SetBool("returnByValue",true);
          job->Call("Runtime.evaluate",unmask,[a,cb,image,ok,run,s,tab,version](bool,CefRefPtr<CefDictionaryValue>){if(!ok||run->cancel||s->NavVersion(tab)!=version){cb->Failure(-1,"Screenshot failed or cancelled");return;}auto out=CefDictionaryValue::Create();out->SetString("mime","image/jpeg");out->SetString("image",image->GetString("data"));out->SetString("note",a->GetBool("showFrames")?"Viewport only. Inputs and editors masked; iframes (captcha widgets) visible. Other page pixels may contain personal data.":"Viewport only. Inputs, editors, iframes and embedded documents masked (showFrames:true shows captcha iframes). Other page pixels may contain personal data.");cb->Success(J(out));});
        });
      });
    });
  });
}
}
void AiTabClosing(int browserId){CancelCdp(browserId);RootedNetTabClosing(browserId);auto it=monitors.find(browserId);if(it!=monitors.end()){it->second->registration=nullptr;monitors.erase(it);}}
void AiCancel(RootedShell* s){CancelChatSearch(s);auto& st=states[s];if(!st.chatId.empty())RootedNetCancelWaits(st.chatId);st.run->Cancel();CancelCdp(0,st.run);for(auto& [id,request]:st.requests)request->Cancel();st.requests.clear();st.run=std::make_shared<Run>();}
void AiWindowOpened(){shuttingDown=false;RootedNotificationsResume();}
void AiRunWorker(std::function<void()> work){
 for(auto it=workers.begin();it!=workers.end();){if(it->done->load()){if(it->thread.joinable())it->thread.join();it=workers.erase(it);}else ++it;}
 auto done=std::make_shared<std::atomic<bool>>(false);
 std::thread thread([done,work=std::move(work)]{try{work();}catch(...){LOG(ERROR)<<"rooted: background operation failed";}done->store(true);});
 workers.push_back({std::move(thread),done});
}
void AiBeginShutdown(){shuttingDown=true;RootedVoiceShutdown();CancelChatSearch(nullptr);RootedNotificationsCancel();CancelCdp();for(auto& [s,st]:states){st.run->Cancel();for(auto& [id,request]:st.requests)request->Cancel();st.requests.clear();}StopMonitors();}
void AiShutdown(){shuttingDown=true;RootedVoiceShutdown();CancelCdp();StopMonitors();RootedNetShutdown();for(auto& [s,st]:states){st.run->Cancel();for(auto& [id,request]:st.requests)request->Cancel();st.requests.clear();}RootedNotificationsCancel();for(auto& w:workers)if(w.thread.joinable())w.thread.join();workers.clear();}
void AiDispatchImpl(RootedShell* s,CefRefPtr<CefDictionaryValue> d,CefRefPtr<AiCallback> cb){
  std::string cmd=d->GetString("cmd");
  if(cmd=="aiCancel"){
    const std::string id=d->GetString("requestId");
    if(id.empty())AiCancel(s);
    else {auto& requests=states[s].requests;auto it=requests.find(id);if(it!=requests.end()){it->second->Cancel();requests.erase(it);}}
    cb->Success("{}");return;
  }
  if(cmd=="aiBindChat"){
    const std::string id=d->GetString("chatId");if(!RootedMemoryID(id)){cb->Failure(-2,"Invalid chat ID");return;}
    states[s].chatId=id;states[s].memory=d->GetBool("memory");cb->Success("{}");return;
  }
  if(cmd=="aiMemoryAccess"){states[s].memory=d->GetBool("enabled");cb->Success("{}");return;}
  // Round 8: chats run concurrently, so tool/checkpoint calls carry their own
  // chat binding and access mode; the shared state is updated atomically
  // with the call instead of by a separate aiBindChat round-trip.
  if((cmd=="aiTool"||cmd=="aiCheckpoint")&&d->HasKey("chatId")){
    const std::string id=d->GetString("chatId");
    if(RootedMemoryID(id))states[s].chatId=id;
    if(d->HasKey("memory"))states[s].memory=d->GetBool("memory");
    if(cmd=="aiTool"){
      const std::string mode=d->GetString("mode");if(mode=="read"||mode=="confirm"||mode=="full")states[s].mode=mode;
      std::string interaction=d->GetString("interaction");if(interaction=="auto"||interaction=="silent")interaction="background";
      if(interaction=="background"||interaction=="visible")states[s].interaction=interaction;
    }
  }
  if(cmd=="aiCheckpoint"){
    if(!states[s].memory){cb->Success("{\"disabled\":true}");return;}
    RootedMemory(states[s].chatId,"checkpoint",d,cb,true);return;
  }
  if(cmd=="aiInteraction") {
    std::string mode=d->GetString("mode");
    // Legacy v6.4 preferences migrate to background presentation, no blocking.
    if(mode=="auto"||mode=="silent")mode="background";
    if(mode!="background"&&mode!="visible"){cb->Failure(-2,"Unknown tab presentation preference");return;}
    states[s].interaction=mode;cb->Success("{}");return;
  }
  if(cmd=="aiMode"){std::string mode=d->GetString("mode");if(mode!="read"&&mode!="confirm"&&mode!="full"){cb->Failure(-2,"Unknown access mode");return;}states[s].mode=mode;cb->Success("{}");return;}
  if(HandleAIChats(d,cb,s)||HandleAIUsage(d,cb)||HandleAIVoice(d,cb))return;
  if(cmd=="aiConfigGet"){
    auto all=Config()->GetList("providers");for(size_t i=0;i<all->GetSize();++i){auto p=all->GetDictionary(i);if(p&&!p->HasKey("id"))p->SetString("id","legacy-"+std::to_string(i));}
    auto clean=Config()->Copy(false);clean->SetString("apiRevision",kRootedApiRevision);auto ps=clean->GetList("providers");for(size_t i=0;i<ps->GetSize();++i){auto p=ps->GetDictionary(i);if(!p)continue;p->SetBool("hasToken",!p->GetString("token").empty());p->Remove("token");}cb->Success(J(clean));return;
  }
  if(cmd=="aiTokenReveal"||cmd=="aiModelsList"){
    auto ps=Config()->GetList("providers");CefRefPtr<CefDictionaryValue> p;
    for(size_t i=0;i<ps->GetSize();++i){auto x=ps->GetDictionary(i);if(x&&x->GetString("id")==d->GetString("providerId")){p=x;break;}}
    if(!p){cb->Failure(-2,"Provider not found. Save it first.");return;}
    if(cmd=="aiTokenReveal"){auto out=CefDictionaryValue::Create();out->SetString("token",p->GetString("token"));cb->Success(J(out));return;}
    std::string base=p->GetString("baseURL");if(!Endpoint(base)){cb->Failure(-2,"Invalid provider URL");return;}while(!base.empty()&&base.back()=='/')base.pop_back();
    auto run=states[s].run;std::string token=p->GetString("token"),auth=p->GetString("auth"),kind=p->GetString("kind");AiRunWorker([=]{FetchJson(run,cb,base+"/models",token,auth,kind);});
    return;
  }
  if(cmd=="aiCatalogFetch"){auto run=states[s].run;AiRunWorker([=]{FetchJson(run,cb,"https://models.dev/api.json","","none","");});return;}
  if(cmd=="aiConfigSave"){
    auto incoming=d->GetDictionary("config");auto next=incoming?incoming->Copy(false):nullptr;auto ps=next?next->GetList("providers"):nullptr;
    if(!ps||ps->GetSize()>64){cb->Failure(-2,"Максимум 64 подключения");return;}
    if(next->GetInt("revision")!=Config()->GetInt("revision")){cb->Failure(-9,"Настройки изменены в другом окне. Обновите страницу.");return;}
    auto old=Config()->GetList("providers");std::set<std::string> ids;
    for(size_t i=0;i<ps->GetSize();++i){
      auto p=ps->GetDictionary(i);if(!p){cb->Failure(-2,"Некорректное подключение");return;}
      std::string id=p->GetString("id"),base=p->GetString("baseURL"),kind=p->GetString("kind"),auth=p->GetString("auth"),path=p->GetString("endpointPath");auto models=p->GetList("models");
      bool badPath=!path.empty()&&(path[0]!='/'||path.size()>240||path.find_first_of("?#\\\r\n")!=std::string::npos||path.find("..")!=std::string::npos||path.rfind("//",0)==0);
      if(id.empty()||id.size()>80||!ids.insert(id).second||!Endpoint(base)||(kind!="openai"&&kind!="anthropic"&&kind!="responses")||!models||models->GetSize()>4096||badPath||(!auth.empty()&&auth!="bearer"&&auth!="x-api-key"&&auth!="none")){cb->Failure(-2,"Проверьте Base URL, формат API и endpoint");return;}
      std::set<std::string> names;for(size_t j=0;j<models->GetSize();++j){std::string m=models->GetString(j);if(m.empty()||m.size()>160||!names.insert(m).second){cb->Failure(-2,"Модели должны иметь уникальные непустые ID");return;}}
      std::string token=p->GetString("token");if(token.find_first_of("\r\n")!=std::string::npos||token.size()>8192){cb->Failure(-2,"Недопустимый ключ");return;}
      if(!p->HasKey("token"))for(size_t j=0;j<old->GetSize();++j){auto prev=old->GetDictionary(j);if(!prev)continue;std::string oldId=prev->HasKey("id")?prev->GetString("id").ToString():"legacy-"+std::to_string(j);if(oldId==id&&prev->GetString("baseURL")==base&&prev->GetString("kind")==kind)p->SetString("token",prev->GetString("token"));}
      p->Remove("hasToken");
    }
    auto fallback=next->GetDictionary("fallback");if(fallback){bool found=false;for(size_t i=0;i<ps->GetSize();++i){auto p=ps->GetDictionary(i);if(p->GetString("id")!=fallback->GetString("providerId")||(p->HasKey("enabled")&&!p->GetBool("enabled")))continue;auto models=p->GetList("models");for(size_t j=0;j<models->GetSize();++j)if(models->GetString(j)==fallback->GetString("model"))found=true;}if(!found){cb->Failure(-2,"Запасная модель отсутствует или отключена. Выберите другую либо выключите fallback.");return;}}
    if(J(next).size()>900000){cb->Failure(-2,"Конфигурация слишком велика (лимит 900 КБ)");return;}
    next->SetInt("revision",Config()->GetInt("revision")+1);
    if(!SaveConfig(next)){cb->Failure(-1,"Не удалось сохранить настройки DPAPI");return;}config=next->Copy(false);cb->Success("{}");CefPostTask(TID_UI,base::BindOnce(&RootedShell::NotifyAIConfig));return;
  }
  if(cmd=="aiTool"){Tool(s,d,cb);return;}
  if(cmd=="aiNetTaskEnd"){
    // Task-lifetime network watches/recorders end with their task (files stay).
    const std::string id=d->GetString("chatId");if(RootedMemoryID(id))RootedNetTaskEnded(id,d->GetString("taskId"));
    cb->Success("{}");return;
  }
  if(cmd=="aiRequest"){
    if(d->GetString("apiRevision")!=kRootedApiRevision){cb->Failure(-9,"API_REVISION_MISMATCH: regenerate UI and help for this browser build before sending");return;}
    if(d->HasKey("configRevision")&&d->GetInt("configRevision")!=Config()->GetInt("revision")){cb->Failure(-9,"Настройки провайдера изменены. Текущий ответ сохранён; отправьте продолжение с новыми настройками.");return;}
    auto ps=Config()->GetList("providers");int index=d->GetInt("provider");if(d->HasKey("providerId")){index=-1;for(size_t i=0;i<ps->GetSize();++i)if(ps->GetDictionary(i)->GetString("id")==d->GetString("providerId"))index=static_cast<int>(i);}auto body=d->GetDictionary("body");
    if(index<0||static_cast<size_t>(index)>=ps->GetSize()||!body){cb->Failure(-2,"Choose a configured provider");return;}
    auto p=ps->GetDictionary(index);if(p->HasKey("enabled")&&!p->GetBool("enabled")){cb->Failure(-3,"Подключение отключено");return;}std::string endpoint=p->GetString("baseURL");if(!Endpoint(endpoint)){cb->Failure(-3,"Invalid endpoint");return;}while(!endpoint.empty()&&endpoint.back()=='/')endpoint.pop_back();
    std::string kind=p->GetString("kind"),tail=p->GetString("endpointPath");endpoint+=tail.empty()?(kind=="anthropic"?"/messages":kind=="responses"?"/responses":"/chat/completions"):tail;
    std::string bytes=J(body);if(bytes.size()>8*1024*1024){cb->Failure(-2,"Context too large");return;}
    auto& pending=states[s].requests;std::string id=d->GetString("requestId");
    if(id.empty()||id.size()>128||pending.count(id)||pending.size()>=6){cb->Failure(-2,"Invalid, duplicate or excess concurrent AI request (max 6)");return;}
    auto run=std::make_shared<Run>();pending[id]=run;
    std::string token=p->GetString("token"),auth=p->GetString("auth");AiRunWorker([=]{Stream(s,run,id,endpoint,token,kind,bytes,auth);});cb->Success("{}");return;
  }
  cb->Failure(-2,"Unknown assistant command");
}

void AiDispatch(RootedShell* s,CefRefPtr<CefDictionaryValue> d,CefRefPtr<AiCallback> cb){try{AiDispatchImpl(s,d,cb);}catch(const std::exception&){cb->Failure(-1,"Ошибка операции ИИ. Браузер продолжает работать; настройки не сброшены.");}}

void AiDispatchAutomation(RootedShell* shell,
                          CefRefPtr<CefDictionaryValue> request,
                          CefRefPtr<AiCallback> callback){
  CEF_REQUIRE_UI_THREAD();
  // A valid Automation token (or the private module transport plus manifest
  // permission) is its own authority. Do not inherit the current panel's
  // read/confirm selector, and restore that user preference synchronously.
  auto& state=states[shell];const std::string previous=state.mode;state.mode="full";
  try{AiDispatchImpl(shell,request,callback);}
  catch(const std::exception&){callback->Failure(-1,"Automation AI operation failed");}
  state.mode=previous;
}

// Module API ai.model.list: the real catalog, built from the providers the
// user configured. Secrets never leave Config(); only ids and kinds do.
std::string RootedAiModelsJson(){
  auto out=CefDictionaryValue::Create();auto list=CefListValue::Create();size_t n=0;
  auto providers=Config()->GetList("providers");
  for(size_t i=0;providers&&i<providers->GetSize();++i){
    auto p=providers->GetDictionary(i);if(!p)continue;
    const std::string pid=p->GetString("id");const std::string kind=p->GetString("kind");
    auto models=p->GetList("models");
    for(size_t j=0;models&&j<models->GetSize();++j){
      auto d=CefDictionaryValue::Create();
      d->SetString("id",models->GetString(j));d->SetString("provider",pid);d->SetString("kind",kind);
      list->SetDictionary(n++,d);
    }
  }
  out->SetList("models",list);out->SetInt("count",(int)n);
  out->SetString("selected",RootedStorage::Setting("ai.model"));
  auto v=CefValue::Create();v->SetDictionary(out);return CefWriteJSON(v,JSON_WRITER_DEFAULT);
}
