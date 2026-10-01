#include "devtools.h"
#include "automation.h"
#include "shell.h"
#include "omnibox.h"
#include "desktop_services.h"
#include "ai.h"
#include "mcp.h"
#include "design.h"
#include "storage.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>
#include "include/cef_parser.h"
#include "include/cef_image.h"
#include <dwmapi.h>

// Round 8 (owner): the downloads/shields popups and the confirm card are owned
// top-level windows. Only a top-level HWND can be rounded by DWM with
// anti-aliasing (Windows 11); a child HWND could only get a hard SetWindowRgn,
// which is forbidden (BUGS-r8955 §1 «пиксельная дуга»). The page fills the
// window edge to edge, so there is no square backdrop behind a CSS card.
// The owner keeps them above the browser window and hides them with it on
// minimize; Layout() (WM_MOVE/WM_SIZE) moves them in screen coordinates.
void RootedPopupWindowInfo(CefWindowInfo& wi,HWND owner,const CefRect& client,bool visible){
  POINT p{client.x,client.y};::ClientToScreen(owner,&p);
  wi.SetAsPopup(owner,"");
  wi.style=WS_POPUP|WS_CLIPCHILDREN|WS_CLIPSIBLINGS|(visible?WS_VISIBLE:0);
  wi.ex_style=WS_EX_TOOLWINDOW;
  wi.bounds.x=p.x;wi.bounds.y=p.y;wi.bounds.width=client.width;wi.bounds.height=client.height;
  wi.runtime_style=CEF_RUNTIME_STYLE_ALLOY;
}
void RootedPopupRound(HWND hwnd){
  if(!hwnd)return;
  const DWORD round=2;  // DWMWA_WINDOW_CORNER_PREFERENCE = DWMWCP_ROUND (ignored before Win11)
  ::DwmSetWindowAttribute(hwnd,33,&round,sizeof(round));
}
void RootedPopupPlace(HWND owner,HWND hwnd,const CefRect& client){
  if(!owner||!hwnd)return;
  POINT p{client.x,client.y};::ClientToScreen(owner,&p);
  ::SetWindowPos(hwnd,HWND_TOP,p.x,p.y,client.width,client.height,SWP_NOACTIVATE);
}

