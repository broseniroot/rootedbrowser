#include "devtools.h"
#include "automation.h"
#include "shell.h"
#include "omnibox.h"
#include "desktop_services.h"
#include "ai.h"
#include "mcp.h"
#include "design.h"
#include "storage.h"
#include "ai_panel_geometry.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>
#include <ctime>
#include <vector>
#include "include/cef_parser.h"
#include "include/cef_permission_handler.h"
#include "include/cef_image.h"
#include <dwmapi.h>

// 8.9.9.4 (owner): downloads / shields / confirm / session are plain CHILD
// windows of the browser window again, with square corners. Round 8 made them
// owned top-level windows so DWM could round them, but such windows live on
// their own: they reappeared before the browser on start / restore, got the
// Windows 11 frame + shadow and did not move with the chrome. A child window
// is part of the browser window — shown, minimized, restored, moved and
// painted together with it. No window region is ever set (BUGS-r8955 §1
// «пиксельная дуга»), the pages fill the window edge to edge (common.css).
// Only the omnibox suggestions keep the DWM-rounded owned host (omnibox.cc).
// Coordinates are client coordinates of |owner|.
void RootedPopupWindowInfo(CefWindowInfo& wi,HWND owner,const CefRect& client,bool visible){
  wi.SetAsChild(owner,client);
  if(!visible)wi.style&=~WS_VISIBLE;
  wi.runtime_style=CEF_RUNTIME_STYLE_ALLOY;
}
// Kept for callers: child windows are never rounded (DWM ignores them and a
// region would cut hard pixels).
void RootedPopupRound(HWND){}
void RootedPopupPlace(HWND owner,HWND hwnd,const CefRect& client){
  if(!owner||!hwnd)return;
  ::SetWindowPos(hwnd,HWND_TOP,client.x,client.y,client.width,client.height,SWP_NOACTIVATE);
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
  if(was_active&&parent)::SetActiveWindow(parent);  // only if an owned window was active (legacy)
  if(parent){::MapWindowPoints(HWND_DESKTOP,parent,reinterpret_cast<POINT*>(&r),2);
    ::RedrawWindow(parent,&r,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_UPDATENOW);}
  ::DwmFlush();
}
std::string Json(CefRefPtr<CefDictionaryValue> d) { auto v=CefValue::Create(); v->SetDictionary(d); return CefWriteJSON(v,JSON_WRITER_DEFAULT); }
class PanelClient : public CefClient, public CefLifeSpanHandler, public CefKeyboardHandler, public CefPermissionHandler {
 public:
  using PanelKind = RootedShell::PanelKind;
  // 8.9.10.13: osr != null -> off-screen downloads / shields card (osr_popup.cc).
  PanelClient(RootedShell* s,PanelKind kind,CefRefPtr<RootedOsrSurface> osr=nullptr):s_(s),kind_(kind),osr_(osr){}
  CefRefPtr<CefRenderHandler> GetRenderHandler() override {return osr_.get();}
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override {return osr_.get();}
  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override {return osr_.get();}
  CefRefPtr<CefRequestHandler> GetRequestHandler() override {return osr_.get();}  // 8.9.10.16: renderer hang/crash -> osr.log
  CefRefPtr<CefKeyboardHandler> GetKeyboardHandler() override {return this;}
  bool OnPreKeyEvent(CefRefPtr<CefBrowser>,const CefKeyEvent& e,CefEventHandle,bool*) override {return s_->HandleGlobalKey(e);}
  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override {return this;}
  CefRefPtr<CefPermissionHandler> GetPermissionHandler() override {return this;}
  // AI-CHAT-STYLES-PLAN §5.13: the AI panel (rooted://app/ai.html) may use the
  // microphone for voice input; audio is transcribed locally (voice_input.cc).
  // Nothing else in a panel gets media access, and never the camera.
  bool OnRequestMediaAccessPermission(CefRefPtr<CefBrowser>,CefRefPtr<CefFrame> frame,const CefString& origin,uint32_t requested,CefRefPtr<CefMediaAccessCallback> callback) override {
    std::string o=origin.ToString();while(!o.empty()&&o.back()=='/')o.pop_back();
    const std::string url=frame?frame->GetURL().ToString():std::string();
    const bool ai_panel=kind_==PanelKind::Ai&&o=="rooted://app"&&url.rfind("rooted://app/ai.html",0)==0;
    const uint32_t audio=static_cast<uint32_t>(CEF_MEDIA_PERMISSION_DEVICE_AUDIO_CAPTURE);
    if(ai_panel&&requested==audio)callback->Continue(audio);else callback->Cancel();
    return true;
  }
  // 8.9.9.9: ссылка из ответа ИИ (target=_blank) открывала голое окно Windows,
  // которое регистрировалось как панель и не закрывалось. Попапов нет вообще.
  ROOTED_UI_NO_NATIVE_POPUPS(s_)
  void OnAfterCreated(CefRefPtr<CefBrowser> b) override {
    if(b && b->IsPopup()){b->GetHost()->CloseBrowser(true);return;}
    s_->AttachPanel(b,kind_);
    RootedApplyUiZoom(b);
  }
  bool DoClose(CefRefPtr<CefBrowser> b) override {
    if(b && b->IsPopup()) return false;
    if(osr_) return false;  // windowless: no child HWND to destroy
    CefPostTask(TID_UI,base::BindOnce([](CefRefPtr<CefBrowser> browser){
      if(browser && browser->IsValid()){HWND child=browser->GetHost()->GetWindowHandle();
        if(child && ::IsWindow(child) && (::GetWindowLongPtrW(child,GWL_STYLE)&WS_CHILD))::DestroyWindow(child);}
    },b));return true;
  }
  void OnBeforeClose(CefRefPtr<CefBrowser> b) override {if(b && b->IsPopup())return;s_->ClosePanel(b,kind_);}
  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> b,CefRefPtr<CefFrame> f,CefProcessId p,CefRefPtr<CefProcessMessage> m) override {return s_->HandleUiMessage(b,f,p,m);}
 private:
  RootedShell* s_; PanelKind kind_; CefRefPtr<RootedOsrSurface> osr_;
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
  static const std::set<std::string> pages={"/password-manager.html","/omnibox-popup.html","/index.html","/newtab.html","/welcome.html","/data.html","/history.html","/bookmarks.html","/settings.html","/downloads.html","/menu.html","/session.html","/confirm.html","/ai.html","/downloads-popup.html","/shields-popup.html","/providers.html","/shields.html","/design.html","/automation.html","/modules.html","/import.html","/hotkeys.html","/automation-openapi.json"};
  return pages.count(path)>0;
}
void FetchRootedFavicon(RootedShell* s,int64_t id,CefRefPtr<CefBrowser> b,const std::string& u) {
  if(u.rfind("https://",0)!=0 && u.rfind("http://",0)!=0 && u.rfind("data:image/",0)!=0) return;
  b->GetHost()->DownloadImage(u,true,32,false,new FavCallback(s,id,b->GetMainFrame()->GetURL()));
}
namespace {
std::pair<std::string,int> AIMotionConfig() {
  auto root=RootedDesignDocument();
  auto scopes=root?root->GetDictionary("scopes"):nullptr;
  auto ai=scopes?scopes->GetDictionary("ai"):nullptr;
  auto panel=ai?ai->GetDictionary("panelMotion"):nullptr;
  std::string mode=panel?panel->GetString("mode").ToString():"inherit";
  if(mode.empty()||mode=="inherit")mode=RootedStorage::Setting("motion");
  if(mode.empty()||mode=="genie")mode="macos";  // 8.9.10.13: genie = old macos curve for the windowed fallback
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
std::string RootedShell::AiSnapKey() const{
  // The cached snapshot is only reused for the same window size, scale, chat
  // style, theme and design (else the old native motion runs once).
  RECT rc{};if(main_window_)::GetClientRect(main_window_,&rc);
  std::string design;if(auto design_doc=RootedDesignDocument())design=Json(design_doc);
  return std::to_string(rc.right)+"x"+std::to_string(rc.bottom)+"@"+std::to_string(main_window_?RootedUiDpi(main_window_):96)+"|"+
         RootedStorage::Setting("aiChatStyle")+"|"+RootedStorage::Setting("theme")+"|"+RootedStorage::Setting("accent")+"|"+std::to_string(ai_width_)+"|"+
         std::to_string(std::hash<std::string>{}(design));
}
// 8.9.10.13 (OSR-PLAN stage 3): snapshot motion of the AI chat (osr_ai.cc).
// false = run the native window motion below.
bool RootedShell::BeginAISnapshotMotion(bool show){
  if(!RootedOsrFeature("ai")||!ai_browser_||closing_||IsFullscreen()||!main_window_)return false;
  const auto config=AIMotionConfig();
  if(config.second<=0)return false;  // motion off: instant, as before
  using rooted::osr::Effect;
  Effect effect=Effect::kNone;
  const std::string setting=RootedStorage::Setting("aiMotion");
  auto root=RootedDesignDocument();auto scopes=root?root->GetDictionary("scopes"):nullptr;
  auto ai=scopes?scopes->GetDictionary("ai"):nullptr;auto panel=ai?ai->GetDictionary("panelMotion"):nullptr;
  int duration=-1;
  if(panel&&panel->GetType("duration")==VTYPE_INT)duration=(std::max)(0,(std::min)(3000,panel->GetInt("duration")));
  if(!rooted::osr::ParseAiMode(setting,&effect)&&!(panel&&panel->GetType("mode")==VTYPE_STRING&&rooted::osr::ParseAiMode(panel->GetString("mode"),&effect)))
    effect=rooted::osr::AiAutoEffect(RootedStorage::Setting("aiChatStyle"));
  std::shared_ptr<const rooted::osr::CustomMotion> custom;
  if(effect==Effect::kCustom){
    // Design API scopes.ai.panelMotion custom keyframes (the collapse; open = reverse).
    auto parsed=std::make_shared<rooted::osr::CustomMotion>();std::string why;
    const std::string keyframes=panel&&panel->GetType("keyframes")==VTYPE_STRING?panel->GetString("keyframes").ToString():std::string();
    const std::string easing=panel&&panel->GetType("easing")==VTYPE_STRING?panel->GetString("easing").ToString():std::string();
    // 8.9.10.16: + panelMotion.shader / mesh / overflow (RSL, docs/CUSTOM-EFFECTS-PLAN.md).
    const std::string shader=panel&&panel->GetType("shader")==VTYPE_STRING?panel->GetString("shader").ToString():std::string();
    const auto num=[&](const char* key,double fallback){const auto t=panel?panel->GetType(key):VTYPE_NULL;return t==VTYPE_INT?static_cast<double>(panel->GetInt(key)):t==VTYPE_DOUBLE?panel->GetDouble(key):fallback;};
    std::string warning;
    if(rooted::osr::ParseCustomEffect(keyframes,easing,shader,num("mesh",8),num("overflow",0),parsed.get(),&why,&warning)){parsed->duration_ms=duration>0?duration:980;custom=parsed;if(!warning.empty())RootedOsrLog("ai: "+warning);}
    else{RootedOsrLog("ai: custom effect unusable ("+why+"), style effect");effect=rooted::osr::AiAutoEffect(RootedStorage::Setting("aiChatStyle"));}
  }
  if(effect==Effect::kNone||duration==0)return false;
  rooted::osr::Timing timing=rooted::osr::AiTiming(effect);
  if(effect==Effect::kCustom){timing.open_ms=timing.close_ms=duration>0?duration:980;timing.custom=custom;}  // common.js default
  if(duration>0&&timing.open_ms>0){timing.close_ms=(std::max)(1,::MulDiv(timing.close_ms,duration,timing.open_ms));timing.open_ms=duration;}
  const bool dock=rooted::AIPanelLayoutFor(RootedStorage::Setting("aiChatStyle")).mode==rooted::kAIPanelDock;
  const HWND main=main_window_;
  const COLORREF ac=RootedCurrentColors().accent;
  const uint32_t accent=0xFF000000u|(static_cast<uint32_t>(GetRValue(ac))<<16)|(static_cast<uint32_t>(GetGValue(ac))<<8)|GetBValue(ac);
  const std::string key=AiSnapKey();
  const auto open_done=[main](){auto it=g_shells.find(main);if(it==g_shells.end()||!it->second)return;auto s=it->second;s->ai_snap_hold_=false;s->Layout();
      if(s->ai_browser_)::RedrawWindow(s->ai_browser_->GetHost()->GetWindowHandle(),nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);};
  if(ai_stage_&&ai_stage_->Playing()){
    // 8.9.10.14: a toggle during the stage motion turns it around from the
    // current frame (same snapshot, no new capture); BeginAIMotion stops the
    // stage and starts over only when this is not possible.
    if(ai_snap_image_.Empty()||ai_snap_key_!=key)return false;
    if(!ai_stage_->Reverse(show,show?timing.open_ms:timing.close_ms,show?std::function<void()>(open_done):std::function<void()>()))return false;
    ++ai_motion_serial_;ai_motion_mode_=config.first;ai_motion_from_=ai_motion_to_=ai_motion_progress_=show?1.0:0.0;
    ai_motion_active_=false;ai_motion_duration_=0;KillTimer(main_window_,0x524D);ai_snap_hold_=show;
    SendAIMotionState();Layout();
    RootedOsrLog(std::string("ai: reverse to ")+(show?"open ":"close ")+rooted::osr::EffectId(effect));
    return true;
  }
  if(!show){
    if(ai_motion_active_||ai_motion_progress_<1.0||!ai_rest_valid_)return false;
    rooted::osr::Image shot;
    if(!RootedOsrCapture(ai_browser_->GetHost()->GetWindowHandle(),false,&shot))return false;
    const RECT card=ai_rest_rect_;
    if(shot.w!=card.right-card.left||shot.h!=card.bottom-card.top)return false;
    RootedAiFitShot(shot,shot.w,shot.h,ai_rest_radius_);  // float card: AA corners like its window region
    if(!ai_stage_)ai_stage_=RootedAiStage::Create(main_window_);
    if(!ai_stage_)return false;
    ai_snap_image_=shot;ai_snap_rect_=card;ai_snap_key_=key;
    // The live chat goes now; the page underneath takes its width back.
    ++ai_motion_serial_;ai_motion_mode_=config.first;ai_motion_from_=ai_motion_to_=ai_motion_progress_=0.0;
    ai_motion_active_=false;ai_motion_duration_=0;KillTimer(main_window_,0x524D);ai_snap_hold_=false;
    SendAIMotionState();Layout();
    ai_stage_->Play(effect,shot,card,PopupAnchorRect(kAnchorAi,CefRect(card.left,card.top,card.right-card.left,card.bottom-card.top)),dock,accent,false,timing.close_ms,nullptr,timing.custom);
    RootedOsrLog(std::string("ai: close ")+rooted::osr::EffectId(effect));
    return true;
  }
  if(ai_motion_active_||ai_motion_progress_>0.001)return false;
  if(ai_snap_image_.Empty()||ai_snap_key_!=key){
    // No picture of the chat for this window yet: take one first (DevTools,
    // nothing changes on screen), the open then plays from it. Once per key if
    // that fails (the native window motion runs instead).
    if(ai_prime_failed_key_==key)return false;
    if(!ai_stage_)ai_stage_=RootedAiStage::Create(main_window_);
    if(!ai_stage_)return false;
    BeginAiPrime(key);
    return true;
  }
  if(!ai_stage_)ai_stage_=RootedAiStage::Create(main_window_);
  if(!ai_stage_)return false;
  const RECT card=ai_snap_rect_;
  // Final layout now (hidden under the stage); the live window appears at u=1.
  ++ai_motion_serial_;ai_motion_mode_=config.first;ai_motion_from_=ai_motion_to_=ai_motion_progress_=1.0;
  ai_motion_active_=false;ai_motion_duration_=0;KillTimer(main_window_,0x524D);ai_snap_hold_=true;
  SendAIMotionState();Layout();
  ai_stage_->Play(effect,ai_snap_image_,card,PopupAnchorRect(kAnchorAi,CefRect(card.left,card.top,card.right-card.left,card.bottom-card.top)),dock,accent,true,timing.open_ms,open_done,timing.custom);
  RootedOsrLog(std::string("ai: open ")+rooted::osr::EffectId(effect));
  return true;
}
// First-open snapshot (8.9.10.13): the chat at its rest rect, window region
// empty, shown to Chromium; once aiReady + a short settle the DevTools picture
// is taken (≤ 1.5 s in all), then BeginAIMotion(true) plays the open from it.
void RootedShell::BeginAiPrime(const std::string& key){
  CancelAiPrime();
  ai_priming_=true;ai_prime_capturing_=false;ai_prime_key_=key;const int serial=++ai_prime_serial_;
  ai_prime_rect_=RECT{0,0,0,0};ai_clip_width_=ai_clip_height_=-2;
  ++ai_motion_serial_;ai_motion_active_=false;ai_motion_duration_=0;KillTimer(main_window_,0x524D);
  SendAIMotionState();Layout();
  RootedOsrLog("ai: first open, taking the snapshot");
  CefPostDelayedTask(TID_UI,base::BindOnce([](HWND w,int s){if(auto* sh=RootedShell::ForWindow(w))if(sh->ai_priming_&&sh->ai_prime_serial_==s)sh->AiPrimeDone(s,false,rooted::osr::Image{});},main_window_,serial),1500);
  AiPrimeStep(serial);
}
void RootedShell::AiPrimeStep(int serial){
  if(!ai_priming_||serial!=ai_prime_serial_||ai_prime_capturing_||!ai_ready_||!ai_browser_)return;
  ai_prime_capturing_=true;
  // A few frames for the resize / first paint at the rest size.
  CefPostDelayedTask(TID_UI,base::BindOnce([](HWND w,int s){if(auto* sh=RootedShell::ForWindow(w))sh->AiPrimeCapture(s);},main_window_,serial),90);
}
void RootedShell::AiPrimeCapture(int serial){
  if(!ai_priming_||serial!=ai_prime_serial_||!ai_browser_)return;
  const HWND main=main_window_;
  RootedAiDevToolsShot(ai_browser_,900,[main,serial](bool ok,rooted::osr::Image image){
    if(auto* sh=RootedShell::ForWindow(main))sh->AiPrimeDone(serial,ok,std::move(image));});
}
void RootedShell::AiPrimeDone(int serial,bool ok,rooted::osr::Image image){
  if(!ai_priming_||serial!=ai_prime_serial_)return;
  const RECT card=ai_prime_rect_;const int w=card.right-card.left,h=card.bottom-card.top;
  CancelAiPrime();
  if(ok&&w>0&&h>0&&!image.Empty()){
    RootedAiFitShot(image,w,h,ai_prime_radius_);
    ai_snap_image_=std::move(image);ai_snap_rect_=card;ai_snap_key_=ai_prime_key_;
  }else{
    ai_prime_failed_key_=ai_prime_key_;
    RootedOsrLog("ai: no first-open snapshot, native motion");
  }
  if(ai_visible_&&ai_browser_&&!closing_)BeginAIMotion(true);else Layout();
}
void RootedShell::CancelAiPrime(){
  if(!ai_priming_)return;
  ai_priming_=false;ai_prime_capturing_=false;++ai_prime_serial_;
  ai_clip_width_=ai_clip_height_=-2;  // rebuild the real window region
}
void RootedShell::BeginAIMotion(bool show) {
  if(ai_priming_){CancelAiPrime();if(!show){Layout();return;}}
  if(ai_stage_&&ai_stage_->Playing()){
    if(BeginAISnapshotMotion(show))return;  // 8.9.10.14: reversed in place
    ai_stage_->Stop();if(ai_snap_hold_){ai_snap_hold_=false;Layout();}
  }
  if(BeginAISnapshotMotion(show))return;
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
  const int width=(std::min)((std::max)(1,right-left),::MulDiv(410,RootedUiDpi(main_window_),96));
  CefWindowInfo wi;wi.SetAsChild(main_window_,CefRect((std::max)(left,right-width),top,width,(std::max)(1,area.height)));wi.runtime_style=CEF_RUNTIME_STYLE_ALLOY;wi.style&=~WS_VISIBLE;
  CefBrowserSettings bs;bs.background_color=RootedThemeSurfaceArgb("ai");
  if(!CefBrowserHost::CreateBrowser(wi,new PanelClient(this,PanelKind::Ai),"rooted://app/ai.html",bs,nullptr,nullptr)) {ai_creating_=false;ai_visible_=false;}
  else NoteBrowserCreated();
}
CefRect RootedShell::DownloadsRect() const {
  RECT r;::GetClientRect(main_window_,&r);int dpi=RootedUiDpi(main_window_);auto design=RootedDesignCurrentGeometry();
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
  CefWindowInfo wi;CefBrowserSettings bs;bs.background_color=RootedThemeSurfaceArgb("downloadsPopup");
  downloads_osr_=RootedOsrPopup::Create(main_window_,RootedOsrPopup::Kind::kDownloads);  // 8.9.10.13
  if(downloads_osr_){PlaceOsrPopup(downloads_osr_,DownloadsRect(),kAnchorDownloads);wi.SetAsWindowless(downloads_osr_->hwnd());wi.external_begin_frame_enabled=true;wi.runtime_style=CEF_RUNTIME_STYLE_ALLOY;bs.windowless_frame_rate=downloads_osr_->FrameRate();}
  else RootedPopupWindowInfo(wi,main_window_,DownloadsRect(),false);
  if(!CefBrowserHost::CreateBrowser(wi,new PanelClient(this,PanelKind::Downloads,downloads_osr_.get()),"rooted://app/downloads-popup.html",bs,nullptr,nullptr)){downloads_visible_=false;RootedRequestDevToolsLayout(this);downloads_creating_=false;if(downloads_osr_){downloads_osr_->Detach();downloads_osr_=nullptr;}}
  else NoteBrowserCreated();
}
void RootedShell::HideDownloads(){if(!downloads_visible_)return;downloads_visible_=false;RootedRequestDevToolsLayout(this);ToolbarMotion(PanelKind::Downloads,false);}
// V6.7 — меню щитов: карточка под кнопкой щита в тулбаре.
// Ширина 360 CSS px, верх 64 = tabstrip 34 + toolbar 30.
CefRect RootedShell::ShieldsRect() const {
  RECT r;::GetClientRect(main_window_,&r);int dpi=RootedUiDpi(main_window_);auto design=RootedDesignCurrentGeometry();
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
  CefWindowInfo wi;CefBrowserSettings bs;bs.background_color=RootedThemeSurfaceArgb("shieldsPopup");
  shields_osr_=RootedOsrPopup::Create(main_window_,RootedOsrPopup::Kind::kShields);  // 8.9.10.13
  if(shields_osr_){PlaceOsrPopup(shields_osr_,ShieldsRect(),kAnchorShields);wi.SetAsWindowless(shields_osr_->hwnd());wi.external_begin_frame_enabled=true;wi.runtime_style=CEF_RUNTIME_STYLE_ALLOY;bs.windowless_frame_rate=shields_osr_->FrameRate();}
  else RootedPopupWindowInfo(wi,main_window_,ShieldsRect(),false);
  if(!CefBrowserHost::CreateBrowser(wi,new PanelClient(this,PanelKind::Shields,shields_osr_.get()),"rooted://app/shields-popup.html",bs,nullptr,nullptr)){shields_visible_=false;RootedRequestDevToolsLayout(this);shields_creating_=false;if(shields_osr_){shields_osr_->Detach();shields_osr_=nullptr;}}
  else NoteBrowserCreated();
}
void RootedShell::HideShields(){if(!shields_visible_)return;shields_visible_=false;RootedRequestDevToolsLayout(this);ToolbarMotion(PanelKind::Shields,false);}
// 8.9.10.4 (owner): the downloads / shields popups open and close natively,
// like the menu: the child window keeps its full size (no reflow) and a
// rectangular window region grows from the toolbar button corner on open
// (ease-out) and shrinks back into it on close (ease-in); the window is hidden
// only when the region has collapsed. Before, the page faded its own content
// and the window vanished in one frame. The region is plain rectangles (no
// arcs, BUGS-r8955 §1) and is removed at rest, so the open popup is unchanged.
void RootedShell::ToolbarMotion(PanelKind kind,bool show){
  auto browser=kind==PanelKind::Downloads?downloads_browser_:shields_browser_;
  const bool ready=kind==PanelKind::Downloads?downloads_ready_:shields_ready_;
  if(!browser||!ready)return;
  auto& a=toolbar_anim_[kind==PanelKind::Downloads?0:1];
  if(auto osr=kind==PanelKind::Downloads?downloads_osr_:shields_osr_){
    // 8.9.10.13 (OSR-PLAN stage 1): native genie/fold into the toolbar button.
    const int serial=++toolbar_motion_serial_;
    const char* scope=kind==PanelKind::Downloads?"downloadsPopup":"shieldsPopup";
    rooted::osr::Timing timing;const auto effect=PopupEffect(scope,&timing);
    a=ToolbarAnim{};a.progress=show?1.0:0.0;
    auto event=CefDictionaryValue::Create();event->SetString("type","toolbarMotion");event->SetBool("show",show);event->SetInt("serial",serial);event->SetString("owner","native");event->SetBool("osr",true);PushEventTo(browser,Json(event));
    if(show){const CefRect r=kind==PanelKind::Downloads?DownloadsRect():ShieldsRect();PlaceOsrPopup(osr,r,kind==PanelKind::Downloads?kAnchorDownloads:kAnchorShields);}
    osr->Animate(show,effect,timing);
    if(show)osr->Raise();
    return;
  }
  HWND hwnd=browser->GetHost()->GetWindowHandle();
  const int serial=++toolbar_motion_serial_;
  ::SetPropW(hwnd,L"RootedToolbarMotion",reinterpret_cast<HANDLE>(static_cast<INT_PTR>(serial)));
  int duration=220;
  auto design=RootedDesignDocument();
  auto scopes=design?design->GetDictionary("scopes"):nullptr;
  auto scope=scopes?scopes->GetDictionary(kind==PanelKind::Downloads?"downloadsPopup":"shieldsPopup"):nullptr;
  auto motion=scope?scope->GetDictionary("panelMotion"):nullptr;
  if(motion){
    if(motion->HasKey("duration"))duration=(std::max)(0,(std::min)(3000,motion->GetInt("duration")));
    if(motion->GetString("mode")=="none")duration=0;
  }
  if(MotionDelay()==0)duration=0;
  a.duration=duration;a.from=a.progress;a.to=show?1.0:0.0;a.started=GetTickCount64();
  a.active=duration>0&&std::abs(a.to-a.from)>0.001;
  if(show){
    ::RemovePropW(hwnd,L"RootedToolbarClosing");
    if(!a.active)a.progress=1.0;
    ApplyToolbarClip(kind);  // clip before the window becomes visible
    ::ShowWindow(hwnd,SW_SHOWNOACTIVATE);
  } else {
    ::SetPropW(hwnd,L"RootedToolbarClosing",reinterpret_cast<HANDLE>(1));
  }
  auto event=CefDictionaryValue::Create();event->SetString("type","toolbarMotion");event->SetBool("show",show);event->SetInt("serial",serial);event->SetString("owner","native");PushEventTo(browser,Json(event));
  if(!show&&!a.active){a.progress=0.0;RootedHideToolbarPopup(hwnd);return;}
  if(a.active)SetTimer(main_window_,0x5251,16,nullptr);
}
HRGN RootedRoundRegion(int w,int h,int r,int visible_h);  // shell.cc (AI card corners)
constexpr int kRootedPopupRadiusCss=12;  // menu / downloads / shields corners (CSS px)
// 8.9.10.5: one reveal for every chrome dropdown (menu, downloads, shields,
// session strip). The window keeps its full size; a region grows from the
// corner next to the toolbar button (|vertical|: from the top edge, full width).
// 8.9.10.6 (owner): the region has the AI card's row-by-row rounded corners
// (RootedRoundRegion), also at rest, so the page and its wallpaper end exactly
// at the rounded edge — before, the square window showed outside the CSS
// corners. radius 0 = square; at rest a square region is removed.
// |cache| holds the last x/y/w/h so an unchanged region is not set again.
void RootedRevealClip(HWND hwnd,double p,bool at_rest,int dpi,int cache[4],int radius_css,bool vertical){
  if(!hwnd||!::IsWindow(hwnd))return;
  p=(std::max)(0.0,(std::min)(1.0,p));
  RECT cr{};::GetClientRect(hwnd,&cr);
  const int w=(std::max)(1,static_cast<int>(cr.right)),h=(std::max)(1,static_cast<int>(cr.bottom));
  const int radius=radius_css>0?(std::max)(1,::MulDiv(radius_css,dpi,96)):0;
  if(at_rest&&p>=1.0&&radius==0){
    if(cache[2]!=-1&&::SetWindowRgn(hwnd,nullptr,TRUE))cache[0]=cache[1]=cache[2]=cache[3]=-1;
    return;
  }
  const int minw=vertical?w:(std::min)(w,(std::max)(8,::MulDiv(22,dpi,96))),minh=(std::min)(h,(std::max)(vertical?1:8,::MulDiv(vertical?1:16,dpi,96)));
  const int rw=minw+static_cast<int>(std::lround((w-minw)*p)),rh=minh+static_cast<int>(std::lround((h-minh)*p));
  const auto geo=RootedDesignCurrentGeometry();
  const int x=vertical||geo.tabs_position!="left"?w-rw:0,y=!vertical&&geo.tabs_position=="bottom"?h-rh:0;
  if(cache[0]==x&&cache[1]==y&&cache[2]==rw&&cache[3]==rh)return;
  HRGN region=radius>0?RootedRoundRegion(rw,rh,radius,rh): ::CreateRectRgn(0,0,rw,rh);
  if(!region)return;
  if(x||y)::OffsetRgn(region,x,y);
  if(::SetWindowRgn(hwnd,region,TRUE)){cache[0]=x;cache[1]=y;cache[2]=rw;cache[3]=rh;}
  else ::DeleteObject(region);
}
// Open: fast start, soft landing. Close: soft start, fast finish into the button.
double RootedRevealEase(double t,bool opening){
  t=(std::max)(0.0,(std::min)(1.0,t));
  return opening?1.0-std::pow(1.0-t,3.0):t*t*t;
}
void RootedShell::ApplyToolbarClip(PanelKind kind){
  auto browser=kind==PanelKind::Downloads?downloads_browser_:shields_browser_;
  if(!browser)return;
  auto& a=toolbar_anim_[kind==PanelKind::Downloads?0:1];
  RootedRevealClip(browser->GetHost()->GetWindowHandle(),a.progress,!a.active,RootedUiDpi(main_window_),a.clip,kRootedPopupRadiusCss,false);
}
void RootedShell::TickToolbarMotion(){
  bool any=false;const ULONGLONG now=GetTickCount64();
  for(int i=0;i<2;++i){
    auto& a=toolbar_anim_[i];if(!a.active)continue;
    const PanelKind kind=i==0?PanelKind::Downloads:PanelKind::Shields;
    auto browser=i==0?downloads_browser_:shields_browser_;
    if(!browser){a.active=false;continue;}
    const double distance=(std::max)(.001,std::abs(a.to-a.from));
    double t=(now-a.started)/(static_cast<double>((std::max)(1,a.duration))*distance);
    t=(std::max)(0.0,(std::min)(1.0,t));
    const double e=RootedRevealEase(t,a.to>a.from);
    a.progress=a.from+(a.to-a.from)*e;
    if(t>=1.0){
      a.progress=a.to;a.active=false;
      if(a.to<=0.0){RootedHideToolbarPopup(browser->GetHost()->GetWindowHandle());continue;}
    }
    ApplyToolbarClip(kind);
    if(a.active)any=true;
  }
  if(!any)KillTimer(main_window_,0x5251);
}
void RootedShell::AttachPanel(CefRefPtr<CefBrowser> b,PanelKind kind){
  if(closing_){b->GetHost()->CloseBrowser(true);return;}
  bool visible=false;
  switch(kind){
    case PanelKind::Ai:ai_browser_=b;ai_creating_=false;ai_clip_width_=-1;ai_clip_height_=-1;visible=ai_visible_;break;
    case PanelKind::Downloads:downloads_browser_=b;downloads_creating_=false;downloads_ready_=false;toolbar_anim_[0]=ToolbarAnim{};break;
    case PanelKind::Shields:shields_browser_=b;shields_creating_=false;shields_ready_=false;toolbar_anim_[1]=ToolbarAnim{};break;
  }
  if(auto osr=kind==PanelKind::Downloads?downloads_osr_:kind==PanelKind::Shields?shields_osr_:nullptr){osr->Attach(b);Layout();return;}  // 8.9.10.13
  if(kind!=PanelKind::Ai)RootedPopupRound(b->GetHost()->GetWindowHandle());
  ::ShowWindow(b->GetHost()->GetWindowHandle(),visible?(kind==PanelKind::Ai?SW_SHOW:SW_SHOWNOACTIVATE):SW_HIDE);if(kind==PanelKind::Ai&&visible)BeginAIMotion(true);else Layout();
}
void RootedShell::ClosePanel(CefRefPtr<CefBrowser> b,PanelKind kind){
  if(ui_router_)ui_router_->OnBeforeClose(b);
  switch(kind){
    case PanelKind::Ai:AiCancel(this);CancelAiPrime();ai_ready_=false;ai_browser_=nullptr;ai_visible_=false;break;
    case PanelKind::Downloads:if(downloads_osr_){downloads_osr_->Detach();downloads_osr_=nullptr;}downloads_browser_=nullptr;downloads_visible_=false;toolbar_anim_[0]=ToolbarAnim{};RootedRequestDevToolsLayout(this);break;
    case PanelKind::Shields:if(shields_osr_){shields_osr_->Detach();shields_osr_=nullptr;}shields_browser_=nullptr;shields_visible_=false;toolbar_anim_[1]=ToolbarAnim{};RootedRequestDevToolsLayout(this);break;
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
    // 8.9.10.4: the native region motion owns the hide (TickToolbarMotion).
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
    if(ai_priming_)AiPrimeStep(ai_prime_serial_);  // first-open snapshot waits for the page
    auto ev=CefDictionaryValue::Create();ev->SetString("type","aiPrompt");ev->SetString("data",pending_ai_prompt_);AiEvent(Json(ev));pending_ai_prompt_.clear();cb->Success("{}");return true;
  }
  if(cmd=="aiToggle"){NotePopupAnchor(kAnchorAi,d);ToggleAI();cb->Success("{}");return true;}
  if(cmd=="downloadsToggle"){NotePopupAnchor(kAnchorDownloads,d);ToggleDownloads();cb->Success("{}");return true;}
  if(cmd=="downloadsClose"){HideDownloads();cb->Success("{}");return true;}
  if(cmd=="downloadControl"){if(DownloadControl(d->GetInt("id"),d->GetString("action")))cb->Success("{\"accepted\":true}");else cb->Failure(-2,"Загрузка уже завершена или действие недоступно.");return true;}
  // V6.7 — меню щитов. Панель ИИ не открывает и не закрывает UI юзера.
  if(cmd=="shieldsToggle"||cmd=="shieldsClose"||cmd=="shieldsChanged"){
    if(IsAI(b)){cb->Failure(-3,"Shields panel is user-only");return true;}
    if(cmd=="shieldsToggle"){NotePopupAnchor(kAnchorShields,d);ToggleShields();}
    else if(cmd=="shieldsClose")HideShields();
    else PushEventTo(ui_browser_,"{\"type\":\"shieldsChanged\"}");
    cb->Success("{}");return true;
  }
  if((cmd=="aiConfigGet"||cmd=="aiConfigSave"||cmd=="aiTokenReveal"||cmd=="aiModelsList"||cmd=="aiCatalogFetch")&&f->IsMain()&&f->GetURL()=="rooted://app/providers.html"){AiDispatch(this,d,cb);return true;}
  if(cmd=="aiTokenReveal"){cb->Failure(-3,"Saved keys can only be revealed in provider settings");return true;}
  // Voice model management lives in Settings → ИИ-помощник; transcription stays panel-only.
  if((cmd=="aiVoiceStatus"||cmd=="aiVoiceDownload"||cmd=="aiVoiceCancel"||cmd=="aiVoiceRemove")&&f->IsMain()){
    const std::string url=f->GetURL();const std::string page="rooted://app/settings.html";
    if(url.compare(0,page.size(),page)==0&&(url.size()==page.size()||url[page.size()]=='#'||url[page.size()]=='?')){AiDispatch(this,d,cb);return true;}
  }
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
namespace {
// Chromium download_interrupt_reason_values.h (stable numeric values).
std::string DownloadReasonKey(int reason){
  switch(reason){
    case 3:return "disk-full";
    case 2:return "access";
    case 1:case 5:case 6:case 10:case 13:case 15:return "file";
    case 7:case 11:case 12:return "blocked";
    case 14:return "server";  // FILE_HASH_MISMATCH: the file on the server changed
    case 20:case 21:case 22:case 23:case 24:return "network";
    case 34:case 36:return "expired";  // signed short-lived URL (GitHub artifacts)
    case 30:case 31:case 33:case 35:case 37:case 38:case 39:return "server";
    case 41:return "shutdown";
    case 50:return "crash";
    default:return "";
  }
}
// Resume() continues the same item with a Range request; server-side reasons
// need a fresh request from the original address instead (Restart).
bool DownloadReasonResumable(const std::string& key){return key!="expired"&&key!="blocked"&&key!="detached"&&key!="server"&&key!="restart";}
bool DownloadWebUrl(const std::string& url){return url.size()<8192&&(url.rfind("https://",0)==0||url.rfind("http://",0)==0);}
bool DownloadActiveState(const std::string& state){return state=="start"||state=="progress"||state=="paused";}
double DownloadNowMs(){return static_cast<double>(::time(nullptr))*1000.0;}
void CloseKeptDownloadBrowser(CefRefPtr<CefBrowser> browser){if(browser&&browser->IsValid())browser->GetHost()->CloseBrowser(true);}
void ResumeDownloadLater(CefRefPtr<CefDownloadItemCallback> callback){if(callback)callback->Resume();}
void RetryStuckDownload(int id){DownloadClient::Get()->RetryStuck(id);}
LRESULT CALLBACK DownloadKeeperProc(HWND hwnd,UINT msg,WPARAM wparam,LPARAM lparam){return DefWindowProcW(hwnd,msg,wparam,lparam);}
// Last moment bytes moved: the UI shows «Нет ответа» when it is too old.
std::map<int,std::pair<long long,double>> g_download_moved;
std::map<int,std::string> g_download_reasons;
}
DownloadClient* DownloadClient::Get(){static CefRefPtr<DownloadClient>* instance=new CefRefPtr<DownloadClient>(new DownloadClient());return instance->get();}
bool DownloadClient::OnBeforeDownload(CefRefPtr<CefBrowser> browser,CefRefPtr<CefDownloadItem> item,const CefString& name,CefRefPtr<CefBeforeDownloadCallback> cb){
  CEF_REQUIRE_UI_THREAD();const std::string url=item->GetOriginalUrl().ToString();
  // 8.9.10.1 (owner 2026-10-06): after «Пауза»/«Продолжить» or a network change
  // (VPN on/off) Chromium determines the target path again and calls
  // OnBeforeDownload a second time for the SAME item. It used to be taken for a
  // new download: a new row, a new «name (N)» and ids[] re-pointed, so the old
  // row froze on «Нет ответа». A known item keeps its row, path and file.
  if(auto known=ids.find(item->GetId());known!=ids.end()){
    const int id=known->second;auto old=paths.find(id);
    if(old!=paths.end()&&!old->second.empty()){
      if(browser)sources[id]=browser->GetIdentifier();
      g_download_moved[id]={item->GetReceivedBytes(),DownloadNowMs()};
      cb->Continue(old->second,false);return true;
    }
  }
  // «Повторить» from scratch (Restart): same row, same file, no dialog.
  int id=0;std::filesystem::path path;std::error_code ec;
  auto again=restarts_.find(url);
  if(again!=restarts_.end()){id=again->second.id;path=again->second.path;restarts_.erase(again);if(!path.empty())std::filesystem::remove(path,ec);}
  bool ask=false;
  if(path.empty()){
    std::wstring safe=std::filesystem::path(name.ToWString()).filename().wstring();for(auto&c:safe)if(c==L':'||c==L'/'||c==L'\\'||c<L' ')c=L'_';if(safe.empty()||safe==L"."||safe==L"..")safe=L"download";
    std::wstring folder=RootedStorage::Setting("downloadFolder").empty()?DownloadsDir():CefString(RootedStorage::Setting("downloadFolder")).ToWString();std::filesystem::create_directories(folder,ec);path=std::filesystem::path(folder)/safe;std::string collision=RootedStorage::Setting("downloadCollision");if(collision.empty())collision="rename";
    if(collision=="rename"&&std::filesystem::exists(path)){auto stem=path.stem().wstring(),ext=path.extension().wstring();for(int n=1;n<10000;++n){auto candidate=path.parent_path()/(stem+L" ("+std::to_wstring(n)+L")"+ext);if(!std::filesystem::exists(candidate)){path=candidate;break;}}}
    else if(collision=="overwrite"&&std::filesystem::exists(path))std::filesystem::remove(path,ec);
    ask=prompt_next_||RootedStorage::Setting("downloadAsk")=="1"||collision=="ask";prompt_next_=false;
  }
  const bool restarted=id>0;if(!restarted)id=RootedStorage::NextDownloadId();
  ids[item->GetId()]=id;paths[id]=path.wstring();sources[id]=browser?browser->GetIdentifier():0;g_download_moved[id]={0,DownloadNowMs()};
  RootedStorage::UpsertDownload(id,CefString(path.filename().wstring()).ToString(),CefString(path.wstring()).ToString(),"progress",0,item->GetTotalBytes());
  // Incognito: the address stays in memory only (never written to downloads.json).
  RootedShell* owner=browser?RootedShell::ForWindow(::GetAncestor(browser->GetHost()->GetWindowHandle(),GA_ROOT)):nullptr;
  const bool incognito=owner?owner->incognito():(restarted&&origins_.count(id)&&origins_[id].incognito);
  if(DownloadWebUrl(url))origins_[id]={url,browser,incognito};
  RootedStorage::SetDownloadUrl(id,DownloadWebUrl(url)&&!incognito?url:std::string(),restarted);
  auto d=CefDictionaryValue::Create();d->SetString("type","download");d->SetString("state","start");d->SetInt("id",id);d->SetString("name",CefString(path.filename().wstring()));d->SetString("path",CefString(path.wstring()));d->SetDouble("total",static_cast<double>(item->GetTotalBytes()));d->SetDouble("received",0);d->SetInt("percent",-1);d->SetDouble("updated",DownloadNowMs());live[id]=Json(d);states[id]="start";RootedShell::PushDownloadEvent(Json(d));cb->Continue(path.wstring(),ask);return true;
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
  // Interrupted is not final in Chromium: auto-resume after a network change
  // or «Повторить» brings the same item back to progress (cause B).
  const std::string reason=state=="interrupted"?DownloadReasonKey(static_cast<int>(item->GetInterruptReason())):std::string();
  const bool changed=states[id]!=state||(state=="interrupted"&&g_download_reasons[id]!=reason);
  if(state=="interrupted")g_download_reasons[id]=reason;else g_download_reasons.erase(id);
  const bool done=state=="completed"||state=="cancelled";
  if(done||changed)RootedStorage::UpsertDownload(id,file,full8,state,received,total,reason);
  auto& moved=g_download_moved[id];if(moved.first!=received||changed)moved={received,DownloadNowMs()};
  states[id]=state;if(!done)controls[id]=cb;
  auto d=CefDictionaryValue::Create();d->SetString("type","download");d->SetString("state",state);d->SetInt("id",id);
  d->SetInt("percent",item->GetPercentComplete());d->SetDouble("received",static_cast<double>(received));d->SetDouble("total",static_cast<double>(total));
  d->SetDouble("speed",speed);d->SetDouble("remaining",remaining);d->SetString("name",file);d->SetString("path",full8);d->SetDouble("updated",moved.second);
  if(state=="interrupted"){d->SetString("reason",reason);d->SetBool("resumable",CanRetry(id,reason));}
  // Publish the snapshot before dispatch: a listener may immediately request it.
  if(!done)live[id]=Json(d);else Finish(id,item->GetId());
  RootedShell::PushDownloadEvent(Json(d));
  if(done)ReleaseIdle();
}
void DownloadClient::Finish(int id,uint32_t item){
  live.erase(id);controls.erase(id);paths.erase(id);states.erase(id);sources.erase(id);origins_.erase(id);g_download_moved.erase(id);g_download_reasons.erase(id);
  if(item)ids.erase(item);else for(auto it=ids.begin();it!=ids.end();)if(it->second==id)it=ids.erase(it);else ++it;
}
bool DownloadClient::IsActive(int id) const{auto it=states.find(id);return it!=states.end()&&DownloadActiveState(it->second);}
int DownloadClient::ActiveCount() const{int n=0;for(const auto& [id,state]:states)if(DownloadActiveState(state))++n;return n;}
bool DownloadClient::BrowserBusy(int browser_id) const{
  if(browser_id<=0)return false;
  for(const auto& [url,again]:restarts_)if(again.browser_id==browser_id)return true;
  for(const auto& [id,source]:sources){
    if(source!=browser_id)continue;auto state=states.find(id);if(state==states.end())continue;
    if(DownloadActiveState(state->second))return true;
    auto reason=g_download_reasons.find(id);
    if(state->second=="interrupted"&&DownloadReasonResumable(reason==g_download_reasons.end()?std::string():reason->second))return true;
  }
  return false;
}
bool DownloadClient::Keep(CefRefPtr<CefBrowser> browser){
  CEF_REQUIRE_UI_THREAD();
  if(!browser||!browser->IsValid()||!BrowserBusy(browser->GetIdentifier()))return false;
  HWND child=browser->GetHost()->GetWindowHandle();if(!child||!::IsWindow(child))return false;
  if(!keeper_||!::IsWindow(keeper_)){
    WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);wc.lpfnWndProc=DownloadKeeperProc;wc.hInstance=::GetModuleHandleW(nullptr);wc.lpszClassName=L"RootedDownloadKeeper";
    ::RegisterClassExW(&wc);  // ERROR_CLASS_ALREADY_EXISTS on a second keeper is fine
    // Never shown: owns the browsers of closed tabs whose downloads still run.
    keeper_=::CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"RootedDownloadKeeper",L"",WS_POPUP,0,0,0,0,nullptr,nullptr,wc.hInstance,nullptr);
    if(!keeper_)return false;
  }
  ::ShowWindow(child,SW_HIDE);
  if(!::SetParent(child,keeper_))return false;
  browser->GetHost()->SetAudioMuted(true);
  kept_[browser->GetIdentifier()]=browser;
  LOG(INFO)<<"rooted downloads: keeping source browser "<<browser->GetIdentifier();
  return true;
}
void DownloadClient::ReleaseIdle(){
  for(auto it=kept_.begin();it!=kept_.end();){
    if(BrowserBusy(it->first)){++it;continue;}
    CefPostDelayedTask(TID_UI,base::BindOnce(&CloseKeptDownloadBrowser,it->second),300);
    it=kept_.erase(it);
  }
}
void DownloadClient::BrowserGone(int browser_id){
  CEF_REQUIRE_UI_THREAD();kept_.erase(browser_id);
  // CEF stops reporting (and on 144 cancels) a download whose source browser
  // is destroyed. Say so instead of freezing the last progress forever.
  std::vector<int> lost;for(const auto& [id,source]:sources)if(source==browser_id)lost.push_back(id);
  for(const int id:lost){
    auto x=CefParseJSON(live[id],JSON_PARSER_RFC);auto d=x&&x->GetType()==VTYPE_DICTIONARY?x->GetDictionary():CefDictionaryValue::Create();
    const std::string was=states[id];
    if(was=="interrupted"&&!DownloadReasonResumable(g_download_reasons[id])){Finish(id,0);continue;}
    d->SetString("type","download");d->SetInt("id",id);d->SetString("state","interrupted");d->SetString("reason","detached");d->SetBool("resumable",!RootedStorage::DownloadUrl(id).empty());d->SetDouble("speed",0);d->SetDouble("remaining",0);
    RootedStorage::UpsertDownload(id,d->GetString("name").ToString(),d->GetString("path").ToString(),"interrupted",static_cast<long long>(d->GetDouble("received")),static_cast<long long>(d->GetDouble("total")),"detached");
    Finish(id,0);RootedShell::PushDownloadEvent(Json(d));
  }
}
bool DownloadClient::Control(int id,const std::string& action){
  CEF_REQUIRE_UI_THREAD();
  if(action!="cancel"&&action!="pause"&&action!="resume"&&action!="retry")return false;
  auto it=controls.find(id);const bool held=it!=controls.end()&&it->second;
  const std::string state=states.count(id)?states[id]:std::string();
  const std::string reason=g_download_reasons.count(id)?g_download_reasons[id]:std::string();
  // A stored row (expired link, closed tab, previous session) starts again from its address.
  if(action=="retry"&&(!held||(state=="interrupted"&&!DownloadReasonResumable(reason))))return reason!="blocked"&&Restart(id);
  if(!held)return false;
  if(action=="cancel"){it->second->Cancel();return true;}
  if(action=="pause"){if(state!="progress")return false;it->second->Pause();return true;}
  if(state=="interrupted"&&!DownloadReasonResumable(reason))return false;
  if(action=="retry"&&state=="progress"){
    // «Нет ответа»: pause/resume makes Chromium re-read; a dead connection then
    // fails fast and the network auto-resume continues with a Range request.
    it->second->Pause();CefPostDelayedTask(TID_UI,base::BindOnce(&ResumeDownloadLater,it->second),400);return true;
  }
  if(state!="paused"&&state!="interrupted")return false;
  it->second->Resume();
  // Not alive again after a few seconds: the server refuses to continue.
  if(action=="retry")CefPostDelayedTask(TID_UI,base::BindOnce(&RetryStuckDownload,id),6000);
  return true;
}
bool DownloadClient::CanRetry(int id,const std::string& reason) const{
  if(reason=="blocked")return false;if(DownloadReasonResumable(reason)&&controls.count(id))return true;
  auto origin=origins_.find(id);if(origin!=origins_.end())return !origin->second.incognito||(origin->second.browser&&origin->second.browser->IsValid());
  return !RootedStorage::DownloadUrl(id).empty();
}
void DownloadClient::RetryStuck(int id){
  CEF_REQUIRE_UI_THREAD();auto state=states.find(id);
  if(state!=states.end()&&state->second=="interrupted")Restart(id);
}
bool DownloadClient::Restart(int id){
  CEF_REQUIRE_UI_THREAD();
  auto origin=origins_.find(id);const bool known=origin!=origins_.end();
  const std::string url=known?origin->second.url:RootedStorage::DownloadUrl(id);
  if(!DownloadWebUrl(url))return false;
  // Same browser = same request context (incognito stays incognito, cookies for GitHub).
  CefRefPtr<CefBrowser> host=known?origin->second.browser:nullptr;
  if(!host||!host->IsValid()){
    if(known&&origin->second.incognito)return false;
    RootedShell* shell=RootedShell::Primary();host=shell?shell->ActiveBrowser():nullptr;
    if(!host||!host->IsValid())return false;
  }
  for(const auto& [pending,again]:restarts_)if(again.id==id)return true;  // double click
  std::wstring path=paths.count(id)?paths[id]:RootedStorage::DownloadPathW(id);
  const bool incognito=known&&origin->second.incognito;
  auto it=controls.find(id);CefRefPtr<CefDownloadItemCallback> old=it!=controls.end()?it->second:nullptr;
  // Forget the old item first: its «cancelled» update must not touch the row.
  Finish(id,0);if(old)old->Cancel();
  restarts_[url]={id,path,host->GetIdentifier()};
  if(incognito)origins_[id]={url,host,true};  // OnBeforeDownload keeps it private
  LOG(INFO)<<"rooted downloads: restarting "<<id<<" from its original address";
  host->GetHost()->StartDownload(url);return true;
}
bool DownloadClient::Forget(int id){
  CEF_REQUIRE_UI_THREAD();if(IsActive(id))return false;
  for(auto again=restarts_.begin();again!=restarts_.end();)if(again->second.id==id)again=restarts_.erase(again);else ++again;
  auto it=controls.find(id);if(it!=controls.end()&&it->second)it->second->Cancel();  // drops the partial file
  Finish(id,0);ReleaseIdle();return true;
}
std::string DownloadClient::LiveJson(int* count) const{
  auto list=CefListValue::Create();int i=0;
  for(const auto& [id,json]:live){auto x=CefParseJSON(json,JSON_PARSER_RFC);if(x&&x->GetType()==VTYPE_DICTIONARY)list->SetDictionary(i++,x->GetDictionary());}
  if(count)*count=ActiveCount();
  auto v=CefValue::Create();v->SetList(list);return CefWriteJSON(v,JSON_WRITER_DEFAULT);
}
void DownloadClient::Shutdown(){
  CEF_REQUIRE_UI_THREAD();
  // Copies: Cancel()/CloseBrowser() may re-enter OnDownloadUpdated/BrowserGone.
  const auto states_now=states;const auto live_now=live;const auto controls_now=controls;
  auto kept_now=std::move(kept_);kept_.clear();
  live.clear();controls.clear();paths.clear();states.clear();sources.clear();ids.clear();origins_.clear();restarts_.clear();g_download_moved.clear();g_download_reasons.clear();
  for(const auto& [id,state]:states_now){
    if(DownloadActiveState(state)){
      auto json=live_now.find(id);auto x=CefParseJSON(json==live_now.end()?std::string("{}"):json->second,JSON_PARSER_RFC);
      auto d=x&&x->GetType()==VTYPE_DICTIONARY?x->GetDictionary():CefDictionaryValue::Create();
      RootedStorage::UpsertDownload(id,d->GetString("name").ToString(),d->GetString("path").ToString(),"cancelled",static_cast<long long>(d->GetDouble("received")),static_cast<long long>(d->GetDouble("total")));
    }
    auto control=controls_now.find(id);if(control!=controls_now.end()&&control->second)control->second->Cancel();
  }
  for(auto& [browser_id,browser]:kept_now)if(browser&&browser->IsValid())browser->GetHost()->CloseBrowser(true);
}
bool RootedShell::DownloadControl(int id,const std::string& action){return DownloadClient::Get()->Control(id,action);}
std::string RootedShell::AllDownloadsJson(){
  CEF_REQUIRE_UI_THREAD();auto value=CefParseJSON(RootedStorage::DownloadsJson(),JSON_PARSER_RFC);
  auto d=value&&value->GetType()==VTYPE_DICTIONARY?value->GetDictionary():CefDictionaryValue::Create();
  int active=0;auto live=CefParseJSON(DownloadClient::Get()->LiveJson(&active),JSON_PARSER_RFC);
  d->SetList("live",live&&live->GetType()==VTYPE_LIST?live->GetList():CefListValue::Create());d->SetInt("active",active);return Json(d);
}
// downloadRemove / automation downloads.remove: the live registry decides
// whether a row is still active, not the last status written to disk (cause C).
int RootedShell::RemoveDownloadRow(int id,bool delete_file){
  CEF_REQUIRE_UI_THREAD();auto* downloads=DownloadClient::Get();
  if(downloads->IsActive(id))return -1;
  downloads->Forget(id);
  if(!RootedStorage::RemoveDownload(id,delete_file))return 0;
  PushDownloadEvent("{\"type\":\"download\"}");return 1;
}
void RootedShell::ClearDownloadRows(bool delete_files){
  CEF_REQUIRE_UI_THREAD();auto* downloads=DownloadClient::Get();std::vector<int> keep,waiting;
  for(const auto& [id,state]:downloads->states)(DownloadActiveState(state)?keep:waiting).push_back(id);
  for(const int id:waiting)downloads->Forget(id);
  RootedStorage::ClearDownloads(delete_files,keep);PushDownloadEvent("{\"type\":\"download\"}");
}
void RootedShell::DownloadSourceClosed(CefRefPtr<CefBrowser> browser){if(browser)DownloadClient::Get()->BrowserGone(browser->GetIdentifier());}
bool RootedShell::KeepDownloadSource(CefRefPtr<CefBrowser> browser){return DownloadClient::Get()->Keep(browser);}
int RootedShell::ActiveDownloads(){return DownloadClient::Get()->ActiveCount();}
void RootedShell::ShutdownDownloads(){DownloadClient::Get()->Shutdown();}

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
void RootedShell::PromptNextDownload(){DownloadClient::Get()->PromptNext();}
