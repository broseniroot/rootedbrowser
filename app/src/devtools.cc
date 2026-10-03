#include "devtools.h"
#include "shell.h"
#include "desktop_services.h"
#include <dwmapi.h>
#include <algorithm>
#include <map>
#include <memory>
#include <vector>
#include "include/cef_task.h"
#include "include/base/cef_bind.h"
#include "include/base/cef_logging.h"

// An inspector is always inside its OWN native top-level host. Docking changes
// screen geometry, never HWND parentage. This is important: CEF's standard
// DoClose -> WM_CLOSE must terminate here, not at RootedMainWindow.
namespace {
struct Host;
std::map<int, std::shared_ptr<Host>> hosts;
int lastMode = 0;
LRESULT CALLBACK HostProc(HWND, UINT, WPARAM, LPARAM);
void CloseStep(std::shared_ptr<Host>);
void Finalize(std::shared_ptr<Host>);

struct Host : std::enable_shared_from_this<Host> {
  RootedShell* shell = nullptr;
  HWND owner = nullptr, window = nullptr, buttons[4]{};
  HFONT font = nullptr;
  ~Host() { if (font) DeleteObject(font); }
  CefRefPtr<CefBrowser> target, dev;
  int id = 0, mode = 0, size = 380;
  bool closeRequested = false, closeQueued = false, destroying = false;
  bool browserCreated = false, browserClosed = false, placing = false;
  bool showReturned = false, returnFocus = false, layoutQueued = false;
  RECT base{};