namespace {
// BUGS-r8955 §5: закрытие тулбар-попапа строго в порядке «анимация → скрытие
// окна → перерисовка того, что было под ним». Раньше окно просто прятали, и
// освободившийся прямоугольник до ~1 с оставался чёрным, пока CEF-вкладка под
// ним не присылала новый кадр. Теперь сразу после SW_HIDE родитель и все
// дочерние окна под попапом инвалидируются и перерисовываются синхронно, а
// DwmFlush дожидается композиции, чтобы следующий кадр уже был без попапа.
void RootedHideToolbarPopup(HWND hwnd){
  if(!hwnd||!::IsWindow(hwnd))return;
  ::RemovePropW(hwnd,L"RootedToolbarClosing");
  RECT r{};::GetWindowRect(hwnd,&r);HWND parent=::GetWindow(hwnd,GW_OWNER);if(!parent)parent=::GetParent(hwnd);
  const bool was_active=::GetActiveWindow()==hwnd;
  ::SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_HIDEWINDOW|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
  if(was_active&&parent)::SetActiveWindow(parent);  // round 8: owned popup → give activation back
  if(parent){::MapWindowPoints(HWND_DESKTOP,parent,reinterpret_cast<POINT*>(&r),2);
    ::RedrawWindow(parent,&r,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_UPDATENOW);}
  ::DwmFlush();
}
std::string Json(CefRefPtr<CefDictionaryValue> d) { auto v=CefValue::Create(); v->SetDictionary(d); return CefWriteJSON(v,JSON_WRITER_DEFAULT); }
class PanelClient : public CefClient, public CefLifeSpanHandler, public CefKeyboardHandler {
 public:
  using PanelKind = RootedShell::PanelKind;
  PanelClient(RootedShell* s,PanelKind kind):s_(s),kind_(kind){}
  CefRefPtr<CefKeyboardHandler> GetKeyboardHandler() override {return this;}
  bool OnPreKeyEvent(CefRefPtr<CefBrowser>,const CefKeyEvent& e,CefEventHandle,bool*) override {return s_->HandleGlobalKey(e);}
  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override {return this;}
  void OnAfterCreated(CefRefPtr<CefBrowser> b) override {s_->AttachPanel(b,kind_);}
  bool DoClose(CefRefPtr<CefBrowser> b) override {
    CefPostTask(TID_UI,base::BindOnce([](CefRefPtr<CefBrowser> browser){
      if(browser && browser->IsValid()){HWND child=browser->GetHost()->GetWindowHandle();
        if(child && ::IsWindow(child) && (::GetWindowLongPtrW(child,GWL_STYLE)&WS_CHILD))::DestroyWindow(child);}
    },b));return true;
  }
  void OnBeforeClose(CefRefPtr<CefBrowser> b) override {s_->ClosePanel(b,kind_);}
  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> b,CefRefPtr<CefFrame> f,CefProcessId p,CefRefPtr<CefProcessMessage> m) override {return s_->HandleUiMessage(b,f,p,m);}
 private:
  RootedShell* s_; PanelKind kind_;
  IMPLEMENT_REFCOUNTING(PanelClient);
};
class FavCallback : public CefDownloadImageCallback {
 public:
  FavCallback(RootedShell* s,int64_t id,std::string u):s_(s),id_(id),url_(std::move(u)){}
  void OnDownloadImageFinished(const CefString&,int,CefRefPtr<CefImage> image) override {
    auto b=s_->BrowserForAI(static_cast<int>(id_));
    if(!b || b->GetMainFrame()->GetURL().ToString()!=url_ || !image || image->IsEmpty()) return;
    int w=0,h=0; auto png=image->GetAsPNG(1.0f,true,w,h);
    if(!png || png->GetSize()>128*1024) return;
    std::string bytes(png->GetSize(),'\0'); png->GetData(bytes.data(),bytes.size(),0);
    s_->OnFavicon(id_,"data:image/png;base64,"+CefBase64Encode(bytes.data(),bytes.size()).ToString());
  }
 private:
  RootedShell* s_;int64_t id_;std::string url_;
  IMPLEMENT_REFCOUNTING(FavCallback);
};
}
bool RootedTrustedPage(const std::string& url) {
  CefURLParts p; if(!CefParseURL(url,p) || CefString(&p.scheme)!="rooted") return false;
  const std::string h=CefString(&p.host),path=CefString(&p.path);
  static const std::set<std::string> hosts={"history","bookmarks","settings","downloads","shields","design","automation","modules","import","hotkeys","passwords"};
  if(hosts.count(h)) return path.empty() || path=="/";
  if(h!="app") return false;
  static const std::set<std::string> pages={"/password-manager.html","/omnibox-popup.html","/index.html","/newtab.html","/data.html","/history.html","/bookmarks.html","/settings.html","/downloads.html","/menu.html","/session.html","/confirm.html","/ai.html","/downloads-popup.html","/shields-popup.html","/providers.html","/shields.html","/design.html","/automation.html","/modules.html","/import.html","/hotkeys.html","/automation-openapi.json"};
  return pages.count(path)>0;
}
void FetchRootedFavicon(RootedShell* s,int64_t id,CefRefPtr<CefBrowser> b,const std::string& u) {
  if(u.rfind("https://",0)!=0 && u.rfind("http://",0)!=0 && u.rfind("data:image/",0)!=0) return;
  b->GetHost()->DownloadImage(u,true,32,false,new FavCallback(s,id,b->GetMainFrame()->GetURL()));
}
namespace {
std::pair<std::string,int> AIMotionConfig() {
  auto value=CefParseJSON(RootedDesignJson(),JSON_PARSER_RFC);
  auto root=value&&value->GetType()==VTYPE_DICTIONARY?value->GetDictionary():nullptr;
  auto scopes=root?root->GetDictionary("scopes"):nullptr;
  auto ai=scopes?scopes->GetDictionary("ai"):nullptr;
  auto panel=ai?ai->GetDictionary("panelMotion"):nullptr;
  std::string mode=panel?panel->GetString("mode").ToString():"inherit";
  if(mode.empty()||mode=="inherit")mode=RootedStorage::Setting("motion");
  if(mode.empty())mode="macos";
  int duration=mode=="fade"?620:mode=="slide"?720:mode=="spring"?900:
      mode=="softScale"?820:mode=="drift"?900:mode=="elastic"?1050:980;
  if(panel&&panel->GetType("duration")==VTYPE_INT) duration=(std::max)(0,(std::min)(3000,panel->GetInt("duration")));
  bool enabled=true; std::string reduced="system";
  for(auto layer:{root?root->GetDictionary("motion"):nullptr,ai?ai->GetDictionary("motion"):nullptr}) {
    if(!layer)continue;
    if(layer->GetType("enabled")==VTYPE_BOOL)enabled=layer->GetBool("enabled");
    if(layer->GetType("reducedMotion")==VTYPE_STRING)reduced=layer->GetString("reducedMotion");
  }
  BOOL system_animation=TRUE;
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&system_animation,0);
  if(mode=="none"||!enabled||reduced=="reduce"||!system_animation)duration=0;
  return {mode,duration};
}
double AIEase(double t,const std::string& mode){t=(std::max)(0.0,(std::min)(1.0,t));if(mode=="macos"||mode=="spring"){const double end=1.0-std::exp(-9.0)*10.0;return(1.0-std::exp(-9.0*t)*(1.0+9.0*t))/end;}return t*t*(3.0-2.0*t);}
}
void RootedShell::FinishHideAI(RootedShell* s,int serial){if(!s->closing_&&!s->ai_visible_&&s->ai_motion_serial_==serial&&s->ai_browser_){::ShowWindow(s->ai_browser_->GetHost()->GetWindowHandle(),SW_HIDE);s->Layout();}}
void RootedShell::SendAIMotionState() {
  auto event=CefDictionaryValue::Create();event->SetString("type","panelMotion");
  event->SetString("owner","native");event->SetBool("show",ai_visible_);
  event->SetBool("active",ai_motion_active_);event->SetInt("serial",ai_motion_serial_);
  event->SetInt("duration",ai_motion_duration_);PushEventTo(ai_browser_,Json(event));
}
void RootedShell::BeginAIMotion(bool show) {
  const auto config=AIMotionConfig();++ai_motion_serial_;ai_motion_mode_=config.first;
  ai_motion_from_=ai_motion_progress_;ai_motion_to_=show?1.0:0.0;
  ai_motion_started_=GetTickCount64();
  const double distance=std::abs(ai_motion_to_-ai_motion_from_);
  ai_motion_duration_=config.second>0&&distance>0.0001?
      (std::max)(1,static_cast<int>(std::lround(config.second*distance))):0;
  ai_motion_active_=ai_motion_duration_>0;
  if(ai_motion_active_&&!SetTimer(main_window_,0x524D,16,nullptr))ai_motion_active_=false;
  if(!ai_motion_active_) {ai_motion_progress_=ai_motion_to_;KillTimer(main_window_,0x524D);}
  SendAIMotionState();Layout();
}
void RootedShell::TickAIMotion() {
  if(!ai_motion_active_)return;
  const double t=(GetTickCount64()-ai_motion_started_)/(double)(std::max)(1,ai_motion_duration_);
  const double eased=AIEase(t,ai_motion_mode_);
  ai_motion_progress_=ai_motion_from_+(ai_motion_to_-ai_motion_from_)*eased;
  if(t>=1.0) {
    ai_motion_progress_=ai_motion_to_;ai_motion_active_=false;
    KillTimer(main_window_,0x524D);SendAIMotionState();
  }
  Layout();
  // §21: present each motion step before the next tick so DWM never composes
  // a half-moved panel over unpainted backing.
  if(ai_browser_)::RedrawWindow(ai_browser_->GetHost()->GetWindowHandle(),nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_NOERASE|RDW_UPDATENOW);
  ::DwmFlush();
}
void RootedShell::SetAIVisible(bool visible) {
  if(ai_visible_==visible)return;
  ai_visible_=visible;
  if(ai_browser_) {if(visible)ReadAI();BeginAIMotion(visible);}
  RootedAutomationEmit("ai.state",AutomationAIStatus());
}
void RootedShell::ToggleAI() {
  if(closing_) return;
  if(ai_browser_){SetAIVisible(!ai_visible_);return;}
  ai_visible_=!ai_visible_;
  if(ai_creating_) return;
  ai_creating_=true;ai_visible_=true;ai_motion_progress_=0.0;
  const CefRect area=ContentRect();
  const int top=area.y,left=area.x,right=area.x+area.width;
  const int width=(std::min)((std::max)(1,right-left),::MulDiv(410,::GetDpiForWindow(main_window_),96));
  CefWindowInfo wi;wi.SetAsChild(main_window_,CefRect((std::max)(left,right-width),top,width,(std::max)(1,area.height)));wi.runtime_style=CEF_RUNTIME_STYLE_ALLOY;wi.style&=~WS_VISIBLE;
  CefBrowserSettings bs;bs.background_color=RootedThemeSurfaceArgb("ai");
  if(!CefBrowserHost::CreateBrowser(wi,new PanelClient(this,PanelKind::Ai),"rooted://app/ai.html",bs,nullptr,nullptr)) {ai_creating_=false;ai_visible_=false;}
  else NoteBrowserCreated();
}
CefRect RootedShell::DownloadsRect() const {
  RECT r;::GetClientRect(main_window_,&r);int dpi=::GetDpiForWindow(main_window_);auto design=RootedDesignCurrentGeometry();
  int w=(std::min)(static_cast<int>(r.right),::MulDiv(380,dpi,96));
  int top=design.tabs_position=="top"?::MulDiv(design.tab_height+design.toolbar_height,dpi,96):8;
  int h=(std::max)(1,(std::min)(static_cast<int>(r.bottom)-top,::MulDiv(430,dpi,96)));
  // Hotfix 5: chrome at the bottom — the card sits above the toolbar row.
  if(design.tabs_position=="bottom"){const int anchor=static_cast<int>(r.bottom)-::MulDiv(design.tab_height+design.toolbar_height,dpi,96);h=(std::max)(1,(std::min)(anchor-8,::MulDiv(430,dpi,96)));top=(std::max)(0,anchor-h);}
  int side=::MulDiv(design.chrome_width,dpi,96),x=static_cast<int>(r.right)-w-8;
  if(design.tabs_position=="left")x=side+8;else if(design.tabs_position=="right")x=r.right-side-w-8;
  return CefRect((std::max)(0,x),top,w,h);
}
void RootedShell::ToggleDownloads() {
  if(closing_)return;
  RootedOmniboxHide(this);
  if(downloads_visible_){HideDownloads();return;}
  HideShields();  // две панели тулбара не висят одновременно
  downloads_visible_=true;RootedRequestDevToolsLayout(this);
  if(downloads_browser_){ToolbarMotion(PanelKind::Downloads,true);Layout();PushEventTo(downloads_browser_,"{\"type\":\"download\"}");return;}
  if(downloads_creating_)return;downloads_creating_=true;
  CefWindowInfo wi;RootedPopupWindowInfo(wi,main_window_,DownloadsRect(),false);
  CefBrowserSettings bs;bs.background_color=RootedThemeSurfaceArgb("downloadsPopup");
  if(!CefBrowserHost::CreateBrowser(wi,new PanelClient(this,PanelKind::Downloads),"rooted://app/downloads-popup.html",bs,nullptr,nullptr)){downloads_visible_=false;RootedRequestDevToolsLayout(this);downloads_creating_=false;}
  else NoteBrowserCreated();
}
void RootedShell::HideDownloads(){if(!downloads_visible_)return;downloads_visible_=false;RootedRequestDevToolsLayout(this);ToolbarMotion(PanelKind::Downloads,false);}
// V6.7 — меню щитов: карточка под кнопкой щита в тулбаре.
// Ширина 360 CSS px, верх 64 = tabstrip 34 + toolbar 30.
CefRect RootedShell::ShieldsRect() const {
  RECT r;::GetClientRect(main_window_,&r);int dpi=::GetDpiForWindow(main_window_);auto design=RootedDesignCurrentGeometry();
  int w=(std::min)(static_cast<int>(r.right),::MulDiv(360,dpi,96));
  int top=design.tabs_position=="top"?::MulDiv(design.tab_height+design.toolbar_height,dpi,96):8;
  int h=(std::max)(1,(std::min)(static_cast<int>(r.bottom)-top,::MulDiv(470,dpi,96)));
  if(design.tabs_position=="bottom"){const int anchor=static_cast<int>(r.bottom)-::MulDiv(design.tab_height+design.toolbar_height,dpi,96);h=(std::max)(1,(std::min)(anchor-8,::MulDiv(470,dpi,96)));top=(std::max)(0,anchor-h);}
  int side=::MulDiv(design.chrome_width,dpi,96),x=static_cast<int>(r.right)-::MulDiv(72,dpi,96)-w;
  if(design.tabs_position=="left")x=side+8;else if(design.tabs_position=="right")x=r.right-side-w-8;
  return CefRect((std::max)(8,x),top,w,h);
}
void RootedShell::ToggleShields() {
  if(closing_)return;
  RootedOmniboxHide(this);
  if(shields_visible_){HideShields();return;}
  HideDownloads();
  shields_visible_=true;RootedRequestDevToolsLayout(this);
  if(shields_browser_){ToolbarMotion(PanelKind::Shields,true);Layout();PushEventTo(shields_browser_,"{\"type\":\"shieldsRefresh\"}");return;}
  if(shields_creating_)return;shields_creating_=true;
  CefWindowInfo wi;RootedPopupWindowInfo(wi,main_window_,ShieldsRect(),false);
  CefBrowserSettings bs;bs.background_color=RootedThemeSurfaceArgb("shieldsPopup");
  if(!CefBrowserHost::CreateBrowser(wi,new PanelClient(this,PanelKind::Shields),"rooted://app/shields-popup.html",bs,nullptr,nullptr)){shields_visible_=false;RootedRequestDevToolsLayout(this);shields_creating_=false;}
  else NoteBrowserCreated();
}
void RootedShell::HideShields(){if(!shields_visible_)return;shields_visible_=false;RootedRequestDevToolsLayout(this);ToolbarMotion(PanelKind::Shields,false);}
void RootedShell::ToolbarMotion(PanelKind kind,bool show){
  auto browser=kind==PanelKind::Downloads?downloads_browser_:shields_browser_;
  const bool ready=kind==PanelKind::Downloads?downloads_ready_:shields_ready_;
  if(!browser||!ready)return;
  HWND hwnd=browser->GetHost()->GetWindowHandle();
  const int serial=++toolbar_motion_serial_;
  ::SetPropW(hwnd,L"RootedToolbarMotion",reinterpret_cast<HANDLE>(static_cast<INT_PTR>(serial)));
  if(show){::RemovePropW(hwnd,L"RootedToolbarClosing");::ShowWindow(hwnd,SW_SHOWNOACTIVATE);}
  else ::SetPropW(hwnd,L"RootedToolbarClosing",reinterpret_cast<HANDLE>(1));
  auto event=CefDictionaryValue::Create();event->SetString("type","toolbarMotion");event->SetBool("show",show);event->SetInt("serial",serial);PushEventTo(browser,Json(event));
  // Renderer acknowledges the finished exit. The bounded fallback handles a crashed renderer.
  if(!show)CefPostDelayedTask(TID_UI,base::BindOnce([](CefRefPtr<CefBrowser> b,int token){
    if(!b||!b->IsValid())return;auto hwnd=b->GetHost()->GetWindowHandle();
    if(reinterpret_cast<INT_PTR>(::GetPropW(hwnd,L"RootedToolbarMotion"))==token)RootedHideToolbarPopup(hwnd);
  },browser,serial),3100);
}
void RootedShell::AttachPanel(CefRefPtr<CefBrowser> b,PanelKind kind){
  if(closing_){b->GetHost()->CloseBrowser(true);return;}
  bool visible=false;
  switch(kind){
    case PanelKind::Ai:ai_browser_=b;ai_creating_=false;ai_clip_width_=-1;ai_clip_height_=-1;visible=ai_visible_;break;
    case PanelKind::Downloads:downloads_browser_=b;downloads_creating_=false;downloads_ready_=false;break;
    case PanelKind::Shields:shields_browser_=b;shields_creating_=false;shields_ready_=false;break;
  }
  if(kind!=PanelKind::Ai)RootedPopupRound(b->GetHost()->GetWindowHandle());
  ::ShowWindow(b->GetHost()->GetWindowHandle(),visible?(kind==PanelKind::Ai?SW_SHOW:SW_SHOWNOACTIVATE):SW_HIDE);if(kind==PanelKind::Ai&&visible)BeginAIMotion(true);else Layout();
}
void RootedShell::ClosePanel(CefRefPtr<CefBrowser> b,PanelKind kind){
  if(ui_router_)ui_router_->OnBeforeClose(b);
  switch(kind){
    case PanelKind::Ai:AiCancel(this);ai_ready_=false;ai_browser_=nullptr;ai_visible_=false;break;
    case PanelKind::Downloads:downloads_browser_=nullptr;downloads_visible_=false;RootedRequestDevToolsLayout(this);break;
    case PanelKind::Shields:shields_browser_=nullptr;shields_visible_=false;RootedRequestDevToolsLayout(this);break;
  }
  NoteBrowserClosed();
}
std::string RootedShell::TabsForAI(){
  auto d=CefDictionaryValue::Create();auto l=CefListValue::Create();int i=0;
  for(auto [hwnd,owner]:g_shells) {
   if(owner->closing_)continue;
   for(auto& t:owner->tabs_){
    // Never leak local file paths, data URLs or internal browser data to the model.
    if(t.url.rfind("http://",0)!=0 && t.url.rfind("https://",0)!=0)continue;
    auto x=CefDictionaryValue::Create();x->SetInt("id",static_cast<int>(t.id));
    CefURLParts parts; CefParseURL(t.url,parts);
    x->SetString("url",CefString(&parts.scheme).ToString()+"://"+CefString(&parts.host).ToString()+CefString(&parts.path).ToString());
    x->SetString("title",t.title);x->SetBool("active",t.id==owner->active_id_);x->SetBool("currentWindow",owner==this);x->SetBool("ready",!!t.browser);l->SetDictionary(i++,x);
   }
  }
  d->SetInt("active",static_cast<int>(active_id_));d->SetList("tabs",l);return Json(d);
}
bool RootedShell::HandlePanelCommand(CefRefPtr<CefBrowser> b,CefRefPtr<CefFrame> f,CefRefPtr<CefDictionaryValue> d,CefRefPtr<AiCallback> cb){
  const std::string cmd=d->GetString("cmd");
  if(cmd=="sidebarState"){
    for(auto& tab:tabs_)if(tab.browser&&tab.browser->IsSame(b)){
      if(d->GetType("scroll")==VTYPE_INT)tab.sidebar_scroll=(std::max)(0,(std::min)(100000,d->GetInt("scroll")));
      auto state=CefDictionaryValue::Create();state->SetInt("scroll",tab.sidebar_scroll);cb->Success(Json(state));return true;
    }
    cb->Failure(-3,"Content tab only");return true;
  }
  if(cmd=="sessionInfo"){
    if(!session_browser_||!session_browser_->IsSame(b)){cb->Failure(-3,"Session banner only");return true;}
    auto info=CefDictionaryValue::Create();auto sites=CefListValue::Create();std::set<std::string> seen;
    for(const auto& url:pending_session_){
      CefURLParts parts;if(!CefParseURL(url,parts))continue;
      const std::string scheme=CefString(&parts.scheme),host=CefString(&parts.host);
      if((scheme!="http"&&scheme!="https")||host.empty()||!seen.insert(host).second)continue;
      auto site=CefDictionaryValue::Create();site->SetString("host",host);site->SetString("fav",RootedStorage::CachedFavicon(url));
      sites->SetDictionary(sites->GetSize(),site);if(sites->GetSize()==4)break;
    }
    info->SetList("sites",sites);cb->Success(Json(info));return true;
  }
  if(cmd=="toolbarMotionDone"){
    const bool downloads=downloads_browser_&&b->IsSame(downloads_browser_),shields=shields_browser_&&b->IsSame(shields_browser_);
    if(!downloads&&!shields){cb->Failure(-3,"Not a toolbar popup");return true;}
    HWND hwnd=b->GetHost()->GetWindowHandle();
    if(!(downloads?downloads_visible_:shields_visible_)&&reinterpret_cast<INT_PTR>(::GetPropW(hwnd,L"RootedToolbarMotion"))==d->GetInt("serial"))RootedHideToolbarPopup(hwnd);
    cb->Success("{}");return true;
  }
  if(cmd=="aiCompose"){
    pending_ai_prompt_=d->GetString("text");
    if(!ai_visible_)ToggleAI();
    if(ai_browser_){auto ev=CefDictionaryValue::Create();ev->SetString("type","aiPrompt");ev->SetString("data",pending_ai_prompt_);AiEvent(Json(ev));}
    cb->Success("{}");return true;
  }
  if(cmd=="aiReady"&&IsAI(b)){
    SendAIMotionState();
    ai_ready_=true;RootedTelegramControlSync(main_window_);  // приём команд из Telegram
    for(const auto& event:pending_ai_events_)AiEvent(event);pending_ai_events_.clear();
    auto ev=CefDictionaryValue::Create();ev->SetString("type","aiPrompt");ev->SetString("data",pending_ai_prompt_);AiEvent(Json(ev));pending_ai_prompt_.clear();cb->Success("{}");return true;
  }
  if(cmd=="aiToggle"){ToggleAI();cb->Success("{}");return true;}
  if(cmd=="downloadsToggle"){ToggleDownloads();cb->Success("{}");return true;}
  if(cmd=="downloadsClose"){HideDownloads();cb->Success("{}");return true;}
  if(cmd=="downloadControl"){if(DownloadControl(d->GetInt("id"),d->GetString("action")))cb->Success("{\"accepted\":true}");else cb->Failure(-2,"Загрузка уже завершена или действие недоступно.");return true;}
  // V6.7 — меню щитов. Панель ИИ не открывает и не закрывает UI юзера.
  if(cmd=="shieldsToggle"||cmd=="shieldsClose"||cmd=="shieldsChanged"){
    if(IsAI(b)){cb->Failure(-3,"Shields panel is user-only");return true;}
    if(cmd=="shieldsToggle")ToggleShields();
    else if(cmd=="shieldsClose")HideShields();
    else PushEventTo(ui_browser_,"{\"type\":\"shieldsChanged\"}");
    cb->Success("{}");return true;
  }
  if((cmd=="aiConfigGet"||cmd=="aiConfigSave"||cmd=="aiTokenReveal"||cmd=="aiModelsList"||cmd=="aiCatalogFetch")&&f->IsMain()&&f->GetURL()=="rooted://app/providers.html"){AiDispatch(this,d,cb);return true;}
  if(cmd=="aiTokenReveal"){cb->Failure(-3,"Saved keys can only be revealed in provider settings");return true;}
  // Origin is insufficient: only the actual native assistant child may use AI capabilities.
  if(!IsAI(b) || !f->IsMain() || f->GetURL()!="rooted://app/ai.html") {cb->Failure(-3,"Assistant capability denied");return true;}
  // §17: MCP servers for the chat (setup cards, tool lists and calls).
  if(cmd.rfind("mcp",0)==0)return RootedMcpQuery(cmd,d,cb,true,false);
  if(cmd=="aiResize"){ai_width_=(std::clamp)(d->GetInt("width"),320,1000);Layout();auto out=CefDictionaryValue::Create();out->SetInt("width",ai_width_);cb->Success(Json(out));return true;}
  if(cmd=="aiFeedbackEnd"){RootedCancelFeedback(main_window_);cb->Success("{}");return true;}
  if(cmd=="aiWaiting"){
    // Варианты ответа askUser едут в Telegram списком и inline-кнопками (до пяти).
    std::vector<std::string> options;
    if(auto list=d->GetList("options"))
      for(size_t i=0;i<list->GetSize()&&options.size()<5;++i){
        const std::string option=list->GetString(i);
        if(!option.empty()&&option.size()<=800)options.push_back(option);
      }
    RootedStartFeedback(main_window_,d->GetString("feedbackId"),d->GetString("question"),options);
    const bool hidden=!AIVisibleToUser();if(hidden){ai_unread_=(std::min)(999u,ai_unread_+1);SendAIUnread();}RootedNotifyReply(this,main_window_,hidden,"",true);cb->Success("{}");return true;
  }
  if(cmd=="aiReplyReady"){ReplyReady(d->GetString("title"),d->GetString("summary"));cb->Success("{}");return true;}
  // Ответ на команду управления: текст уходит в тот же личный чат Telegram.
  if(cmd=="aiTelegramReply"){RootedTelegramReply(d->GetString("text"));cb->Success("{}");return true;}
  if(cmd=="aiRead"){ReadAI();cb->Success("{}");return true;}
  AiDispatch(this,d,cb);return true;
}
extern std::wstring DownloadsDir();
bool DownloadClient::OnBeforeDownload(CefRefPtr<CefBrowser>,CefRefPtr<CefDownloadItem> item,const CefString& name,CefRefPtr<CefBeforeDownloadCallback> cb){
  CEF_REQUIRE_UI_THREAD();std::wstring safe=std::filesystem::path(name.ToWString()).filename().wstring();for(auto&c:safe)if(c==L':'||c==L'/'||c==L'\\'||c<L' ')c=L'_';if(safe.empty()||safe==L"."||safe==L"..")safe=L"download";
  std::wstring folder=RootedStorage::Setting("downloadFolder").empty()?DownloadsDir():CefString(RootedStorage::Setting("downloadFolder")).ToWString();std::error_code ec;std::filesystem::create_directories(folder,ec);std::filesystem::path path=std::filesystem::path(folder)/safe;std::string collision=RootedStorage::Setting("downloadCollision");if(collision.empty())collision="rename";
  if(collision=="rename"&&std::filesystem::exists(path)){auto stem=path.stem().wstring(),ext=path.extension().wstring();for(int n=1;n<10000;++n){auto candidate=path.parent_path()/(stem+L" ("+std::to_wstring(n)+L")"+ext);if(!std::filesystem::exists(candidate)){path=candidate;break;}}}
  else if(collision=="overwrite"&&std::filesystem::exists(path))std::filesystem::remove(path,ec);
  bool ask=prompt_next_||RootedStorage::Setting("downloadAsk")=="1"||collision=="ask";prompt_next_=false;int id=RootedStorage::NextDownloadId();ids[item->GetId()]=id;paths[id]=path.wstring();RootedStorage::UpsertDownload(id,CefString(path.filename().wstring()).ToString(),CefString(path.wstring()).ToString(),"progress",0,item->GetTotalBytes());
  auto d=CefDictionaryValue::Create();d->SetString("type","download");d->SetString("state","start");d->SetInt("id",id);d->SetString("name",CefString(path.filename().wstring()));d->SetString("path",CefString(path.wstring()));d->SetDouble("total",static_cast<double>(item->GetTotalBytes()));d->SetDouble("received",0);d->SetInt("percent",-1);live[id]=Json(d);states[id]="start";shell_->PushDownloadEvent(Json(d));cb->Continue(path.wstring(),ask);return true;
}
void DownloadClient::OnDownloadUpdated(CefRefPtr<CefBrowser>,CefRefPtr<CefDownloadItem> item,CefRefPtr<CefDownloadItemCallback> cb){
  CEF_REQUIRE_UI_THREAD();if(!item->IsValid())return;
  auto known=ids.find(item->GetId());if(known==ids.end())return;const int id=known->second;
  const std::string state=item->IsComplete()?"completed":item->IsCanceled()?"cancelled":item->IsInProgress()?(item->IsPaused()?"paused":"progress"):"interrupted";
  const long long received=item->GetReceivedBytes(),total=item->GetTotalBytes();
  // CEF computes the current transfer rate. Differencing notification times
  // produces spikes and wrongly includes bytes transferred before a pause.
  const double speed=state=="progress"?(std::max)(0.0,static_cast<double>(item->GetCurrentSpeed())):0.0;
  const double remaining=speed>0&&total>received?(total-received)/speed:0;
  std::wstring full=item->GetFullPath().ToWString();if(full.empty()&&paths.count(id))full=paths[id];
  const std::string full8=CefString(full);std::string file=item->GetSuggestedFileName();
  if(!full.empty())file=CefString(std::filesystem::path(full).filename().wstring());
  if(!item->IsInProgress()||states[id]!=state)RootedStorage::UpsertDownload(id,file,full8,state,received,total);
  states[id]=state;if(item->IsInProgress())controls[id]=cb;else controls.erase(id);
  auto d=CefDictionaryValue::Create();d->SetString("type","download");d->SetString("state",state);d->SetInt("id",id);
  d->SetInt("percent",item->GetPercentComplete());d->SetDouble("received",static_cast<double>(received));d->SetDouble("total",static_cast<double>(total));
  d->SetDouble("speed",speed);d->SetDouble("remaining",remaining);d->SetString("name",file);d->SetString("path",full8);
  // Publish the snapshot before dispatch: a listener may immediately request it.
  if(item->IsInProgress())live[id]=Json(d);
  else{live.erase(id);controls.erase(id);paths.erase(id);states.erase(id);ids.erase(item->GetId());}
  shell_->PushDownloadEvent(Json(d));
}
bool RootedShell::DownloadControl(int id,const std::string& action){
  CEF_REQUIRE_UI_THREAD();if(action!="cancel"&&action!="pause"&&action!="resume")return false;
  for(const auto& [hwnd,shell]:g_shells){
    if(!shell||shell->closing_||!shell->download_client_)continue;
    auto it=shell->download_client_->controls.find(id);if(it==shell->download_client_->controls.end()||!it->second)continue;
    if(action=="cancel")it->second->Cancel();else if(action=="pause")it->second->Pause();else it->second->Resume();return true;
  }
  return false;
}
std::string RootedShell::AllDownloadsJson(){
  CEF_REQUIRE_UI_THREAD();auto value=CefParseJSON(RootedStorage::DownloadsJson(),JSON_PARSER_RFC);
  auto d=value&&value->GetType()==VTYPE_DICTIONARY?value->GetDictionary():CefDictionaryValue::Create();
  auto list=CefListValue::Create();int i=0;
  for(const auto& [hwnd,shell]:g_shells){
    if(!shell||shell->closing_||!shell->download_client_)continue;
    for(const auto& [id,json]:shell->download_client_->live){auto x=CefParseJSON(json,JSON_PARSER_RFC);if(x&&x->GetType()==VTYPE_DICTIONARY)list->SetDictionary(i++,x->GetDictionary());}
  }
  d->SetList("live",list);d->SetInt("active",i);return Json(d);
}

