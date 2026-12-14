#include "omnibox.h"
#include "omnibox_policy.h"
#include "storage.h"
#include "design.h"
#include "desktop_services.h"
#include "osr_surface.h"
#include "include/cef_parser.h"
#include "include/cef_urlrequest.h"
#include <dwmapi.h>
HRGN RootedRoundRegion(int w,int h,int r,int visible_h);  // shell.cc: AI card / popup corners
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>
#include <deque>
#include <memory>
#include <map>
#include <set>

namespace {
using Callback=CefMessageRouterBrowserSide::Callback;
constexpr UINT_PTR kMotionTimer=0x5250;
constexpr char kPage[]="rooted://app/omnibox-popup.html";
struct CacheEntry {std::string key,json;ULONGLONG at;};
// A press inside the suggestion window blurs the omnibox, so the hide request
// and the press race each other. The dismissed model stays resolvable for this
// long, which is far below any human double-click follow-up.
constexpr ULONGLONG kChooseGraceMs=700;
using MotionClock=std::chrono::steady_clock;
// 8.9.10.11 (owner: «прозрачная хуйня» / рывки): the fold used to be driven by
// SetTimer(16) and GetTickCount64, both quantised to the 15.6 ms system tick,
// so frames landed 0/16/31 ms apart and every few frames one was dropped or
// shown twice. The pacer waits for the DWM composition pass (vsync of the
// monitor, 60/144 Hz alike) on its own thread and posts one WM_TIMER
// (kMotionTimer) per frame to the browser window; progress is measured with
// the QPC-backed steady clock. At most one tick is queued at a time, so a busy
// UI thread skips frames instead of piling them up.
struct Pacer {
  std::mutex lock;
  std::condition_variable wake;
  bool active=false,quit=false;
  std::atomic<bool> queued{false};
  HWND owner=nullptr;
  std::thread worker;
  // The window state may die without RootedOmniboxShutdown (process exit):
  // a joinable std::thread must never be destroyed, so stop it here as well.
  ~Pacer(){{std::lock_guard<std::mutex> l(lock);quit=true;active=false;}wake.notify_one();if(worker.joinable())worker.join();}
  void Run(){
    for(;;){
      {std::unique_lock<std::mutex> l(lock);wake.wait(l,[this]{return active||quit;});if(quit)return;}
      const auto before=MotionClock::now();
      if(FAILED(DwmFlush()))Sleep(15);  // composition off (or remote session): ~60 Hz fallback
      // DwmFlush may return at once when nothing is being composed; never spin.
      if(MotionClock::now()-before<std::chrono::milliseconds(3))Sleep(4);
      bool post=false;{std::lock_guard<std::mutex> l(lock);post=active&&!quit;}
      if(post&&!queued.exchange(true)&&!PostMessageW(owner,WM_TIMER,0x5250,0))queued=false;
    }
  }
};
class OmniboxOsr;
struct State {
  RootedShell* shell=nullptr;
  CefRefPtr<CefBrowser> chrome,popup;
  CefRefPtr<CefDictionaryValue> model;
  CefRefPtr<CefURLRequest> network;
  CefRefPtr<Callback> network_callback;
  std::deque<CacheEntry> cache;
  bool closed=false,creating=false,page_ready=false,visible=false,measured=false,opening=false,closing=false;
  int model_id=0,network_id=0,anchor_x=0,anchor_bottom=0,anchor_top=0,anchor_width=320;
  bool up=false;
  std::string page_kind_sent;  // «Фон в области вкладок»: last kind written to the card
  int duration=180,radius=12,motion=180;
  int64_t tab_id=0,pending_tab=0;
  CefRefPtr<CefDictionaryValue> pending;
  int pending_id=0;
  ULONGLONG pending_at=0,gesture_at=0;
  double height=0,from=0,to=0;
  MotionClock::time_point started{};
  bool resizing=false;  // rows added/removed while open: short quiet follow
  std::unique_ptr<Pacer> pacer;
  bool timer_fallback=false;
  rooted::OmniboxBounds bounds;
  HWND host=nullptr;  // owned top-level window: DWM rounds it with anti-aliasing
  bool rounded=false;  // DWM accepted the round-corner preference (Windows 11)
  // 8.9.10.6: what Position() last applied, so a motion tick touches only the region.
  int host_x=-1,host_y=-1,host_w=-1,host_h=-1,child_offset=-1,region_top=-1,region_h=-1;
  // 8.9.10.13 (OSR-PLAN stage 2): off-screen card in an owned layered window
  // (anti-aliased radius + real shadow composed per frame, s2 motion); null =
  // the windowed host above (kill switch osr-omnibox-off or creation failure).
  CefRefPtr<OmniboxOsr> osr;
  bool osr_failed=false;
  RECT osr_out{0,0,0,0};
  int osr_pad=0;
  std::vector<uint32_t> osr_fit;  // 8.9.10.15: frame stretched to the view size (fractional DPI)
  int osr_log=240;                // osr.log budget for the suggestion card (8.9.10.16: every transition)
  bool osr_logged_shown=false;
  // 8.9.10.16 (OWNER-REQUESTS 0а): the window is shown only after a frame of
  // the current view size has been presented into it (never an empty card).
  bool osr_presented=false;
  ULONGLONG osr_want_at=0;        // card wanted but no fitting frame yet (since)
  std::string osr_state;          // last logged show/hide decision
  // 8.9.10.16 (owner request 4): scopes.omnibox.panelMotion {mode:"custom",
  // shader, keyframes, easing, mesh, overflow, duration} — the card's open /
  // close through the native custom-effect engine (RSL, CUSTOM-EFFECTS-PLAN.md).
  std::shared_ptr<const rooted::osr::CustomMotion> fx;
  int fx_ms=0;  // 0 = the s2 timings
  rooted::osr::Image fx_rest,fx_frame;
};
// Reads scopes.omnibox.panelMotion for the next open / close. *duration: -1 =
// no override, 0 = instant ("none" or duration 0), > 0 = ms.
std::shared_ptr<const rooted::osr::CustomMotion> OmniboxCustomEffect(int* duration){
  *duration=-1;
  auto design=RootedDesignDocument();auto scopes=design?design->GetDictionary("scopes"):nullptr;
  auto sc=scopes?scopes->GetDictionary("omnibox"):nullptr;auto pm=sc?sc->GetDictionary("panelMotion"):nullptr;
  if(!pm)return nullptr;
  const auto num=[&](const char* key,double fallback){const auto t=pm->GetType(key);return t==VTYPE_INT?static_cast<double>(pm->GetInt(key)):t==VTYPE_DOUBLE?pm->GetDouble(key):fallback;};
  const double ms=num("duration",-1);
  if(ms>=0)*duration=static_cast<int>(std::lround((std::min)(3000.0,ms)));
  const std::string mode=pm->GetType("mode")==VTYPE_STRING?pm->GetString("mode").ToString():std::string();
  if(mode=="none"){*duration=0;return nullptr;}
  if(mode!="custom")return nullptr;
  const auto str=[&](const char* key){return pm->GetType(key)==VTYPE_STRING?pm->GetString(key).ToString():std::string();};
  auto parsed=std::make_shared<rooted::osr::CustomMotion>();std::string why,warning;
  if(!rooted::osr::ParseCustomEffect(str("keyframes"),str("easing"),str("shader"),num("mesh",8),num("overflow",0),parsed.get(),&why,&warning)){
    RootedOsrLog("omnibox: custom effect unusable ("+why+"), s2 motion");return nullptr;}
  if(!warning.empty())RootedOsrLog("omnibox: "+warning);
  parsed->duration_ms=*duration>0?*duration:280;
  return parsed;
}
void OmniLog(const std::shared_ptr<State>& s,const std::string& line){if(s->osr_log>0){--s->osr_log;RootedOsrLog("omnibox: "+line);}}
bool ComposeOsr(const std::shared_ptr<State>& s);
void TickOsr(const std::shared_ptr<State>& s);
void FrameArrived(const std::shared_ptr<State>& s);
class OmniboxOsr : public RootedOsrSurface {
 public:
  static CefRefPtr<OmniboxOsr> Create(HWND owner,std::weak_ptr<State> state){
    if(!RootedOsrFeature("omnibox")||!owner)return nullptr;
    CefRefPtr<OmniboxOsr> o=new OmniboxOsr(owner,std::move(state));
    if(!o->CreateWindowNow()){RootedOsrLog("omnibox: window failed, windowed fallback");return nullptr;}
    o->SetLogName("omnibox view");  // 8.9.10.16: paints, frames, renderer state
    return o;
  }
  rooted::osr::Image out;
 protected:
  void OnFrame() override{if(auto s=state_.lock())FrameArrived(s);}
  void OnTick() override{if(auto s=state_.lock())TickOsr(s);else SetTicking(false);}
 private:
  OmniboxOsr(HWND owner,std::weak_ptr<State> state):RootedOsrSurface(owner,Options{true,false}),state_(std::move(state)){}
  std::weak_ptr<State> state_;
};
std::map<RootedShell*,std::shared_ptr<State>> states;
// The suggestion card used to be a child HWND clipped by a rounded
// SetWindowRgn: a hard 1-bit edge, so the corners were pixelated (same bug as
// BUGS-r8955 §1 for the downloads popup). Now the CEF view is a child of an
// owned, non-activating top-level host. DWM rounds the host with
// anti-aliasing (Windows 11) and the fold animation resizes only the host,
// which clips the fixed-size view; Chromium's viewport never changes.
LRESULT CALLBACK HostProc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam){
  if(message==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
  // 8.9.10.11: the host has no class brush, so any pixel the CEF child had not
  // painted yet (first frame, region growing ahead of Chromium) stayed
  // undefined - DWM showed it as a transparent / stale silhouette. Fill it with
  // the card surface so an unpainted strip reads as the card itself.
  if(message==WM_ERASEBKGND){
    const unsigned argb=static_cast<unsigned>(RootedThemeSurfaceArgb());
    HBRUSH brush=CreateSolidBrush(RGB((argb>>16)&255,(argb>>8)&255,argb&255));
    RECT rc{};GetClientRect(hwnd,&rc);
    if(brush){FillRect(reinterpret_cast<HDC>(wparam),&rc,brush);DeleteObject(brush);}
    return 1;
  }
  return DefWindowProcW(hwnd,message,wparam,lparam);
}
HWND CreateHost(HWND owner,bool* rounded){
  static ATOM atom=0;
  if(!atom){WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);wc.lpfnWndProc=HostProc;wc.hInstance=GetModuleHandleW(nullptr);wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.lpszClassName=L"RootedOmniboxHost";atom=RegisterClassExW(&wc);if(!atom)return nullptr;}
  HWND host=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"RootedOmniboxHost",L"",WS_POPUP|WS_CLIPCHILDREN,0,0,320,1,owner,nullptr,GetModuleHandleW(nullptr),nullptr);
  const DWORD round=2;  // DWMWA_WINDOW_CORNER_PREFERENCE = DWMWCP_ROUND, ignored before Windows 11
  *rounded=host&&SUCCEEDED(DwmSetWindowAttribute(host,33,&round,sizeof(round)));
  // 8.9.10.11: DWM plays its own show/hide fade for top-level windows; with
  // the region fold on top of it the card appeared as a half-transparent
  // ghost before the rows and lingered after closing. The fold is our
  // animation, so the system transition is switched off (DWMWA_TRANSITIONS_FORCEDISABLED).
  if(host){BOOL off=TRUE;DwmSetWindowAttribute(host,3,&off,sizeof(off));}
  return host;
}
void DestroyHost(const std::shared_ptr<State>& s){if(s->host&&IsWindow(s->host))DestroyWindow(s->host);s->host=nullptr;}
bool OwnerForeground(RootedShell* shell){return GetAncestor(GetForegroundWindow(),GA_ROOTOWNER)==shell->NativeWindow();}
std::shared_ptr<State> Find(RootedShell* shell){auto i=states.find(shell);return i==states.end()?nullptr:i->second;}
std::string Json(CefRefPtr<CefDictionaryValue> d){auto v=CefValue::Create();v->SetDictionary(d);return CefWriteJSON(v,JSON_WRITER_DEFAULT);}
std::string Encode(const std::string& s){std::string out;static const char hex[]="0123456789ABCDEF";for(unsigned char c:s){if(std::isalnum(c)&&c<128)out+=static_cast<char>(c);else{out+='%';out+=hex[c>>4];out+=hex[c&15];}}return out;}
int Number(CefRefPtr<CefDictionaryValue> d,const char* key,int lo,int hi,int fallback=0){double n=d->GetType(key)==VTYPE_INT?d->GetInt(key):d->GetType(key)==VTYPE_DOUBLE?d->GetDouble(key):fallback;return std::isfinite(n)?static_cast<int>(std::clamp(n,static_cast<double>(lo),static_cast<double>(hi))):fallback;}
bool ChromeFocused(const std::shared_ptr<State>& s){if(!s->chrome)return false;HWND child=s->chrome->GetHost()->GetWindowHandle(),focus=GetFocus();return (focus==child||IsChild(child,focus))&&OwnerForeground(s->shell);}
void CancelNetwork(const std::shared_ptr<State>& s){
  ++s->network_id;auto request=s->network;s->network=nullptr;
  auto cb=s->network_callback;s->network_callback=nullptr;
  if(request)request->Cancel();if(cb)cb->Success("{\"items\":[],\"status\":\"cancelled\"}");
}
void Position(const std::shared_ptr<State>& s){
  // 8.9.10.14 (owner: «подсказки не появляются»): the OSR path has no host
  // window, so the old `!s->host` gate returned before anything was shown.
  if(!s->popup||s->closed||(!s->osr&&!s->host))return;
  HWND owner=s->shell->NativeWindow();
  RECT r{};GetClientRect(owner,&r);const int dpi=RootedUiDpi(owner);auto chrome=s->shell->NativeChromeRect();
  const bool up=RootedDesignCurrentGeometry().tabs_position=="bottom";
  s->bounds=up?rooted::PlaceOmniboxAbove(r.right,r.bottom,chrome.x+MulDiv(s->anchor_x,dpi,96),chrome.y+MulDiv(s->anchor_top,dpi,96),MulDiv(s->anchor_width,dpi,96),dpi)
              :rooted::PlaceOmnibox(r.right,r.bottom,chrome.x+MulDiv(s->anchor_x,dpi,96),chrome.y+MulDiv(s->anchor_bottom,dpi,96),MulDiv(s->anchor_width,dpi,96),dpi);
  if(up!=s->up&&s->popup->GetMainFrame()){s->up=up;s->popup->GetMainFrame()->ExecuteJavaScript(up?"document.documentElement.dataset.placement='up'":"delete document.documentElement.dataset.placement","rooted://app/omnibox-popup.html",0);}
  const auto& b=s->bounds;
  if(s->osr){
    // 8.9.10.13: the view keeps the capacity size; only the composed visible
    // part changes per frame (no region, no SetWindowPos during motion).
    const int visible=std::clamp(static_cast<int>(std::lround(s->height)),0,b.height);
    if(s->visible&&s->osr->browser())s->osr->SetHidden(false);
    const bool placeable=!s->shell->IsFullscreen()&&!IsIconic(owner)&&b.width>0&&b.height>0;
    // 8.9.10.15 (owner: «омнибокс так и не появился»): the view used to get its
    // size only after omniboxMeasure, so the page measured its rows in a 1x1
    // CSS px viewport. Now the (still hidden) window and the view take the
    // capacity size as soon as the card is wanted.
    if(placeable&&(s->visible||visible>0)){
      const int pad=static_cast<int>(std::lround(40*s->osr->Scale()));
      POINT origin{b.x,b.y};ClientToScreen(owner,&origin);
      const RECT out{origin.x-pad,origin.y-pad,origin.x+b.width+pad,origin.y+b.height+pad};
      if(!EqualRect(&out,&s->osr_out)){s->osr->SetOutput(out,RECT{pad,pad,pad+b.width,pad+b.height});s->osr_out=out;s->osr_pad=pad;}
    }
    // 8.9.10.16 (OWNER-REQUESTS 0а, osr.log «shown 634x392 frame 0x0»): the
    // window used to be shown even when nothing had been composed into it —
    // the blink. Now: compose first, show only when a frame of the current
    // view size is in the window; every decision is logged with its reason.
    std::string why;
    if(visible>0&&s->measured&&placeable){
      if(ComposeOsr(s))s->osr_presented=true;
      if(s->osr_presented){
        if(!s->osr_logged_shown){s->osr_logged_shown=true;OmniLog(s,"first shown "+std::to_string(b.width)+"x"+std::to_string(b.height)+" frame "+std::to_string(s->osr->frame_w())+"x"+std::to_string(s->osr->frame_h()));}
        s->osr_want_at=0;
        s->osr->ShowWindowNow(true,"card");
        why="show";
      }else{
        // Wanted, but no fitting frame yet: ask again after ~100 ms (the
        // surface watchdog also re-asks after 8 begin frames).
        const ULONGLONG now=GetTickCount64();
        if(!s->osr_want_at)s->osr_want_at=now;
        else if(now-s->osr_want_at>100){s->osr_want_at=now;OmniLog(s,"no fitting frame in 100 ms, repaint "+s->osr->Counters());s->osr->Repaint("omnibox wait");}
        why="wait frame";
      }
    }else{
      why=!placeable?"hide: not placeable":visible<=0?(s->visible?"hide: height 0 (opening)":"hide: closed"):"hide: not measured";
      s->osr->ShowWindowNow(false,why.c_str());
      s->osr_presented=false;s->osr_want_at=0;
      if(!s->visible&&s->height<=0.5&&s->osr->browser())s->osr->SetHidden(true);
    }
    if(why!=s->osr_state){s->osr_state=why;OmniLog(s,why+" h="+std::to_string(visible)+" visible="+std::to_string(s->visible?1:0)+" measured="+std::to_string(s->measured?1:0));}
    return;
  }
  HWND child=s->popup->GetHost()->GetWindowHandle();
  // Capacity stays fixed while opening/closing/re-ranking. Only the host
  // window height changes on each tick: no Chromium viewport resize and no
  // gray backing trail. Opening upwards reveals from the bottom edge (next to
  // the address field), so the view is shifted up inside the host.
  // 8.9.10.6 (owner: «лагающая анимация»): the host used to be resized and
  // moved on every 16 ms tick, so DWM re-composed a top-level window and the
  // CEF view was shifted inside it each frame. Now, like the menu / downloads
  // popups, the host is sized once per motion (the larger of start and end)
  // and only a window region grows / shrinks; the rows stay still. At rest the
  // region is removed and the host is exactly the visible card, so Windows 11
  // rounds it with anti-aliasing again (the region uses the same radius).
  const int visible=std::clamp(static_cast<int>(std::lround(s->height)),0,b.height);
  const bool moving=std::abs(s->height-s->to)>0.5;
  int host_h=moving?std::clamp(static_cast<int>(std::lround((std::max)(s->from,s->to))),1,b.height):visible;
  host_h=(std::max)(host_h,visible);
  const int offset=s->up?b.height-host_h:0;
  if(s->child_offset!=offset||s->host_w!=b.width){SetWindowPos(child,nullptr,0,-offset,b.width,b.height,SWP_NOACTIVATE|SWP_NOZORDER);s->child_offset=offset;}
  if(visible>0&&s->measured&&!s->shell->IsFullscreen()&&!IsIconic(owner)){
    POINT origin{b.x,b.y+offset};ClientToScreen(owner,&origin);
    ShowWindow(child,SW_SHOWNOACTIVATE);
    const int top=moving&&s->up?host_h-visible:0,rh=moving?visible:-1;
    if(s->region_top!=top||s->region_h!=rh){
      if(!moving){if(SetWindowRgn(s->host,nullptr,TRUE)){s->region_top=top;s->region_h=rh;}}
      else{
        const int radius=s->rounded?MulDiv(8,dpi,96):0;
        HRGN region=radius>0?RootedRoundRegion(b.width,visible,radius,visible):CreateRectRgn(0,0,b.width,visible);
        if(region){if(top)OffsetRgn(region,0,top);if(SetWindowRgn(s->host,region,TRUE)){s->region_top=top;s->region_h=rh;}else DeleteObject(region);}
      }
    }
    if(s->host_x!=origin.x||s->host_y!=origin.y||s->host_w!=b.width||s->host_h!=host_h||!IsWindowVisible(s->host)){
      SetWindowPos(s->host,HWND_TOP,origin.x,origin.y,b.width,host_h,SWP_NOACTIVATE|SWP_SHOWWINDOW);
      s->host_x=origin.x;s->host_y=origin.y;s->host_w=b.width;s->host_h=host_h;
    }
  }else{
    // A pick by mouse may have activated the host; hand activation back to
    // the browser window before the host disappears.
    if(GetActiveWindow()==s->host&&IsWindowVisible(owner))SetActiveWindow(owner);
    ShowWindow(s->host,SW_HIDE);
    s->host_x=s->host_y=s->host_w=s->host_h=-1;
  }
}
bool StartMotion(const std::shared_ptr<State>& s){
  if(s->osr){s->osr->SetTicking(true);return true;}  // 8.9.10.13: the surface's vsync tick
  HWND owner=s->shell->NativeWindow();
  if(!s->pacer&&!s->timer_fallback){
    auto p=std::make_unique<Pacer>();p->owner=owner;
    try{p->worker=std::thread([raw=p.get()]{raw->Run();});s->pacer=std::move(p);}catch(...){s->timer_fallback=true;}
  }
  if(s->pacer){{std::lock_guard<std::mutex> l(s->pacer->lock);s->pacer->active=true;}s->pacer->wake.notify_one();return true;}
  return SetTimer(owner,kMotionTimer,16,nullptr)!=0;
}
void StopMotion(const std::shared_ptr<State>& s){
  if(s->osr)s->osr->SetTicking(false);
  if(s->pacer){std::lock_guard<std::mutex> l(s->pacer->lock);s->pacer->active=false;}
}
void QuitPacer(const std::shared_ptr<State>& s){
  s->pacer.reset();  // ~Pacer wakes and joins the worker
}
double MotionProgress(const std::shared_ptr<State>& s){
  const double ms=std::chrono::duration<double,std::milli>(MotionClock::now()-s->started).count();
  return ms/static_cast<double>(std::max(1,s->motion));
}
void Animate(const std::shared_ptr<State>& s,double target,bool immediate=false){
  // Opening unfolds a little slower than closing folds: same CSS duration, two
  // curves (see OmniboxMotionDuration / OmniboxEaseDirected).
  // Typing that adds or drops rows while the card is open is a resize, not an
  // entrance: shorter and softer, so the list follows the text without lag.
  s->resizing=s->height>0.5&&target>0.5;
  s->opening=target>s->height;if(s->opening)s->closing=false;
  s->motion=s->resizing?rooted::OmniboxResizeDuration(s->duration):rooted::OmniboxMotionDuration(s->duration,s->opening);
  // 8.9.10.13: omnibox demo s2 — open 180 outSoft, close 120 inSoft, resize 120.
  if(s->osr)s->motion=s->resizing?rooted::osr::kOmniboxResizeMs:s->opening?rooted::osr::kOmniboxOpenMs:rooted::osr::kOmniboxCloseMs;
  // 8.9.10.16: scopes.omnibox.panelMotion (custom effect / duration / none) for an entrance or exit.
  if(s->osr&&!s->resizing){
    int ms=-1;s->fx=OmniboxCustomEffect(&ms);s->fx_ms=ms;
    if(s->fx)s->motion=ms>0?ms:280;else if(ms>=0)s->motion=ms;
  }
  s->from=s->height;s->to=target;s->started=MotionClock::now();
  BOOL system_motion=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&system_motion,0);
  if(immediate||!system_motion||RootedStorage::Setting("motion")=="none"||s->motion==0||std::abs(target-s->height)<0.5||!StartMotion(s)){
    // from=target too: a frame the pacer had already queued must not replay the old motion.
    s->height=target;s->from=target;if(s->height<=0.5)s->closing=false;KillTimer(s->shell->NativeWindow(),kMotionTimer);StopMotion(s);
  }
  Position(s);
}
void Hide(const std::shared_ptr<State>& s,bool immediate){
  // Фокус, ушедший в веб-контент, приходил сюда вторым — уже мгновенным — hide
  // и обрывал начатый fold на первом же кадре (BUGS-after-r8946 §3).
  if(immediate&&s->closing&&!s->visible&&s->height>0.5&&!s->shell->IsFullscreen())immediate=false;
  if(s->osr&&(s->visible||s->height>0.5))OmniLog(s,std::string("hide request")+(immediate?" (immediate)":"")+" h="+std::to_string(static_cast<int>(s->height)));
  const int dismissed=s->model_id;
  // Hand the rows to the grace slot before dropping them: a pointer press that
  // caused this hide is still on its way from the suggestion window.
  if(s->visible&&s->model){s->pending=s->model;s->pending_id=dismissed;s->pending_tab=s->tab_id;s->pending_at=GetTickCount64();}
  s->visible=false;s->model=nullptr;++s->model_id;CancelNetwork(s);
  // The card fades its rows out over exactly the window the native clip uses,
  // so a lost focus reads as one fold instead of a page that blinks away.
  const int fold=immediate?0:s->osr?rooted::osr::kOmniboxCloseMs:rooted::OmniboxMotionDuration(s->duration,false);
  s->closing=fold>0&&s->height>0.5;
  if(s->popup&&fold>0&&s->height>0.5)
    s->shell->PushEventTo(s->popup,"{\"type\":\"omniboxClosing\",\"duration\":"+std::to_string(fold)+"}");
  Animate(s,0,immediate);
  // Keep the painted rows while clipping shut; clearing now would flash an
  // empty card during the closing animation. Immediate hides clear at once.
  if(s->popup&&s->height==0)s->shell->PushEventTo(s->popup,"{\"type\":\"omniboxHidden\"}");
  s->shell->ChromeEvent("{\"type\":\"omniboxDismiss\",\"model\":"+std::to_string(dismissed)+"}");
}
void DeliverModel(const std::shared_ptr<State>& s){if(s->page_ready&&s->visible&&s->model)s->shell->PushEventTo(s->popup,Json(s->model));}
class PopupClient : public CefClient,public CefLifeSpanHandler,public CefFocusHandler {
 public:
  explicit PopupClient(std::shared_ptr<State> s):s_(std::move(s)),osr_(s_->osr){}
  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler()override{return this;}
  CefRefPtr<CefFocusHandler> GetFocusHandler()override{return this;}
  CefRefPtr<CefRenderHandler> GetRenderHandler()override{return osr_.get();}
  CefRefPtr<CefDisplayHandler> GetDisplayHandler()override{return osr_.get();}
  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler()override{return osr_.get();}
  CefRefPtr<CefRequestHandler> GetRequestHandler()override{return osr_.get();}  // 8.9.10.16
  ROOTED_UI_NO_NATIVE_POPUPS(s_->shell)
  bool OnSetFocus(CefRefPtr<CefBrowser>,FocusSource)override{return true;}
  void OnAfterCreated(CefRefPtr<CefBrowser> b)override{
    s_->creating=false;s_->popup=b;if(s_->closed){b->GetHost()->CloseBrowser(true);return;}RootedApplyUiZoom(b);
    if(osr_)osr_->Attach(b);else ShowWindow(b->GetHost()->GetWindowHandle(),SW_HIDE);
    Position(s_);
  }
  bool DoClose(CefRefPtr<CefBrowser> b)override{
    if(osr_)return false;  // windowless: no child HWND
    CefPostTask(TID_UI,base::BindOnce([](CefRefPtr<CefBrowser> browser){if(browser&&browser->IsValid()){HWND child=browser->GetHost()->GetWindowHandle();if(child&&IsWindow(child)&&(GetWindowLongPtrW(child,GWL_STYLE)&WS_CHILD))DestroyWindow(child);}},b));return true;
  }
  void OnBeforeClose(CefRefPtr<CefBrowser> b)override{s_->shell->BeforeAuxiliaryClose(b);s_->popup=nullptr;s_->page_ready=false;if(osr_){osr_->Detach();if(s_->osr==osr_)s_->osr=nullptr;s_->osr_out=RECT{0,0,0,0};}DestroyHost(s_);RootedShell::NoteBrowserClosed();}
  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> b,CefRefPtr<CefFrame> f,CefProcessId p,CefRefPtr<CefProcessMessage> m)override{return s_->shell->HandleUiMessage(b,f,p,m);}
 private:
  std::shared_ptr<State> s_;
  CefRefPtr<OmniboxOsr> osr_;
  IMPLEMENT_REFCOUNTING(PopupClient);
};
void EnsurePopup(const std::shared_ptr<State>& s){
  if(s->popup||s->creating||s->closed)return;s->creating=true;
  // 8.9.10.19 (owner after 8.9.10.18: OSR suggestions still lag) — the
  // suggestion card is back on the windowed host of 8.9.10.12 (DWM-paced fold,
  // child CEF browser). Only the omnibox: menu/popups/AI/session stay on OSR.
  // OmniboxOsr is kept for a later attempt but is never created now.
  s->osr_failed=true;
  if(s->osr){
    // 8.9.10.13 (OSR-PLAN stage 2): windowless view, transparent outside the card.
    CefWindowInfo wi;wi.SetAsWindowless(s->osr->hwnd());wi.external_begin_frame_enabled=true;wi.runtime_style=CEF_RUNTIME_STYLE_ALLOY;
    CefBrowserSettings bs;bs.background_color=CefColorSetARGB(0,0,0,0);bs.windowless_frame_rate=s->osr->FrameRate();
    if(CefBrowserHost::CreateBrowser(wi,new PopupClient(s),kPage,bs,nullptr,nullptr)){RootedShell::NoteBrowserCreated();return;}
    RootedOsrLog("omnibox: CreateBrowser failed, windowed fallback");
    s->osr->Detach();s->osr=nullptr;s->osr_failed=true;
  }
  if(!s->host)s->host=CreateHost(s->shell->NativeWindow(),&s->rounded);
  if(!s->host){s->creating=false;s->visible=false;s->shell->ChromeEvent("{\"type\":\"omniboxUnavailable\"}");return;}
  CefWindowInfo wi;wi.SetAsChild(s->host,CefRect(0,0,320,540));wi.runtime_style=CEF_RUNTIME_STYLE_ALLOY;wi.style&=~WS_VISIBLE;
  CefBrowserSettings bs;bs.background_color=RootedThemeSurfaceArgb();
  if(CefBrowserHost::CreateBrowser(wi,new PopupClient(s),kPage,bs,nullptr,nullptr))RootedShell::NoteBrowserCreated();
  else{s->creating=false;s->visible=false;DestroyHost(s);s->shell->ChromeEvent("{\"type\":\"omniboxUnavailable\"}");}
}
std::string ParseSuggestions(const std::string& body){
  auto value=CefParseJSON(body,JSON_PARSER_RFC);auto result=CefDictionaryValue::Create();auto items=CefListValue::Create();
  auto list=value&&value->GetType()==VTYPE_LIST?value->GetList():nullptr;
  if(list&&list->GetSize()>1&&list->GetType(1)==VTYPE_LIST)list=list->GetList(1);
  std::set<std::string> seen;size_t n=0;
  for(size_t i=0;list&&i<list->GetSize()&&i<32&&n<12;i++){
    std::string text;if(list->GetType(i)==VTYPE_STRING)text=list->GetString(i);else if(list->GetType(i)==VTYPE_DICTIONARY){auto d=list->GetDictionary(i);if(d)text=d->GetString("phrase");}
    if(text.empty()||text.size()>960||text.find_first_of("\r\n\t")!=std::string::npos||!seen.insert(text).second)continue;
    items->SetString(n++,text);
  }
  result->SetList("items",items);result->SetString("status",n?"ok":"empty");return Json(result);
}
class SuggestClient : public CefURLRequestClient {
 public:
  SuggestClient(std::weak_ptr<State> s,int id,std::string key):s_(std::move(s)),id_(id),key_(std::move(key)){}
  void OnRequestComplete(CefRefPtr<CefURLRequest> request)override{
    auto s=s_.lock();if(!s||s->closed||id_!=s->network_id)return;
    auto cb=s->network_callback;s->network_callback=nullptr;s->network=nullptr;
    auto response=request->GetResponse();
    std::string json="{\"items\":[],\"status\":\"unavailable\"}";
    if(!too_large_&&request->GetRequestStatus()==UR_SUCCESS&&response&&response->GetStatus()==200){json=ParseSuggestions(body_);s->cache.push_front({key_,json,GetTickCount64()});while(s->cache.size()>64)s->cache.pop_back();}
    if(cb)cb->Success(json);
  }
  void OnUploadProgress(CefRefPtr<CefURLRequest>,int64_t,int64_t)override{}
  void OnDownloadProgress(CefRefPtr<CefURLRequest>,int64_t,int64_t)override{}
  void OnDownloadData(CefRefPtr<CefURLRequest> r,const void* data,size_t size)override{if(size>65536-body_.size()){too_large_=true;r->Cancel();return;}body_.append(static_cast<const char*>(data),size);}
  bool GetAuthCredentials(bool,const CefString&,int,const CefString&,const CefString&,CefRefPtr<CefAuthCallback>)override{return false;}
 private:
  std::weak_ptr<State> s_;int id_;std::string key_,body_;bool too_large_=false;
  IMPLEMENT_REFCOUNTING(SuggestClient);
};
void Timeout(std::shared_ptr<State> s,int id){if(!s->closed&&s->network_id==id&&s->network_callback)CancelNetwork(s);}
void Remote(const std::shared_ptr<State>& s,CefRefPtr<CefDictionaryValue> d,CefRefPtr<Callback> cb){
  CancelNetwork(s);const std::string q=d->GetString("text"),engine=RootedStorage::Setting("search");
  if(!ChromeFocused(s)||!rooted::OmniboxSuggestionsEnabled(RootedStorage::Setting("searchSuggestions"))||!rooted::OmniboxRemoteAllowed(q)){cb->Success("{\"items\":[],\"status\":\"local\"}");return;}
  const bool fallback=d->GetBool("fallback");
  const std::string base=fallback?rooted::OmniboxSuggestFallbackEndpoint(engine):rooted::OmniboxSuggestEndpoint(engine);
  if(base.empty()){cb->Success("{\"items\":[],\"status\":\"unsupported\"}");return;}
  const std::string key=engine+(fallback?"\nfallback\n":"\n")+q;const auto now=GetTickCount64();
  for(const auto& entry:s->cache)if(entry.key==key&&now-entry.at<300000){cb->Success(entry.json);return;}
  auto request=CefRequest::Create();request->SetURL(base+Encode(q));request->SetMethod("GET");
  // ALLOW_STORED_CREDENTIALS is deliberately absent: no cookies or auth. Do not
  // follow redirects or retry: completions must never become a tracking channel.
  request->SetFlags(UR_FLAG_DISABLE_CACHE|UR_FLAG_STOP_ON_REDIRECT|UR_FLAG_NO_RETRY_ON_5XX);
  s->network_callback=cb;const int id=s->network_id;
  s->network=CefURLRequest::Create(request,new SuggestClient(s,id,key),nullptr);
  if(!s->network){s->network_callback=nullptr;cb->Success("{\"items\":[],\"status\":\"unavailable\"}");return;}
  CefPostDelayedTask(TID_UI,base::BindOnce(&Timeout,s,id),1800);
}
}

