// Executes production SafeTarget/AddressChanged; CEF, parser, HWND/TLS are mocks.
#include "password_url_policy.h"
#include "password_save_flow.h"
#include "password_security.h"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
using HWND=bool;
template<class T> using CefRefPtr=std::shared_ptr<T>;
#define CEF_REQUIRE_UI_THREAD() ((void)0)
struct SSL {bool secure=true;uint32_t status=0,content=0;bool IsSecureConnection(){return secure;}uint32_t GetCertStatus(){return status;}uint32_t GetContentStatus(){return content;}};
struct Entry {std::string url="https://site.test/login";CefRefPtr<SSL> ssl=std::make_shared<SSL>();std::string GetURL(){return url;}CefRefPtr<SSL> GetSSLStatus(){return ssl;}};
struct Host {CefRefPtr<Entry> entry=std::make_shared<Entry>();CefRefPtr<Entry> GetVisibleNavigationEntry(){return entry;}};
struct CefBrowser;
struct CefFrame {int id=1;bool valid=true,main=true;std::string url="https://site.test/login";std::weak_ptr<CefBrowser> browser;bool IsValid(){return valid;}bool IsMain(){return main;}int GetIdentifier(){return id;}CefRefPtr<CefBrowser> GetBrowser(){return browser.lock();}std::string GetURL(){return url;}};
struct CefBrowser {int id=1;bool valid=true,owned=true,loading=false;CefRefPtr<CefFrame> frame=std::make_shared<CefFrame>();std::map<int,CefRefPtr<CefFrame>> children;CefRefPtr<Host> host=std::make_shared<Host>();int GetIdentifier(){return id;}bool IsValid(){return valid;}bool IsLoading(){return loading;}CefRefPtr<CefFrame> GetMainFrame(){return frame;}CefRefPtr<Host> GetHost(){return host;}CefRefPtr<CefFrame> GetFrameByIdentifier(int key){if(frame&&frame->id==key)return frame;auto it=children.find(key);return it==children.end()?nullptr:it->second;}};
std::string reason;
bool PasswordReject(const char* value){reason=value;return false;}
bool Foreground(HWND owner){return owner;}
bool SameBrowser(CefRefPtr<CefBrowser> a,CefRefPtr<CefBrowser> b){return a&&b&&a->valid&&b->valid&&a==b;}
bool OwnedBrowser(HWND owner,CefRefPtr<CefBrowser> b){return owner&&b&&b->owned&&b->host;}
namespace RootedStorage {
// Real CEF IDN/IPv6 canonicalization is NOT emulated by this fixture parser.
std::string PasswordOrigin(const std::string& url){if(url.rfind("https://",0)!=0&&url.rfind("http://",0)!=0)return {};return url.substr(0,url.find_first_of("/?#",url.find("://")+3));}
}
std::string PasswordURL(const std::string& value){auto origin=RootedStorage::PasswordOrigin(value);if(origin.empty())return {};auto suffix=value.substr(origin.size());if(suffix.empty()||suffix[0]=='?'||suffix[0]=='#')suffix="/"+suffix;return origin+rooted::PasswordEscapeCase(suffix);}
bool PasswordURLsEqual(const std::string& a,const std::string& b){auto key=PasswordURL(a);return !key.empty()&&key==PasswordURL(b);}
// @@SAFE_TARGET@@
struct SaveDocument:rooted::PasswordSaveFlow {CefRefPtr<CefFrame> frame;std::string origin="https://site.test",url="https://site.test/login";int suggested_field=5;bool offer_visible=true;};
struct Fill {CefRefPtr<CefBrowser> browser;std::string url;CefRefPtr<CefFrame> target_frame;};
std::map<int,std::shared_ptr<SaveDocument>> documents;
std::map<std::string,Fill> pending;
std::map<int,int> explicit_offers;
auto& Pending(){return pending;}auto& ExplicitOffers(){return explicit_offers;}
int popup_closed=0,cancelled=0;
void CloseDocumentPopup(int){++popup_closed;}
void CancelFills(int id){for(auto it=pending.begin();it!=pending.end();)if(it->second.browser->id==id)it=pending.erase(it);else ++it;}
bool SameFrameSlot(CefRefPtr<CefFrame> a,CefRefPtr<CefFrame> b){return a&&b&&((a->main&&b->main)||a->id==b->id);}
std::shared_ptr<SaveDocument> FrameDocument(CefRefPtr<CefBrowser>,CefRefPtr<CefFrame> f){auto it=documents.find(f->id);return it==documents.end()?nullptr:it->second;}
void CancelFrameDocuments(CefRefPtr<CefBrowser> b,CefRefPtr<CefFrame> f){++cancelled;if(f->main)documents.clear();else documents.erase(f->id);CancelFills(b->id);}
// @@ADDRESS_CHANGED@@
void check(bool value){if(!value)throw std::runtime_error("assertion failed: "+reason);}
int main(){
 int passed=0,failed=0;CefRefPtr<CefBrowser> b;std::shared_ptr<SaveDocument> doc;
 auto test=[&](const char* name,std::function<void()> f){try{reason.clear();b=std::make_shared<CefBrowser>();b->frame->browser=b;doc=std::make_shared<SaveDocument>();doc->frame=b->frame;documents={{1,doc}};pending.clear();explicit_offers={{1,1}};popup_closed=cancelled=0;f();++passed;std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& e){++failed;std::cout<<"FAIL "<<name<<": "<<e.what()<<'\n';}};
 auto safe=[&](std::string url="https://site.test/login",bool loading=false){return SafeTarget(true,b,b,"https://site.test",url,loading);};
 auto change=[&](const std::string& url){RootedPasswordManagerAddressChanged(b,b->frame,url);};
 auto child=[&]{auto f=std::make_shared<CefFrame>();f->main=false;f->id=2;f->browser=b;f->url="https://sso.test/login";b->children[2]=f;return f;};
 test("matching active TLS document",[&]{check(safe());});
 test("SPA path may differ from navigation entry",[&]{b->frame->url="https://site.test/dashboard";check(safe(b->frame->url));});
 test("entry on another origin fails closed",[&]{b->host->entry->url="https://other.test/login";check(!safe());check(reason=="target-navigation-origin-mismatch");});
 test("entry on HTTP fails closed for HTTPS document",[&]{b->host->entry->url="http://site.test/login";check(!safe());});
 test("HTTP own origin is supported without fake TLS",[&]{b->frame->url=b->host->entry->url="http://site.test/login";b->host->entry->ssl=nullptr;check(SafeTarget(true,b,b,"http://site.test",b->frame->url));check(!safe());});
 test("certificate exception still rejects",[&]{b->host->entry->ssl->status=1;check(!safe());});
 test("insecure SSL rejects",[&]{b->host->entry->ssl->secure=false;check(!safe());});
 test("missing navigation entry rejects",[&]{b->host->entry=nullptr;check(!safe());});
 test("stale frame path rejects even on same origin",[&]{check(!safe("https://site.test/other"));});
 test("changed query rejects",[&]{check(!safe("https://site.test/login?next=other"));});
 test("changed fragment invalidates selection",[&]{check(!safe("https://site.test/login#other"));});
 test("root trailing slash equivalence",[&]{b->frame->url="https://site.test/";check(safe("https://site.test"));});
 test("percent hex case equivalence",[&]{b->frame->url="https://site.test/%2f";check(safe("https://site.test/%2F"));});
 test("encoded separator is never decoded",[&]{b->frame->url="https://site.test/%2F";check(!safe("https://site.test//"));});
 test("non-root trailing slash stays distinct",[&]{check(!safe("https://site.test/login/"));});
 test("different active browser rejects",[&]{check(!SafeTarget(true,b,std::make_shared<CefBrowser>(),"https://site.test",b->frame->url));});
 test("hidden owner rejects",[&]{check(!SafeTarget(false,b,b,"https://site.test",b->frame->url));});
 test("loading requires explicit allowance",[&]{b->loading=true;check(!safe());check(safe(b->frame->url,true));});
 test("SPA retains listener and cancels stale selections",[&]{pending["a"]={b,doc->url,b->frame};change("https://site.test/dashboard");check(documents.at(1)==doc);check(doc->url=="https://site.test/dashboard");check(doc->suggested_field==0&&!doc->offer_visible);check(pending.empty()&&explicit_offers.empty());check(popup_closed==1&&cancelled==0);});
 test("SPA candidate survives but consent must be reopened",[&]{check(doc->Capture(100,60100,doc->url));change("https://site.test/home");check(doc->candidate&&doc->live&&documents.at(1)==doc&&!doc->offer_visible);});
 test("cross-origin notification cancels",[&]{change("https://other.test/home");check(documents.empty()&&cancelled==1);});
 test("real handoff accepts only expected destination",[&]{check(doc->Navigate(100,"https://site.test/home","POST",false));change("https://site.test/home");check(documents.at(1)==doc);change("https://site.test/other");check(documents.empty());});
 test("canonical notification retains selection",[&]{doc->url="https://site.test";pending["a"]={b,doc->url,b->frame};change("https://site.test/");check(!pending.empty()&&doc->suggested_field==5&&cancelled==0);});
 test("pending fill invalidates without registration",[&]{documents.clear();pending["a"]={b,"https://site.test/login",b->frame};change("https://site.test/home");check(pending.empty());});
 test("cross-origin iframe uses its own exact URL",[&]{auto f=child();check(SafeTarget(true,b,b,"https://sso.test",f->url,true,f));check(!SafeTarget(true,b,b,"https://site.test",f->url,true,f));});
 test("detached iframe never falls back to main",[&]{auto f=child();b->children.clear();check(!SafeTarget(true,b,b,"https://sso.test",f->url,true,f));});
 test("iframe from another browser rejects",[&]{auto f=child();auto other=std::make_shared<CefBrowser>();f->browser=other;check(!SafeTarget(true,b,b,"https://sso.test",f->url,true,f));});
 test("active insecure content rejects TLS assurance",[&]{b->host->entry->ssl->content=2;check(!safe());b->host->entry->ssl->content=8;check(!safe());});
 test("iframe navigation cancels its pending fill without changing parent",[&]{auto f=child();pending["a"]={b,f->url,f};RootedPasswordManagerAddressChanged(b,f,"https://sso.test/home");check(pending.empty()&&documents.at(1)==doc&&doc->url=="https://site.test/login");});
 test("URL query and fragment delimiters retained",[&]{using rooted::PasswordURLKey;check(PasswordURLKey("https://site.test","","",false,"",false)=="https://site.test/");check(PasswordURLKey("https://site.test","/","",true,"",false)=="https://site.test/?");check(PasswordURLKey("https://site.test","/","",false,"",true)=="https://site.test/#");check(PasswordURLKey("https://site.test","/%2f","x=%2a",true,"%aB",true)=="https://site.test/%2F?x=%2A#%AB");});
 std::cout<<passed<<"/"<<passed+failed<<" production target/navigation scenarios passed (platform mocked)\n";return failed?1:0;
}