void RootedShell::NotifyAIConfig(){for(const auto& pair:g_shells)if(pair.second&&!pair.second->closing_)pair.second->AiEvent("{\"type\":\"aiConfigChanged\"}");}

// v8.9.3 — команда из Telegram. Панель ИИ может быть ещё не создана или не готова:
// событие ждёт в очереди до aiReady, как и остальные отложенные события.
void RootedShell::TelegramCommand(const std::string& text){
  if(closing_||text.empty())return;
  auto event=CefDictionaryValue::Create();event->SetString("type","aiTelegramCommand");event->SetString("text",text);
  const std::string json=Json(event);
  if(ai_ready_&&ai_browser_){AiEvent(json);return;}
  if(pending_ai_events_.size()>=8)pending_ai_events_.erase(pending_ai_events_.begin());
  pending_ai_events_.push_back(json);
  if(!ai_browser_&&!ai_creating_)ToggleAI();  // чат нужен живым, чтобы выполнить запрос
}

void RootedShell::AiEvent(const std::string& event){
  PushEventTo(ai_browser_,event);
  auto value=CefParseJSON(event,JSON_PARSER_RFC);
  auto data=value&&value->GetType()==VTYPE_DICTIONARY?value->GetDictionary():nullptr;
  const std::string type=data?data->GetString("type").ToString():"";
  if(this==Primary()&&type!="aiChunk"&&type!="aiPrompt")
    RootedAutomationEmit("ai.state",AutomationAIStatus());
}

