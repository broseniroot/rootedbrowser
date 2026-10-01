#include "tab_drag.h"
#include "shell.h"
#include "desktop_services.h"
#include "design.h"
#include <algorithm>
#include <memory>
#include <climits>

namespace {
constexpr UINT_PTR kPoll = 1;
struct Drag {
  RootedShell* shell = nullptr;
  HWND owner = nullptr, ghost = nullptr;
  int64_t id = 0;
  int width = 180, height = 32, grabX = 30, grabY = 16;
  POINT last{LONG_MIN,LONG_MIN};
  bool finished = false;
  std::wstring title;
  HFONT font = nullptr;
  ~Drag(){if(font)DeleteObject(font);}
  bool Alive() const {return IsWindow(owner)&&RootedShell::ForWindow(owner)==shell;}
  void Send(const std::string& event) {
    if(Alive())shell->ChromeEvent(event);
  }
};
std::shared_ptr<Drag> active;
void Finish(bool cancelled) {
  auto d=active;if(!d||d->finished)return;
  d->finished=true;active.reset();
  POINT point{};GetCursorPos(&point);
  KillTimer(d->ghost,kPoll);
  if(GetCapture()==d->ghost)ReleaseCapture();
  DestroyWindow(d->ghost);
  if(!d->Alive())return;
  POINT client=point;ScreenToClient(d->owner,&client);
  RECT r{};GetClientRect(d->owner,&r);
  const UINT dpi=GetDpiForWindow(d->owner);
  // Tear off outside the configured top/left/right chrome rectangle.
  const auto design=RootedDesignCurrentGeometry();
  const bool band=design.tabs_position=="top"||design.tabs_position=="bottom";
  const int extent=MulDiv(band?design.tab_height+design.toolbar_height:design.chrome_width,dpi,96);
  bool outside=false;
  if(design.tabs_position=="top")outside=client.x<0||client.x>=r.right||client.y<0||client.y>=extent;
  else if(design.tabs_position=="bottom")outside=client.x<0||client.x>=r.right||client.y<r.bottom-extent||client.y>=r.bottom;
  else if(design.tabs_position=="left")outside=client.x<0||client.x>=extent||client.y<0||client.y>=r.bottom;
  else outside=client.x<r.right-extent||client.x>=r.right||client.y<0||client.y>=r.bottom;
  const auto chrome=d->shell->NativeChromeRect();
  client.x-=chrome.x;client.y-=chrome.y; // CEF viewport coordinates, not owner-window coordinates.
  d->Send("{\"type\":\"tabDragEnd\",\"id\":"+std::to_string(d->id)+
    ",\"x\":"+std::to_string(MulDiv(client.x,96,dpi))+
    ",\"y\":"+std::to_string(MulDiv(client.y,96,dpi))+
    ",\"cancelled\":"+(cancelled?"true":"false")+",\"detached\":"+(outside&&!cancelled?"true":"false")+"}");
  if(outside&&!cancelled) {
    // End capture/CEF pointer callbacks before modifying shells.
    CefPostTask(TID_UI,base::BindOnce([](HWND owner,RootedShell* shell,int64_t id,POINT p){
      if(IsWindow(owner)&&RootedShell::ForWindow(owner)==shell)shell->MoveTabOut(id,p.x,p.y,true);
    },d->owner,d->shell,d->id,point));
  }
}
void Tick() {
  auto d=active;if(!d)return;
  if(!d->Alive()||IsIconic(d->owner)||(GetAsyncKeyState(VK_ESCAPE)&0x8000)) {Finish(true);return;}
  if(!(GetAsyncKeyState(VK_LBUTTON)&0x8000)){Finish(false);return;}
  // Alt-Tab should cancel, not leave a topmost floating chip on another app.
  const HWND fg=GetForegroundWindow();
  if(fg && fg!=d->owner){Finish(true);return;}
  POINT point{};GetCursorPos(&point);
  if(point.x==d->last.x&&point.y==d->last.y)return;
  d->last=point;
  const UINT dpi=GetDpiForWindow(d->owner);
  const int width=MulDiv(d->width,dpi,96),height=MulDiv(d->height,dpi,96);
  SetWindowPos(d->ghost,HWND_TOPMOST,point.x-MulDiv(d->grabX,dpi,96),
    point.y-MulDiv(d->grabY,dpi,96),width,height,SWP_NOACTIVATE|SWP_SHOWWINDOW);
  POINT client=point;ScreenToClient(d->owner,&client);
  const auto chrome=d->shell->NativeChromeRect();
  client.x-=chrome.x;client.y-=chrome.y;
  d->Send("{\"type\":\"tabDragMove\",\"id\":"+std::to_string(d->id)+
    ",\"x\":"+std::to_string(MulDiv(client.x,96,dpi))+
    ",\"y\":"+std::to_string(MulDiv(client.y,96,dpi))+"}");
}
LRESULT CALLBACK GhostProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
  switch(msg){
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_TIMER:if(wp==kPoll)Tick();return 0;
    case WM_MOUSEMOVE:Tick();return 0;
    case WM_LBUTTONUP:Finish(false);return 0;
    case WM_CANCELMODE:Finish(true);return 0;
    case WM_CAPTURECHANGED:if(active&&active->ghost==hwnd)Finish(true);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{
      auto d=active;PAINTSTRUCT ps;HDC dc=BeginPaint(hwnd,&ps);
      RECT r{};GetClientRect(hwnd,&r);auto c=RootedCurrentColors();
      HBRUSH b=CreateSolidBrush(c.raised);FillRect(dc,&r,b);DeleteObject(b);
      b=CreateSolidBrush(c.accent);FrameRect(dc,&r,b);DeleteObject(b);
      if(d){
        auto font=SelectObject(dc,d->font?d->font:GetStockObject(DEFAULT_GUI_FONT));
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,c.text);
        const UINT dpi=GetDpiForWindow(d->owner);r.left+=MulDiv(12,dpi,96);r.right-=MulDiv(12,dpi,96);
        DrawTextW(dc,d->title.c_str(),-1,&r,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        SelectObject(dc,font);
      }
      EndPaint(hwnd,&ps);return 0;
    }
  }
  return DefWindowProcW(hwnd,msg,wp,lp);
}
}
bool RootedBeginTabDrag(RootedShell* shell,int64_t id,int width,int height,int grabX,int grabY) {
  if(!shell||!shell->CanDragTab(id)||!(GetAsyncKeyState(VK_LBUTTON)&0x8000))return false;
  RootedCancelTabDrag(nullptr);
  static bool registered=false;
  if(!registered){WNDCLASSW c{};c.lpfnWndProc=GhostProc;c.hInstance=GetModuleHandleW(nullptr);
    c.lpszClassName=L"RootedTabDragV63";c.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    registered=RegisterClassW(&c)||GetLastError()==ERROR_CLASS_ALREADY_EXISTS;}
  if(!registered)return false;
  auto d=std::make_shared<Drag>();d->shell=shell;d->owner=shell->NativeWindow();d->id=id;
  d->width=(std::clamp)(width,40,520);d->height=(std::clamp)(height,26,64);
  d->grabX=(std::clamp)(grabX,0,d->width);d->grabY=(std::clamp)(grabY,0,d->height);
  d->title=CefString(shell->TabTitle(id)).ToWString();if(d->title.empty())d->title=L"Новая вкладка";
  d->font=CreateFontW(-MulDiv(13,GetDpiForWindow(d->owner),96),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,
    DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
  d->ghost=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_LAYERED,
    L"RootedTabDragV63",L"",WS_POPUP,0,0,1,1,d->owner,nullptr,GetModuleHandleW(nullptr),nullptr);
  if(!d->ghost)return false;
  active=d;SetLayeredWindowAttributes(d->ghost,0,240,LWA_ALPHA);
  SetCapture(d->ghost);
  if(GetCapture()!=d->ghost){Finish(true);return false;}
  if(!SetTimer(d->ghost,kPoll,16,nullptr)){Finish(true);return false;}
  Tick();return !!active;
}
void RootedCancelTabDrag(RootedShell* shell){if(active&&(!shell||active->shell==shell))Finish(true);}
