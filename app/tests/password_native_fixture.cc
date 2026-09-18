// Compiles the production registry and modeless popup consent functions.
// CEF, Win32, TLS and storage are mocked; this is NOT a Windows integration test.
#include "password_save_flow.h"
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <utility>
#include <cstring>
#include <algorithm>
#include <vector>
using HWND = void*;
using ULONGLONG = std::uint64_t;
template<class T> using CefRefPtr = std::shared_ptr<T>;
struct Url { std::string value; std::string ToString() const { return value; } operator std::string() const { return value; } };
struct Arguments { void SetString(int,const std::string&){} };
struct CefProcessMessage {
  static CefRefPtr<CefProcessMessage> Create(const char*){return std::make_shared<CefProcessMessage>();}
  CefRefPtr<Arguments> GetArgumentList(){return std::make_shared<Arguments>();}
};
constexpr size_t kSaveUsernameLimit=4096;
constexpr auto kSaveReset="reset"; constexpr int PID_RENDERER=1;
struct CefFrame {
  int id=1; bool valid=true,main=true; std::string url; CefRefPtr<CefFrame> parent;
  bool IsMain(){return main;} CefRefPtr<CefFrame> GetParent(){return parent;}
  bool IsValid(){return valid;} int GetIdentifier(){return id;} Url GetURL(){return {url};}
  void SendProcessMessage(int,CefRefPtr<CefProcessMessage>){}
};
struct Host { HWND GetWindowHandle(){return reinterpret_cast<HWND>(1);} };
struct CefBrowser {
  int id=1; bool valid=true,secure=true; CefRefPtr<CefFrame> frame;
  std::map<int,CefRefPtr<CefFrame>> children;
  CefRefPtr<CefFrame> GetFrameByIdentifier(int value){if(frame&&frame->id==value)return frame;auto it=children.find(value);return it==children.end()?nullptr:it->second;}
  bool IsValid(){return valid;} int GetIdentifier(){return id;}
  CefRefPtr<CefFrame> GetMainFrame(){return frame;} CefRefPtr<Host> GetHost(){return std::make_shared<Host>();}
};
struct RECT {int left=0,top=0,right=1200,bottom=800;};
void GetWindowRect(HWND,RECT*){} int GetDpiForWindow(HWND){return 96;} int MulDiv(int a,int b,int c){return a*b/c;}
ULONGLONG tick=100;
ULONGLONG GetTickCount64(){return tick;}
void SecureZeroMemory(void* p,size_t n){std::memset(p,0,n);}
struct Secret { std::string value; };
#define CEF_REQUIRE_UI_THREAD() ((void)0)
constexpr int MB_OK=0,MB_ICONWARNING=0;
int MessageBoxW(HWND,const wchar_t*,const wchar_t*,int){return 0;}
bool Foreground(HWND owner){return owner!=nullptr;}
std::function<void(bool,const std::string&)> popup;
int dialogs=0;
void RootedPasswordClosePopup(int,bool=false){popup=nullptr;}
void RootedPasswordSavePopup(int,HWND,const RECT&,const std::string&,const std::string&,std::function<void(bool,const std::string&)> callback){++dialogs;popup=std::move(callback);}
namespace RootedStorage {
struct PasswordMetadata {std::string origin,url,username;};
int saves=0; std::string saved_password,saved_username;
bool SavePassword(const std::string& id,const std::string& revision,const std::string&,const std::string& username,const std::string* password,std::string*,std::string*){
  if(!id.empty()||!revision.empty())throw std::runtime_error("must not overwrite an existing login");
  ++saves;saved_password=*password;saved_username=username;return true;
}
}
// Canonical URL implementation has separate production-policy tests.
bool PasswordURLsEqual(const std::string& a,const std::string& b){return a==b;}
bool SameBrowser(CefRefPtr<CefBrowser> a,CefRefPtr<CefBrowser> b){return a&&b&&a->valid&&b->valid&&a==b;}
void PasswordNote(const char*){}
// @@REGISTRY@@
std::vector<std::pair<std::string,std::string>> accounts;
bool identical=false,readable=true;
bool SafeTarget(HWND owner,CefRefPtr<CefBrowser> browser,CefRefPtr<CefBrowser> active,const std::string&,const std::string& url,bool=true,CefRefPtr<CefFrame> frame=nullptr){
  if(!frame&&browser)frame=browser->frame;
  return owner&&browser&&browser==active&&browser->valid&&browser->secure&&frame&&frame->valid&&browser->GetFrameByIdentifier(frame->id)==frame&&frame->url==url;
}
bool SaveAccounts(const SaveDocument&,std::vector<std::pair<std::string,std::string>>* out,bool* equal){*out=accounts;*equal=identical;return readable;}
// @@CONSENT@@
void check(bool value){if(!value)throw std::runtime_error("assertion failed");}
CefRefPtr<CefBrowser> browser,active;
std::shared_ptr<SaveDocument> original,destination;
CefRefPtr<CefBrowser> Current(){return active;}
void answer(bool yes=true,const std::string& name="alice"){
  check(static_cast<bool>(popup));auto callback=std::move(popup);popup=nullptr;callback(yes,name);
}
void setup(){
  SaveDocuments().clear();NextSaveDocuments().clear();PopupDocuments().clear();popup=nullptr;tick=100;RootedStorage::saves=0;RootedStorage::saved_password.clear();RootedStorage::saved_username.clear();accounts.clear();identical=false;readable=true;dialogs=0;
  browser=std::make_shared<CefBrowser>();browser->frame=std::make_shared<CefFrame>();browser->frame->url="https://test/home";active=browser;
  original=std::make_shared<SaveDocument>();original->owner=reinterpret_cast<HWND>(1);original->browser=browser;original->frame=std::make_shared<CefFrame>();original->frame->url="https://test/login";
  original->document="old";original->url="https://test/login";original->origin="https://test";
  check(original->Capture(100,60100,"https://test/session"));check(original->Navigate(101,"https://test/session","POST",false));check(original->Navigate(102,"https://test/home","GET",true));check(original->Load(103,"https://test/home",200));original->Stopped();
  original->username.value="alice";original->password.value="TEST_ONLY_secret";SaveDocuments()["old"]=original;
  destination=std::make_shared<SaveDocument>();destination->owner=reinterpret_cast<HWND>(1);destination->browser=browser;destination->frame=browser->frame;destination->document="new";destination->url=browser->frame->url;destination->origin="https://test";NextSaveDocuments()["old"]=destination;
}
void promoted(){check(!original->live);check(original->password.value.empty());check(SaveDocuments().at("new")==destination);check(NextSaveDocuments().empty());check(destination->phase==rooted::PasswordSaveFlow::Registered);check(destination->password.value.empty());}
int main(){
  int passed=0,failed=0;
  auto test=[&](const char* name,const std::function<void()>& run){try{setup();run();++passed;std::cout<<"PASS "<<name<<'\n';}catch(const std::exception& e){++failed;std::cout<<"FAIL "<<name<<": "<<e.what()<<'\n';}};
  test("modeless offer waits for explicit consent and saves once",[]{OfferDestination(browser,Current);check(RootedStorage::saves==0);check(dialogs==1);OfferDestination(browser,Current);check(dialogs==1);answer();check(RootedStorage::saves==1);check(RootedStorage::saved_password=="TEST_ONLY_secret");promoted();OfferDestination(browser,Current);check(dialogs==1);});
  test("optional username may be edited or omitted",[]{OfferDestination(browser,Current);answer(true,"");check(RootedStorage::saves==1);check(RootedStorage::saved_username.empty());promoted();});
  test("decline wipes candidate and restores registration",[]{OfferDestination(browser,Current);answer(false);check(RootedStorage::saves==0);promoted();});
  test("expiry while offer is open never persists",[]{OfferDestination(browser,Current);tick=60100;answer();check(RootedStorage::saves==0);promoted();});
  test("tab switch is resolved again at consent",[]{OfferDestination(browser,Current);active=std::make_shared<CefBrowser>();answer();check(RootedStorage::saves==0);promoted();});
  test("owner closed while offer open",[]{OfferDestination(browser,Current);active=nullptr;answer();check(RootedStorage::saves==0);promoted();});
  test("same-origin URL change invalidates this particular offer",[]{OfferDestination(browser,Current);browser->frame->url="https://test/other";answer();check(RootedStorage::saves==0);check(SaveDocuments().empty());check(original->password.value.empty());});
  test("changed TLS is rechecked before writing",[]{OfferDestination(browser,Current);browser->secure=false;answer();check(RootedStorage::saves==0);promoted();});
  test("existing different password is never overwritten",[]{accounts={{"id","r1"}};OfferDestination(browser,Current);accounts={{"id","r2"}};answer();check(RootedStorage::saves==1);promoted();});
  test("identical login suppresses offer",[]{identical=true;OfferDestination(browser,Current);check(dialogs==0);check(RootedStorage::saves==0);promoted();});
  test("deduplication is repeated at consent",[]{OfferDestination(browser,Current);identical=true;answer();check(RootedStorage::saves==0);promoted();});
  test("unreadable vault fails closed",[]{readable=false;OfferDestination(browser,Current);check(dialogs==0);check(RootedStorage::saves==0);promoted();});
  test("vault becoming unavailable discards pending secret",[]{OfferDestination(browser,Current);readable=false;answer();check(RootedStorage::saves==0);promoted();});
  test("timeout closes popup and cannot remove promoted registration",[]{OfferDestination(browser,Current);tick=60100;SaveTimeout(1,"old");check(!popup);promoted();SaveTimeout(1,"old");check(SaveDocuments().at("new")==destination);});
  test("early release timer cannot kill a ready handoff",[]{tick=2200;SaveTimeout(1,"old");check(SaveDocuments().at("old")==original);check(!original->password.value.empty());});
  test("released destination is not resurrected",[]{NextSaveDocuments().clear();OfferDestination(browser,Current);answer(false);check(SaveDocuments().empty());});
  test("different destination frame identity remains usable",[]{destination->frame->id=9;OfferDestination(browser,Current);answer(false);promoted();check(destination->Capture(200,60200,"https://test/session"));});
  test("detached destination registration is not promoted",[]{destination->frame=std::make_shared<CefFrame>();destination->frame->id=9;DropSave(1,"old");check(SaveDocuments().empty());});
  test("sibling registration cannot replace source frame",[]{auto sibling=std::make_shared<SaveDocument>();sibling->browser=browser;sibling->frame=std::make_shared<CefFrame>();sibling->frame->main=false;sibling->frame->id=5;sibling->frame->parent=browser->frame;sibling->document="sibling";SaveDocuments()["sibling"]=sibling;check(FrameDocument(browser,sibling->frame)==sibling);check(FrameDocument(browser,browser->frame)==original);DropSave(1,"old");check(SaveDocuments().at("sibling")==sibling);check(SaveDocuments().at("new")==destination);});
  test("iframe cancellation leaves parent and sibling alive",[]{auto a=std::make_shared<SaveDocument>(),b=std::make_shared<SaveDocument>();for(auto state:{a,b}){state->browser=browser;state->frame=std::make_shared<CefFrame>();state->frame->main=false;state->frame->parent=browser->frame;}a->document="a";a->frame->id=2;b->document="b";b->frame->id=3;SaveDocuments()["a"]=a;SaveDocuments()["b"]=b;CancelFrameDocuments(browser,a->frame);check(!a->live&&b->live&&original->live);check(SaveDocuments().size()==2);});
  test("top navigation cancels all descendant frame documents",[]{auto child=std::make_shared<SaveDocument>();child->browser=browser;child->frame=std::make_shared<CefFrame>();child->frame->main=false;child->frame->id=7;child->frame->parent=browser->frame;child->document="child";SaveDocuments()["child"]=child;CancelFrameDocuments(browser,browser->frame);check(SaveDocuments().empty()&&!child->live&&!original->live);});
  test("dropping a sibling does not close another document popup",[]{OfferDestination(browser,Current);auto child=std::make_shared<SaveDocument>();child->browser=browser;child->frame=std::make_shared<CefFrame>();child->frame->main=false;child->frame->id=7;child->document="child";SaveDocuments()["child"]=child;DropSave(1,"child");check(static_cast<bool>(popup));answer();check(RootedStorage::saves==1);});
  test("orphaned idle iframe cannot exhaust registration capacity",[]{auto child=std::make_shared<SaveDocument>();child->browser=browser;child->frame=std::make_shared<CefFrame>();child->frame->main=false;child->frame->id=40;child->document="orphan";SaveDocuments()["orphan"]=child;PruneSaveDocuments();check(SaveDocuments().count("orphan")==0&&!child->live);check(SaveDocuments().at("old")==original&&original->candidate);});
  test("pruning preserves a bounded handoff with a released source",[]{original->frame->valid=false;PruneSaveDocuments();check(SaveDocuments().at("old")==original);tick=60100;PruneSaveDocuments();promoted();});
  std::cout<<"RESULT "<<passed<<" passed, "<<failed<<" failed\n";return failed?1:0;
}