bool RootedShell::AskFromOmnibox(const std::string& text,const std::string& request_id){
  if(closing_||text.empty()||pending_ai_events_.size()>=8)return false;
  if(!ai_browser_&&!ai_creating_)ToggleAI();
  else if(ai_browser_)SetAIVisible(true);
  else ai_visible_=true;
  if(!ai_browser_&&!ai_creating_)return false;
  auto event=CefDictionaryValue::Create();event->SetString("type","aiOmniboxRequest");event->SetString("text",text);event->SetString("requestId",request_id);
  if(ai_ready_&&ai_browser_)AiEvent(Json(event));else pending_ai_events_.push_back(Json(event));
  return true;
}

void RootedShell::ComposeAI(const std::string& text){
  pending_ai_prompt_=text;if(!ai_visible_)ToggleAI();
  if(ai_browser_){auto event=CefDictionaryValue::Create();event->SetString("type","aiPrompt");event->SetString("data",pending_ai_prompt_);AiEvent(Json(event));}
  RootedAutomationEmit("ai.state",AutomationAIStatus());
}

std::string RootedShell::AutomationAIStatus() const{
  auto data=CefDictionaryValue::Create();data->SetBool("visible",AIVisibleToUser());
  data->SetBool("panelOpen",ai_visible_);data->SetBool("ready",ai_ready_);
  data->SetBool("creating",ai_creating_);data->SetInt("unread",static_cast<int>(ai_unread_));
  return Json(data);
}