namespace {
void FrameArrived(const std::shared_ptr<State>& s){
  // 8.9.10.16: a frame that fits while the card is wanted shows it at once.
  if(!s->osr)return;
  if(!s->osr->WindowShown()&&s->height>0.5&&s->measured){Position(s);return;}
  ComposeOsr(s);
}
bool ComposeOsr(const std::shared_ptr<State>& s){
  auto o=s->osr;if(!o||(!o->WindowShown()&&s->height<=0.5))return false;
  const auto& f=o->frame();const int w=o->frame_w(),h=o->frame_h();
  if(f.empty()||w<=0||h<=0)return false;
  const RECT out=o->output();const int pad=s->osr_pad,vw=out.right-out.left-2*pad,vh=out.bottom-out.top-2*pad;
  if(pad<0||vw<=0||vh<=0)return false;
  // 8.9.10.15: at a fractional DPI Chromium paints ceil(css * scale) px, one or
  // two more than the view. The old exact-size test rejected every such frame,
  // so the card was never presented. Frames of the old view size still wait.
  if(std::abs(w-vw)>3||std::abs(h-vh)>3){OmniLog(s,"waiting: frame "+std::to_string(w)+"x"+std::to_string(h)+" view "+std::to_string(vw)+"x"+std::to_string(vh));return false;}
  const uint32_t* src=f.data();int stride=w;
  if(w!=vw||h!=vh){
    s->osr_fit.resize(static_cast<size_t>(vw)*vh);
    for(int y=0;y<vh;++y){const uint32_t* row=f.data()+static_cast<size_t>((std::min)(y,h-1))*w;uint32_t* dst=s->osr_fit.data()+static_cast<size_t>(y)*vw;for(int x=0;x<vw;++x)dst[x]=row[(std::min)(x,w-1)];}
    src=s->osr_fit.data();stride=vw;
  }
  const double full=s->resizing?s->height:(std::max)({s->from,s->to,s->height});
  if(s->fx&&!s->resizing&&full>0.5&&std::abs(s->from-s->to)>0.5){
    // 8.9.10.16: custom effect — the card at rest (full height) through the
    // native engine; u = share of the travel done (the s2 curve).
    rooted::osr::ComposeOmnibox(src,vw,vh,stride,o->Scale(),full,full,s->up,pad,static_cast<uint32_t>(RootedThemeSurfaceArgb()),s->fx_rest);
    rooted::osr::Source snap;snap.Set(s->fx_rest);
    rooted::osr::Scene sc;
    sc.R=rooted::osr::Rect{0,0,static_cast<double>(s->fx_rest.w),static_cast<double>(s->fx_rest.h)};
    sc.inner=rooted::osr::Rect{static_cast<double>(pad),s->up?pad+vh-full:static_cast<double>(pad),static_cast<double>(vw),full};
    const double bar=30*o->Scale();
    sc.A=rooted::osr::Rect{sc.inner.x,s->up?sc.inner.bottom():sc.inner.y-bar,sc.inner.w,bar};
    sc.dir=s->up?rooted::osr::Dir::kUp:rooted::osr::Dir::kDown;sc.scale=o->Scale();sc.scrim=0;sc.custom=s->fx.get();
    sc.accent=0xFF000000u|static_cast<uint32_t>(RootedThemeSurfaceArgb());
    o->out.Resize(s->fx_rest.w,s->fx_rest.h);
    rooted::osr::Render(rooted::osr::Effect::kCustom,false,snap,sc,std::clamp(s->height/full,0.0,1.0),o->out);
    o->SetHitRect(s->up?RECT{pad,pad+vh-static_cast<int>(full),pad+vw,pad+vh}:RECT{pad,pad,pad+vw,pad+static_cast<int>(full)});
    o->Present(o->out);
    return true;
  }
  rooted::osr::ComposeOmnibox(src,vw,vh,stride,o->Scale(),s->height,full,s->up,pad,static_cast<uint32_t>(RootedThemeSurfaceArgb()),o->out);
  const int visible=std::clamp(static_cast<int>(std::lround(s->height)),0,vh);
  o->SetHitRect(s->up?RECT{pad,pad+vh-visible,pad+vw,pad+vh}:RECT{pad,pad,pad+vw,pad+visible});
  o->Present(o->out);
  return true;
}
void TickOsr(const std::shared_ptr<State>& s){if(s->shell&&!s->closed)RootedOmniboxTick(s->shell);else if(s->osr)s->osr->SetTicking(false);}
}
bool RootedOmniboxQuery(RootedShell* shell,CefRefPtr<CefBrowser> browser,CefRefPtr<CefFrame> frame,CefRefPtr<CefDictionaryValue> d,CefRefPtr<Callback> cb){
  CEF_REQUIRE_UI_THREAD();const std::string command=d->GetString("cmd");
  const bool chrome=shell->IsChrome(browser)&&frame&&frame->IsMain()&&frame->GetURL()=="rooted://app/index.html";
  auto s=Find(shell);const bool popup=s&&s->popup&&browser->IsSame(s->popup)&&frame&&frame->IsMain()&&frame->GetURL()==kPage;
  if(!chrome&&!popup){cb->Failure(-3,"Omnibox surface only");return true;}
  if(!s){s=std::make_shared<State>();s->shell=shell;s->chrome=browser;states[shell]=s;}
  if(s->closed){cb->Failure(-2,"Window closed");return true;}
  if(popup){
    if(command=="omniboxReady"){s->page_ready=true;if(s->osr)OmniLog(s,"page ready");
      // The card follows the window corners: DWM-rounded on Windows 11, square before.
      if(s->osr&&frame)frame->ExecuteJavaScript("document.documentElement.dataset.osr='1';document.documentElement.dataset.windowRound='1'",kPage,0);
      else if(s->rounded&&frame)frame->ExecuteJavaScript("document.documentElement.dataset.windowRound='1'",kPage,0);
      s->page_kind_sent.clear();RootedOmniboxPageKind(shell,shell->ActivePageKind());
      DeliverModel(s);}
    else if(command=="omniboxMeasure"){
      if(s->visible&&d->GetInt("model")==s->model_id){
        s->duration=Number(d,"duration",0,1500,180);s->radius=Number(d,"radius",0,80,12);
        if(s->osr)OmniLog(s,std::string(s->measured?"measure":"first measure")+" h="+std::to_string(Number(d,"height",1,392,1))+" "+s->osr->Counters());
        s->measured=true;Position(s);
        const int target=std::min(s->bounds.height,MulDiv(Number(d,"height",1,392,1),RootedUiDpi(shell->NativeWindow()),96));
        if(std::abs(s->to-target)>0.5)Animate(s,target);
      }
    }else if(command=="omniboxChoose"||command=="omniboxHover"){
      const int index=d->GetInt("index"),wanted=d->GetInt("model");
      const bool live=s->visible&&wanted==s->model_id;
      // Only a choose may use the grace slot; hovering a closing card is noise.
      const bool graced=!live&&command=="omniboxChoose"&&s->pending&&wanted==s->pending_id&&GetTickCount64()-s->pending_at<=kChooseGraceMs;
      auto model=live?s->model:(graced?s->pending:nullptr);
      auto rows=model?model->GetList("rows"):nullptr;
      if(!rows||(live?s->tab_id:s->pending_tab)!=shell->ActiveId()||index<0||static_cast<size_t>(index)>=rows->GetSize()||!OwnerForeground(shell)){cb->Success("{}");return true;}
      if(graced)s->pending=nullptr;
      // A pointer pick is an explicit gesture: remember it so the AI request
      // that follows the click-induced blur is still accepted.
      if(command=="omniboxChoose")s->gesture_at=GetTickCount64();
      auto e=CefDictionaryValue::Create();e->SetString("type",command=="omniboxChoose"?"omniboxChoose":"omniboxHover");e->SetInt("model",wanted);e->SetInt("index",index);e->SetBool("newTab",d->GetBool("newTab"));shell->ChromeEvent(Json(e));
    }else{cb->Failure(-3,"Read-only suggestion surface");return true;}
    cb->Success("{}");return true;
  }
  if(command=="omniboxSources"){
    auto v=CefParseJSON(RootedStorage::OmniboxSourcesJson(),JSON_PARSER_RFC);auto out=v->GetDictionary();
    out->SetString("engine",RootedStorage::Setting("search"));out->SetBool("online",rooted::OmniboxSuggestionsEnabled(RootedStorage::Setting("searchSuggestions")));
    cb->Success(Json(out));
    // 8.9.10.11: the omnibox asks for its sources when it gets focus, before
    // the first keystroke. Creating the suggestion view now means the very
    // first card is already loaded and painted instead of opening empty.
    EnsurePopup(s);
    return true;
  }
  if(command=="omniboxRemote"){Remote(s,d,cb);return true;}
  if(command=="omniboxCancel"){CancelNetwork(s);cb->Success("{}");return true;}
  if(command=="omniboxHide"){Hide(s,d->GetBool("immediate"));cb->Success("{}");return true;}
  if(command=="omniboxPresent"){
    auto rows=d->GetList("rows");
    if(!ChromeFocused(s)||shell->IsFullscreen()||!rows||!rows->GetSize()||rows->GetSize()>12||Json(d).size()>65536){
      // 8.9.10.16: every refusal with its reason (OWNER-REQUESTS 0а (а)).
      if(s->osr)OmniLog(s,std::string("present refused: ")+(!ChromeFocused(s)?"address field not focused":shell->IsFullscreen()?"fullscreen":(!rows||!rows->GetSize())?"no rows":"too large"));
      cb->Success("{\"shown\":false}");return true;}
    s->anchor_x=Number(d,"x",-10000,10000);s->anchor_bottom=Number(d,"bottom",0,10000);s->anchor_top=Number(d,"top",0,10000,s->anchor_bottom);s->anchor_width=Number(d,"width",1,10000,320);
    s->tab_id=shell->ActiveId();s->model_id=d->GetInt("model");s->model=d->Copy(false);s->model->SetString("type","omniboxModel");s->visible=true;
    shell->HideMenu();shell->HideDownloads();shell->HideShields();
    if(s->osr)OmniLog(s,std::string("present model=")+std::to_string(s->model_id)+" rows="+std::to_string(rows->GetSize())+(s->popup?"":" (view not created yet)")+(s->page_ready?"":" (page not ready)"));
    EnsurePopup(s);Position(s);DeliverModel(s);cb->Success("{\"shown\":true}");return true;
  }
  if(command=="omniboxAsk"){
    const std::string text=d->GetString("text"),id=d->GetString("requestId");
    const bool foreground=OwnerForeground(shell);
    const unsigned long long since=s->gesture_at?static_cast<unsigned long long>(GetTickCount64()-s->gesture_at):~0ull;
    const bool allowed=rooted::OmniboxAskAllowed(ChromeFocused(s),foreground,since,kChooseGraceMs);
    s->gesture_at=0;
    if(text.empty()||text.size()>16000||id.empty()||id.size()>100||!allowed){cb->Failure(-2,"Invalid AI request");return true;}
    Hide(s,true);if(!shell->AskFromOmnibox(text,id)){cb->Failure(-2,"Could not open assistant");return true;}cb->Success("{\"accepted\":true}");return true;
  }
  cb->Failure(-2,"Unknown omnibox command");return true;
}
void RootedOmniboxHide(RootedShell* shell,bool immediate){auto s=Find(shell);if(s&&!s->closed&&(s->visible||s->height>0||s->network))Hide(s,immediate);}
void RootedOmniboxLayout(RootedShell* shell){auto s=Find(shell);if(!s||s->closed)return;if(shell->IsFullscreen()){RootedOmniboxHide(shell);return;}if(s->visible||s->height>0)Position(s);}
void RootedOmniboxTick(RootedShell* shell){auto s=Find(shell);if(!s||s->closed)return;if(s->pacer)s->pacer->queued=false;
  if(std::abs(s->height-s->to)<0.01&&std::abs(s->from-s->to)<0.01){KillTimer(shell->NativeWindow(),kMotionTimer);StopMotion(s);return;}
  const double t=MotionProgress(s);
  const double k=s->osr?(s->to>s->from?rooted::osr::OmniboxOpenEase(t):rooted::osr::OmniboxCloseEase(t))
                      :(s->resizing?rooted::OmniboxEaseResize(t):rooted::OmniboxEaseDirected(t,s->opening));
  s->height=s->from+(s->to-s->from)*k;
  if(t>=1){s->height=s->to;s->from=s->to;s->closing=false;KillTimer(shell->NativeWindow(),kMotionTimer);StopMotion(s);if(s->height==0&&s->popup)shell->PushEventTo(s->popup,"{\"type\":\"omniboxHidden\"}");}Position(s);}
void RootedOmniboxShutdown(RootedShell* shell){auto s=Find(shell);if(!s)return;s->closed=true;KillTimer(shell->NativeWindow(),kMotionTimer);QuitPacer(s);CancelNetwork(s);s->cache.clear();if(s->popup)s->popup->GetHost()->CloseBrowser(true);else{DestroyHost(s);if(s->osr){s->osr->Detach();s->osr=nullptr;}}states.erase(shell);}
void RootedOmniboxPageKind(RootedShell* shell,const std::string& kind){
  auto s=Find(shell);if(!s||s->closed||!s->popup||!s->page_ready||!s->popup->GetMainFrame()||s->page_kind_sent==kind)return;
  s->page_kind_sent=kind;
  s->popup->GetMainFrame()->ExecuteJavaScript("try{document.documentElement.dataset.rootedPageKind='"+kind+"'}catch(e){}",kPage,0);
}
void RootedOmniboxSettingsChanged(RootedShell* shell,const std::string& e){auto s=Find(shell);if(!s)return;CancelNetwork(s);s->cache.clear();if(s->popup)shell->PushEventTo(s->popup,e);}