  RootedShell* Owner() const {
    return owner && IsWindow(owner) && RootedShell::ForWindow(owner) == shell
      ? shell : nullptr;
  }
  void Trace(const char* phase) const {
    // No URLs, page contents, messages, keys or protocol payloads in this log.
    LOG(INFO) << "rooted/devtools: " << phase << " target=" << id
              << " mode=" << mode << " close=" << closeRequested
              << " created=" << browserCreated << " closed=" << browserClosed
              << " host=" << (window != nullptr);
  }
  int Px(int n) const {
    HWND dpiWindow = mode && Owner() ? owner : window;
    return MulDiv(n, dpiWindow && IsWindow(dpiWindow) ? GetDpiForWindow(dpiWindow) : 96, 96);
  }
  void LayoutOwner() {
    if (placing) return;
    if (auto s = Owner()) s->Layout();
  }
  void Resize() {
    if (!window || destroying || !IsWindow(window)) return;
    RECT r{}; GetClientRect(window, &r);
    const int x = mode == 1 ? Px(6) : 0, y = mode == 2 ? Px(6) : 0;
    const int bar = Px(48), width = (std::max)(0, int(r.right) - x);
    // Stable hit targets, close on the right, no stretched/scaled text.
    const int pad = Px(8), closeW = Px(44);
    const int cell = (std::max)(1, (std::min)(Px(100), (width-closeW-pad*3)/3));
    const int start = x + pad;
    if (font) DeleteObject(font);
    font = CreateFontW(-Px(13),0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
      OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    for (int i = 0; i < 4; ++i) {
      if (buttons[i]) {
        MoveWindow(buttons[i], i==3 ? x+width-pad-closeW : start+i*cell,
                   y+Px(2), i==3 ? closeW : cell, Px(44), TRUE);
        SendMessageW(buttons[i], WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
      }
    }
    if (dev && dev->IsValid()) {
      HWND child = dev->GetHost()->GetWindowHandle();
      if (child && IsWindow(child)) SetWindowPos(child, nullptr, x, y + bar, width,
        (std::max)(1, int(r.bottom) - y - bar), SWP_NOZORDER | SWP_NOACTIVATE);
    }
    InvalidateRect(window, nullptr, FALSE);
  }
  void RequestClose(const char* reason) {
    if (destroying || browserClosed) return;
    Trace(reason);
    if (!closeRequested) {
      HWND foreground = GetForegroundWindow();
      returnFocus = window && foreground && GetAncestor(foreground, GA_ROOT) == window;
    }
    closeRequested = true;
    if (!closeQueued) {
      closeQueued = true;
      // Never close synchronously from a CEF keyboard/lifespan callback.
      CefPostTask(TID_UI, base::BindOnce(&CloseStep, shared_from_this()));
    }
  }
  void DestroyHost() {
    if (destroying) return;
    destroying = true;
    Trace("destroy-host-ready");
    HWND native = window;
    // Only the application-owned top-level host is destroyed. Its browser
    // child belongs to CEF; never call DestroyWindow on that child directly.
    if (native && IsWindow(native)) DestroyWindow(native);
  }
  void Mode(int next) {
    if (!window || destroying || browserClosed || !Owner()) return;
    mode = lastMode = (std::clamp)(next, 0, 2);
    // Both styles are TOP LEVEL. No SetParent and no GWLP_HWNDPARENT assignment.
    const LONG_PTR style = (mode ? WS_POPUP : WS_OVERLAPPEDWINDOW) | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
    SetWindowLongPtrW(window, GWL_STYLE, style);
    if (!mode) {
      RECT r{}; GetWindowRect(owner, &r);
      SetWindowPos(window, HWND_TOP, r.left + Px(50), r.top + Px(65), Px(1000), Px(700),
                   SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOACTIVATE);
    } else {
      SetWindowPos(window, nullptr, 0, 0, 0, 0,
        SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    auto c = RootedCurrentColors(); BOOL dark = GetRValue(c.bg) < 80;
    DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));
    Trace("mode"); Resize(); LayoutOwner();
  }
};

void Finalize(std::shared_ptr<Host> h) {
  if (!h->browserClosed && h->browserCreated) return;
  h->Trace("finalize");
  h->DestroyHost();
  h->target = nullptr;
  auto it = hosts.find(h->id);
  if (it != hosts.end() && it->second == h) hosts.erase(it);
  if (auto s = h->Owner()) {
    s->Layout();
    if (h->returnFocus && IsWindowVisible(h->owner) && !IsIconic(h->owner))
      SetForegroundWindow(h->owner);
  }
}

void FinalizeClosed(std::shared_ptr<Host> h) {
  Finalize(h);
  RootedShell::NoteBrowserClosed();
}

void CloseStep(std::shared_ptr<Host> h) {
  h->closeQueued = false;
  if (h->destroying || h->browserClosed) return;
  if (h->dev && h->dev->IsValid()) {
    // The standard, documented CEF two-phase top-level window close.
    // First call starts unload and returns false. CEF then sends WM_CLOSE to
    // this independent host; the second call returns true, allowing teardown.
    const bool ready = h->dev->GetHost()->TryCloseBrowser();
    h->Trace(ready ? "ready-to-close" : "waiting-for-cef");
    if (ready) h->DestroyHost(); else h->closeRequested = false;
    return;
  }
  if (!h->browserCreated && h->showReturned) {
    // ShowDevTools did not create a frontend (or creation was cancelled).
    if (h->target && h->target->IsValid() && h->target->GetHost()->HasDevTools()) {
      h->target->GetHost()->CloseDevTools();
      return;
    }
    Finalize(h);
  }
}

class Client : public CefClient, public CefLifeSpanHandler, public CefKeyboardHandler {
 public:
  explicit Client(std::shared_ptr<Host> h) : h_(std::move(h)) {}
  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefKeyboardHandler> GetKeyboardHandler() override { return this; }
  void OnAfterCreated(CefRefPtr<CefBrowser> b) override {
    if (counted_) return;
    counted_ = true;
    RootedShell::NoteBrowserCreated();
    h_->dev = b; h_->browserCreated = true; h_->Trace("after-created");
    if (h_->closeRequested || !h_->window || !h_->Owner()) {
      h_->RequestClose("close-after-create");
      return;
    }
    h_->Resize();
  }
  bool DoClose(CefRefPtr<CefBrowser>) override {
    h_->Trace("do-close-standard");
    // Always an independent top-level host. Let CEF post its WM_CLOSE there.
    // Do not destroy windows, clear browser references or call Layout here.
    return false;
  }
  void OnBeforeClose(CefRefPtr<CefBrowser> b) override {
    CefRefPtr<Client> keepAlive(this);
    if (!counted_ || !h_->dev || !h_->dev->IsSame(b)) return;
    h_->Trace("before-close");
    h_->browserClosed = true; h_->closeRequested = true;
    h_->dev = nullptr; h_->target = nullptr;
    // No Win32 teardown, reparenting, or re-entrant shell layout on CEF's
    // OnBeforeClose stack. The queued task holds Host until cleanup completes.
    CefPostTask(TID_UI, base::BindOnce(&FinalizeClosed, h_));
    counted_ = false;
  }
  bool OnPreKeyEvent(CefRefPtr<CefBrowser>, const CefKeyEvent& e,
                    CefEventHandle, bool* shortcut) override {
    if (shortcut) *shortcut = false;
    if (e.type == KEYEVENT_RAWKEYDOWN && e.windows_key_code == VK_F12) {
      h_->RequestClose("f12"); return true;
    }
    return false;
  }
 private:
  std::shared_ptr<Host> h_;
  bool counted_ = false;
  IMPLEMENT_REFCOUNTING(Client);
};

void Fill(HDC dc, const RECT& r, COLORREF color) {
  auto brush = CreateSolidBrush(color); FillRect(dc, &r, brush); DeleteObject(brush);
}
LRESULT CALLBACK HostProc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
  auto* anchor = reinterpret_cast<std::shared_ptr<Host>*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (msg == WM_NCCREATE) {
    auto* source = static_cast<std::shared_ptr<Host>*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    anchor = new std::shared_ptr<Host>(*source);
    (*anchor)->window = window;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(anchor));
  }
  // Own the state for the full duration of every re-entrant Win32 callback.
  std::shared_ptr<Host> h = anchor ? *anchor : nullptr;
  if (!h) return DefWindowProcW(window, msg, wp, lp);
  switch (msg) {
    case WM_CREATE: {
      const wchar_t* names[] = {L"Окно", L"Справа", L"Снизу", L"Закрыть"};
      for (int i = 0; i < 4; ++i) h->buttons[i] = CreateWindowExW(0, L"BUTTON", names[i],
        WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 1, 1, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(100 + i)), GetModuleHandleW(nullptr), nullptr);
      return 0;
    }
    case WM_COMMAND: {
      const int i = LOWORD(wp) - 100;
      if (i == 3) h->RequestClose("close-button");
      else if (i >= 0 && i < 3) h->Mode(i);
      return 0;
    }
    case WM_CLOSE: h->RequestClose("wm-close"); return 0;
    case WM_SIZE: h->Resize(); return 0;
    case WM_ACTIVATE:
      if (auto s=h->Owner()) RootedRequestDevToolsLayout(s);
      break;
    case WM_GETMINMAXINFO: {
      auto m=reinterpret_cast<MINMAXINFO*>(lp);
      m->ptMinTrackSize={h->Px(280),h->Px(220)}; return 0;
    }
    case WM_DPICHANGED: {
      if (!h->mode) {
        auto r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(window, nullptr, r->left, r->top, r->right-r->left, r->bottom-r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
      }
      h->Resize(); h->LayoutOwner(); return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
      PAINTSTRUCT p; auto dc = BeginPaint(window, &p); auto c=RootedCurrentColors();
      Fill(dc, p.rcPaint, c.bg);
      RECT r{}; GetClientRect(window,&r);
      RECT line{0,h->Px(48)+(h->mode==2?h->Px(6):0)-1,r.right,
                  h->Px(48)+(h->mode==2?h->Px(6):0)};
      Fill(dc,line,c.line);
      EndPaint(window, &p); return 0;
    }
    case WM_DRAWITEM: {
      auto d = reinterpret_cast<DRAWITEMSTRUCT*>(lp); auto c = RootedCurrentColors();
      const int index = int(d->CtlID)-100;
      const bool selected = index == h->mode;
      Fill(d->hDC, d->rcItem, c.bg); SetBkMode(d->hDC, TRANSPARENT);
      RECT r=d->rcItem; InflateRect(&r,-h->Px(2),-h->Px(5));
      auto pen=CreatePen(PS_SOLID,1,selected?c.line:c.bg);
      auto brush=CreateSolidBrush(selected||(d->itemState&ODS_SELECTED)?c.raised:c.bg);
      auto op=SelectObject(d->hDC,pen),ob=SelectObject(d->hDC,brush);
      RoundRect(d->hDC,r.left,r.top,r.right,r.bottom,h->Px(12),h->Px(12));
      SelectObject(d->hDC,op);SelectObject(d->hDC,ob);DeleteObject(pen);DeleteObject(brush);
      const COLORREF ink=selected?c.accent:c.text;
      pen=CreatePen(PS_SOLID,h->Px(1),ink);op=SelectObject(d->hDC,pen);
      ob=SelectObject(d->hDC,GetStockObject(NULL_BRUSH));
      const bool label=index<3 && r.right-r.left>=h->Px(80);
      const int gx=label?r.left+h->Px(10):(r.left+r.right-h->Px(16))/2;
      const int gy=(r.top+r.bottom-h->Px(14))/2;
      if(index==3){
        MoveToEx(d->hDC,gx+h->Px(3),gy+h->Px(2),nullptr);LineTo(d->hDC,gx+h->Px(13),gy+h->Px(12));
        MoveToEx(d->hDC,gx+h->Px(13),gy+h->Px(2),nullptr);LineTo(d->hDC,gx+h->Px(3),gy+h->Px(12));
      } else {
        Rectangle(d->hDC,gx,gy,gx+h->Px(16),gy+h->Px(14));
        if(index==1){MoveToEx(d->hDC,gx+h->Px(10),gy,nullptr);LineTo(d->hDC,gx+h->Px(10),gy+h->Px(14));}
        else {MoveToEx(d->hDC,gx,gy+h->Px(index==2?9:4),nullptr);LineTo(d->hDC,gx+h->Px(16),gy+h->Px(index==2?9:4));}
      }
      SelectObject(d->hDC,op);SelectObject(d->hDC,ob);DeleteObject(pen);
      if(label){
        auto old=SelectObject(d->hDC,h->font?h->font:GetStockObject(DEFAULT_GUI_FONT));
        SetTextColor(d->hDC,ink);RECT textRect=r;textRect.left=gx+h->Px(23);
        wchar_t text[32]{};GetWindowTextW(d->hwndItem,text,32);
        DrawTextW(d->hDC,text,-1,&textRect,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
        SelectObject(d->hDC,old);
      }
      if(selected){RECT indicator{r.left+h->Px(10),r.bottom-h->Px(2),r.right-h->Px(10),r.bottom};Fill(d->hDC,indicator,c.accent);}
      if(d->itemState&ODS_FOCUS)DrawFocusRect(d->hDC,&r);
      return TRUE;
    }
    case WM_LBUTTONDOWN: {
      int x = static_cast<short>(LOWORD(lp)), y = static_cast<short>(HIWORD(lp));
      if ((h->mode == 1 && x < h->Px(6)) || (h->mode == 2 && y < h->Px(6))) {
        SetCapture(window); return 0;
      }
      break;
    }
    case WM_MOUSEMOVE:
      if (GetCapture() == window && h->Owner()) {
        POINT p; GetCursorPos(&p); ScreenToClient(h->owner, &p);
        int n = h->mode == 1 ? h->base.right-p.x : h->base.bottom-p.y;
        h->size = (std::max)(120, MulDiv(n, 96, GetDpiForWindow(h->owner)));
        h->LayoutOwner(); return 0;
      }
      break;
    case WM_LBUTTONUP: if (GetCapture() == window) { ReleaseCapture(); return 0; } break;
    case WM_SETCURSOR: {
      POINT p; GetCursorPos(&p); ScreenToClient(window, &p);
      if ((h->mode == 1 && p.x < h->Px(6)) || (h->mode == 2 && p.y < h->Px(6))) {
        SetCursor(LoadCursorW(nullptr, h->mode == 1 ? IDC_SIZEWE : IDC_SIZENS)); return TRUE;
      }
      break;
    }
    case WM_NCDESTROY:
      h->Trace("host-nc-destroy");
      h->window = nullptr; SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      delete anchor;
      break;
  }
  return DefWindowProcW(window, msg, wp, lp);
}
void Register() {
  static bool ready = false; if (ready) return;
  WNDCLASSW c{}; c.lpfnWndProc = HostProc; c.hInstance = GetModuleHandleW(nullptr);
  c.lpszClassName = L"RootedDevToolsV62"; c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  c.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
  ready = RegisterClassW(&c) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}
}  // namespace

void RootedShell::ShowDevTools(int inspectX, int inspectY) {
  if (closing_ || !main_window_) return;
  auto target = ActiveBrowser(); if (!target || !target->IsValid()) return;
  const int id = target->GetIdentifier();
  auto it = hosts.find(id);
  if (it != hosts.end()) {
    auto h = it->second; if (h->destroying || h->browserClosed || !h->window) return;
    ShowWindow(h->window, IsIconic(h->window) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(h->window);
    if (h->dev && h->dev->IsValid()) h->dev->GetHost()->SetFocus(true);
    if (inspectX >= 0 && h->dev) {
      CefWindowInfo wi; CefBrowserSettings bs;
      target->GetHost()->ShowDevTools(wi, nullptr, bs, CefPoint(inspectX, inspectY));
    }
    return;
  }
  Register();
  auto h = std::make_shared<Host>(); h->shell = this; h->owner = main_window_;
  h->target = target; h->id = id;
  RECT r{}; GetWindowRect(main_window_, &r);
  // Deliberately NO Win32 parent and NO Win32 owner: neither GA_ROOT nor
  // GA_ROOTOWNER can resolve a frontend close to the browser's main window.
  HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, L"RootedDevToolsV62", L"ROOTED DevTools",
    WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
    r.left+40, r.top+60, 1000, 700, nullptr, nullptr, GetModuleHandleW(nullptr), &h);
  if (!window) { h->Trace("host-create-failed"); return; }
  hosts[id] = h; h->Mode(lastMode);
  RECT bounds{}; GetClientRect(window, &bounds);
  CefWindowInfo wi;
  wi.SetAsChild(window, CefRect(0, h->Px(48), (std::max)(1, int(bounds.right)),
                                 (std::max)(1, int(bounds.bottom)-h->Px(48))));
  wi.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
  CefBrowserSettings bs; auto c = RootedCurrentColors();
  bs.background_color = CefColorSetARGB(255, GetRValue(c.bg), GetGValue(c.bg), GetBValue(c.bg));
  h->Trace("show-request");
  target->GetHost()->ShowDevTools(wi, new Client(h), bs,
    inspectX >= 0 ? CefPoint(inspectX, inspectY) : CefPoint());
  h->showReturned = true;
  if (h->closeRequested) h->RequestClose("show-returned-closing");
  else { ShowWindow(window, SW_SHOW); Layout(); }
}

void RootedLayoutDevTools(RootedShell* shell, int activeId, RECT& content) {
  // Windows sends synchronous callbacks from SetWindowPos/ShowWindow. Hold a
  // copy of the shared owners instead of iterating a map that could be erased.
  std::vector<std::shared_ptr<Host>> copy;
  for (auto& [id,h] : hosts) if (h->shell == shell) copy.push_back(h);
  for (auto& h : copy) {
    if (!h->window || h->destroying || h->placing || !h->Owner()) continue;
    const bool ownerVisible = IsWindowVisible(h->owner) && !IsIconic(h->owner);
    const bool active = !h->mode || h->id == activeId;
    const bool visible = ownerVisible && !h->browserClosed && active && !shell->IsFullscreen() && (!h->mode || !shell->DevToolsBlocked());
    h->placing = true;
    if (!!IsWindowVisible(h->window) != visible)
      ShowWindow(h->window, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
    if(shell->IsFullscreen()){h->placing=false;continue;} // No dock reservation in fullscreen.
    const HWND fg = GetForegroundWindow();
    bool foreground = fg == h->owner;
    for (const auto& peer : copy)
      if (fg && GetAncestor(fg,GA_ROOT)==peer->window) foreground=true;
    if (!h->mode) {
      if (visible && foreground) SetWindowPos(h->window,HWND_TOP,0,0,0,0,
        SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
      h->placing=false;
      continue;
    }
    if (!ownerVisible || h->browserClosed || !active) { h->placing=false; continue; }
    h->base = content;
    const int span = int(h->mode == 1 ? content.right-content.left : content.bottom-content.top);
    const int maximum = (std::max)(1, span*3/4), minimum = (std::min)(h->Px(200), maximum);
    const int size = (std::clamp)(h->Px(h->size), minimum, maximum);
    RECT panel = content;
    if (h->mode == 1) { content.right -= size; panel.left = content.right; }
    else { content.bottom -= size; panel.top = content.bottom; }
    POINT origin{panel.left, panel.top}; ClientToScreen(h->owner, &origin);
    SetWindowPos(h->window, foreground ? HWND_TOP : nullptr, origin.x, origin.y,
      (std::max)(1, int(panel.right-panel.left)), (std::max)(1, int(panel.bottom-panel.top)),
      SWP_NOACTIVATE | (foreground ? 0 : SWP_NOZORDER));
    h->placing = false;
  }
}
void RootedRefreshDevTools(RootedShell* shell) {
  std::vector<std::shared_ptr<Host>> copy;
  for (auto& [id,h] : hosts) if (h->shell == shell) copy.push_back(h);
  for (auto& h : copy) if (h->window) {
    BOOL dark = GetRValue(RootedCurrentColors().bg) < 80;
    DwmSetWindowAttribute(h->window, 20, &dark, sizeof(dark));
    RedrawWindow(h->window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
  }
}
void RootedCloseDevTools(RootedShell* shell) {
  std::vector<std::shared_ptr<Host>> copy;
  for (auto& [id,h] : hosts) if (h->shell == shell) copy.push_back(h);
  for (auto& h : copy) h->RequestClose("owner-close");
}

void RootedCloseDevToolsForBrowser(int browserId) {
  auto it = hosts.find(browserId);
  if (it == hosts.end()) return;
  std::shared_ptr<Host> h = it->second;
  if (h) h->RequestClose("tab-close");
}

// Defer visibility/layout changes from other CEF lifespan handlers as well.
void RootedRequestDevToolsLayout(RootedShell* shell) {
  for (auto& [id,h] : hosts) if (h->shell == shell && !h->layoutQueued) {
    h->layoutQueued = true;
    CefPostTask(TID_UI, base::BindOnce([](std::shared_ptr<Host> host) {
      host->layoutQueued = false;
      host->LayoutOwner();
    }, h));
  }
}

void RootedTransferDevTools(RootedShell* from,RootedShell* to,int browserId) {
  auto it=hosts.find(browserId);if(it==hosts.end()||it->second->shell!=from)return;
  auto h=it->second;h->shell=to;h->owner=to->NativeWindow();
  // Inspector host remains independent. Only its logical layout owner changes.
  RootedRequestDevToolsLayout(to);
}