bool RootedShell::AIVisibleToUser() const{return main_window_&&ai_visible_&&!IsIconic(main_window_)&&GetForegroundWindow()==main_window_;}
void RootedShell::SendAIUnread(){auto d=CefDictionaryValue::Create();d->SetString("type","aiUnread");d->SetInt("count",static_cast<int>(ai_unread_));PushEventTo(ui_browser_,Json(d));if(this==Primary())RootedAutomationEmit("ai.state",AutomationAIStatus());}
void RootedShell::ReadAI(){if(!AIVisibleToUser())return;ai_unread_=0;RootedRemoveNotification(main_window_);SendAIUnread();}
void RootedShell::ReplyReady(const std::string& title,const std::string& summary){if(closing_)return;const bool hidden=!AIVisibleToUser();if(hidden){ai_unread_=(std::min)(999u,ai_unread_+1);SendAIUnread();}RootedNotifyReply(this,main_window_,hidden,title,false,summary);}
void RootedShell::OpenAIResult(){if(closing_)return;ShowWindow(main_window_,IsIconic(main_window_)?SW_RESTORE:SW_SHOW);SetForegroundWindow(main_window_);if(!ai_visible_)ToggleAI();ReadAI();}
void RootedShell::PromptNextDownload(){if(download_client_)download_client_->PromptNext();}
