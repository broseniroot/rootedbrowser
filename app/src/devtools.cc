#include "devtools.h"
#include "shell.h"
#include "desktop_services.h"
#include <dwmapi.h>
#include <commctrl.h>
#include <algorithm>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "include/cef_task.h"
#include "include/base/cef_bind.h"
#include "include/base/cef_logging.h"
#pragma comment(lib, "comctl32.lib")

// An inspector is always inside its OWN native top-level host. Docking changes
// screen geometry, never HWND parentage. This is important: CEF's standard
// DoClose -> WM_CLOSE must terminate here, not at RootedMainWindow.
//
// v8.9.9.1 design: the host draws one slim toolbar itself (no child BUTTONs):
// title + inspected host on the left, a segmented dock control (window /
// right / bottom) and an icon close button on the right, hover/pressed states
// and native tooltips. The DevTools frontend itself is re-coloured from the
// active ROOTED theme (CSS custom properties injected on load and on theme
// change), and the window-mode caption uses DWM caption/border/text colours.
namespace {
struct Host;
std::map<int, std::shared_ptr<Host>> hosts;
int lastMode = 0;
LRESULT CALLBACK HostProc(HWND, UINT, WPARAM, LPARAM);
void CloseStep(std::shared_ptr<Host>);
void Finalize(std::shared_ptr<Host>);

constexpr int kBar = 36;      // toolbar height, DIP
constexpr int kGrip = 5;      // docked resize edge, DIP
constexpr int kButtonW = 32, kButtonH = 26;
const wchar_t* const kNames[4] = {L"Отдельное окно", L"Закрепить справа",
                                  L"Закрепить снизу", L"Закрыть DevTools (F12)"};
// Segoe Fluent Icons / Segoe MDL2 Assets share these code points.
const wchar_t kGlyphs[4] = {0xE8A7, 0xE90D, 0xE90E, 0xE8BB};

COLORREF Mix(COLORREF a, COLORREF b, int percentB) {
  auto ch = [&](int x, int y) { return (x * (100 - percentB) + y * percentB) / 100; };
  return RGB(ch(GetRValue(a), GetRValue(b)), ch(GetGValue(a), GetGValue(b)),
             ch(GetBValue(a), GetBValue(b)));
}
bool IsDark(COLORREF c) {
  return GetRValue(c) * 299 + GetGValue(c) * 587 + GetBValue(c) * 114 < 128000;
}
std::string Hex(COLORREF c) {
  char out[8]{};
  std::snprintf(out, sizeof(out), "#%02x%02x%02x", unsigned(GetRValue(c)),
                unsigned(GetGValue(c)), unsigned(GetBValue(c)));
  return out;
}
std::string Rgba(COLORREF c, int alphaPercent) {
  char out[48]{};
  std::snprintf(out, sizeof(out), "rgba(%d,%d,%d,%d.%02d)", int(GetRValue(c)), int(GetGValue(c)),
                int(GetBValue(c)), alphaPercent / 100, alphaPercent % 100);
  return out;
}
std::wstring HostOf(const std::string& url) {
  size_t begin = url.find("://");
  begin = begin == std::string::npos ? 0 : begin + 3;
  size_t stop = url.find_first_of("/?#", begin);
  std::string host = url.substr(begin, stop == std::string::npos ? std::string::npos : stop - begin);
  const size_t at = host.rfind('@');
  if (at != std::string::npos) host = host.substr(at + 1);
  std::wstring wide;
  for (char ch : host) wide.push_back(static_cast<wchar_t>(static_cast<unsigned char>(ch)));
  return wide;
}

// Theme for the Chrome DevTools frontend. Only CSS custom properties on :root
// are overridden; they inherit into every shadow root of the frontend.
std::string ThemeScript() {
  const auto c = RootedCurrentColors();
  const bool dark = IsDark(c.bg);
  const COLORREF muted = Mix(c.text, c.bg, 38);
  const COLORREF onAccent = IsDark(c.accent) ? RGB(255, 255, 255) : RGB(16, 16, 16);
  std::string v;
  auto set = [&](const char* name, const std::string& value) {
    v += "--"; v += name; v += ":"; v += value; v += " !important;";
  };
  for (const char* n : {"sys-color-cdt-base-container", "sys-color-cdt-base", "sys-color-base",
                        "sys-color-base-container", "sys-color-surface", "color-background"})
    set(n, Hex(c.bg));
  set("sys-color-surface1", Hex(Mix(c.bg, c.raised, 50)));
  set("sys-color-surface2", Hex(c.raised));
  set("sys-color-surface3", Hex(Mix(c.raised, c.text, 4)));
  set("sys-color-surface4", Hex(Mix(c.raised, c.text, 7)));
  set("sys-color-surface5", Hex(Mix(c.raised, c.text, 10)));
  for (const char* n : {"sys-color-header-container", "sys-color-surface-variant",
                        "sys-color-base-container-elevated", "sys-color-neutral-container",
                        "sys-color-surface-container", "color-background-elevation-1",
                        "color-background-elevation-0"})
    set(n, Hex(c.raised));
  set("sys-color-surface-container-high", Hex(Mix(c.raised, c.text, 5)));
  set("sys-color-surface-container-highest", Hex(Mix(c.raised, c.text, 9)));
  set("color-background-elevation-2", Hex(Mix(c.raised, c.text, 5)));
  for (const char* n : {"sys-color-on-surface", "sys-color-on-base", "sys-color-on-tonal-container",
                        "color-text-primary"})
    set(n, Hex(c.text));
  for (const char* n : {"sys-color-on-surface-subtle", "sys-color-token-subtle",
                        "sys-color-on-surface-variant", "color-text-secondary"})
    set(n, Hex(muted));
  for (const char* n : {"sys-color-divider", "sys-color-neutral-outline", "color-details-hairline"})
    set(n, Hex(c.line));
  set("sys-color-tonal-outline", Hex(Mix(c.line, c.accent, 45)));
  for (const char* n : {"sys-color-primary", "sys-color-primary-bright", "sys-color-state-focus-ring",
                        "color-primary-old"})
    set(n, Hex(c.accent));
  set("sys-color-on-primary", Hex(onAccent));
  set("sys-color-tonal-container", Hex(Mix(c.bg, c.accent, 22)));
  set("sys-color-state-focus-select", Hex(Mix(c.bg, c.accent, 26)));
  set("sys-color-state-focus-highlight", Rgba(c.accent, 18));
  set("sys-color-state-hover-on-subtle", Rgba(c.text, 7));
  set("sys-color-state-header-hover", Hex(Mix(c.raised, c.text, 7)));
  set("sys-color-state-ripple-primary", Rgba(c.accent, 24));
  set("sys-color-state-ripple-neutral-on-subtle", Rgba(c.text, 10));
  std::string css = ":root,:root.theme-with-dark-background,:root:not(.theme-with-dark-background){" +
    v + "color-scheme:" + (dark ? "dark" : "light") + ";}"
    "html,body{background:" + Hex(c.bg) + " !important;}"
    "*{scrollbar-color:" + Hex(Mix(c.line, c.text, 18)) + " transparent;}";
  std::string quoted;
  for (char ch : css) {
    if (ch == '\\' || ch == '\'') quoted.push_back('\\');
    quoted.push_back(ch);
  }
  return std::string("(function(css,dark){try{var d=document,r=d.documentElement;if(!r)return;"
    "var s=d.getElementById('rooted-devtools-theme');"
    "if(!s){s=d.createElement('style');s.id='rooted-devtools-theme';(d.head||r).appendChild(s);}"
    "s.textContent=css;window.__rootedDark=dark;"
    "var fix=function(){var want=!!window.__rootedDark;"
    "if(r.classList.contains('theme-with-dark-background')!==want)"
    "r.classList.toggle('theme-with-dark-background',want);};fix();"
    "if(!window.__rootedThemeObserver){window.__rootedThemeObserver=new MutationObserver(fix);"
    "window.__rootedThemeObserver.observe(r,{attributes:true,attributeFilter:['class']});}"
    "var p=JSON.stringify(dark?'dark':'default');"
    "if(window.InspectorFrontendHost&&InspectorFrontendHost.setPreference){"
    "InspectorFrontendHost.setPreference('ui-theme',p);InspectorFrontendHost.setPreference('uiTheme',p);}"
    "}catch(e){}})('") + quoted + "'," + (dark ? "true" : "false") + ");";
}

struct Host : std::enable_shared_from_this<Host> {
  RootedShell* shell = nullptr;
  HWND owner = nullptr, window = nullptr, tip = nullptr;
  HFONT textFont = nullptr, iconFont = nullptr;
  int fontDpi = 0;
  bool glyphs = false;
  ~Host() { DropFonts(); }
  CefRefPtr<CefBrowser> target, dev;
  int id = 0, mode = 0, size = 380;
  int hot = -1, pressed = -1;
  bool dragging = false, tracking = false, gripHot = false;
  bool closeRequested = false, closeQueued = false, destroying = false;
  bool browserCreated = false, browserClosed = false, placing = false;
  bool showReturned = false, returnFocus = false, layoutQueued = false;
  RECT base{}, hit[4]{};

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
  int Dpi() const {
    HWND dpiWindow = mode && Owner() ? owner : window;
    return dpiWindow && IsWindow(dpiWindow) ? int(GetDpiForWindow(dpiWindow)) : 96;
  }
  int Px(int n) const { return MulDiv(n, Dpi(), 96); }
  int GripX() const { return mode == 1 ? Px(kGrip) : 0; }
  int GripY() const { return mode == 2 ? Px(kGrip) : 0; }
  int BarBottom() const { return GripY() + Px(kBar); }
  void DropFonts() {
    if (textFont) DeleteObject(textFont);
    if (iconFont) DeleteObject(iconFont);
    textFont = iconFont = nullptr; fontDpi = 0;
  }
  void EnsureFonts() {
    const int dpi = Dpi();
    if (textFont && fontDpi == dpi) return;
    DropFonts(); fontDpi = dpi;
    textFont = CreateFontW(-MulDiv(12, dpi, 96), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
      DEFAULT_PITCH, L"Segoe UI");
    glyphs = false;
    for (const wchar_t* face : {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"}) {
      HFONT f = CreateFontW(-MulDiv(12, dpi, 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH, face);
      if (!f) continue;
      wchar_t actual[LF_FACESIZE]{};
      HDC dc = GetDC(nullptr);
      HGDIOBJ old = SelectObject(dc, f);
      GetTextFaceW(dc, LF_FACESIZE, actual);
      SelectObject(dc, old); ReleaseDC(nullptr, dc);
      if (lstrcmpiW(actual, face) == 0) { iconFont = f; glyphs = true; break; }
      DeleteObject(f);
    }
  }
  void LayoutOwner() {
    if (placing) return;
    if (auto s = Owner()) s->Layout();
  }
  void Resize() {
    if (!window || destroying || !IsWindow(window)) return;
    EnsureFonts();
    RECT r{}; GetClientRect(window, &r);
    const int x = GripX(), y = GripY();
    const int width = (std::max)(0, int(r.right) - x);
    const int bw = Px(kButtonW), bh = Px(kButtonH), pad = Px(8);
    const int top = y + (Px(kBar) - bh) / 2;
    const int closeLeft = x + width - pad - bw;
    hit[3] = RECT{closeLeft, top, closeLeft + bw, top + bh};
    // Segmented dock control, 1px gaps, immediately left of a separator.
    const int segRight = closeLeft - Px(9);
    for (int i = 2; i >= 0; --i) {
      const int right = segRight - (2 - i) * (bw + Px(2)) - Px(2);
      hit[i] = RECT{right - bw, top + Px(2), right, top + bh - Px(2)};
    }
    if (tip) {
      for (int i = 0; i < 4; ++i) {
        TOOLINFOW ti{}; ti.cbSize = sizeof(ti); ti.hwnd = window;
        ti.uId = static_cast<UINT_PTR>(i); ti.rect = hit[i];
        SendMessageW(tip, TTM_NEWTOOLRECTW, 0, reinterpret_cast<LPARAM>(&ti));
      }
    }
    if (dev && dev->IsValid()) {
      HWND child = dev->GetHost()->GetWindowHandle();
      if (child && IsWindow(child)) SetWindowPos(child, nullptr, x, BarBottom(), width,
        (std::max)(1, int(r.bottom) - BarBottom()), SWP_NOZORDER | SWP_NOACTIVATE);
    }
    InvalidateRect(window, nullptr, FALSE);
  }
  int HitTest(POINT p) const {
    for (int i = 0; i < 4; ++i) if (PtInRect(&hit[i], p)) return i;
    return -1;
  }
  bool OnGrip(POINT p) const {
    return (mode == 1 && p.x < Px(kGrip)) || (mode == 2 && p.y < Px(kGrip));
  }
  void ApplyFrameColors() {
    if (!window || !IsWindow(window)) return;
    const auto c = RootedCurrentColors();
    BOOL dark = IsDark(c.bg);
    DwmSetWindowAttribute(window, 20, &dark, sizeof(dark));          // immersive dark
    COLORREF caption = c.bg, border = mode ? c.bg : c.line, text = c.text;
    DwmSetWindowAttribute(window, 35, &caption, sizeof(caption));    // caption colour (Win11)
    DwmSetWindowAttribute(window, 34, &border, sizeof(border));      // border colour (Win11)
    DwmSetWindowAttribute(window, 36, &text, sizeof(text));          // caption text (Win11)
  }
  void ApplyFrontendTheme() {
    if (!dev || !dev->IsValid()) return;
    if (auto frame = dev->GetMainFrame()) frame->ExecuteJavaScript(ThemeScript(), "", 0);
  }
  void UpdateTitle() {
    if (!window || !IsWindow(window)) return;
    std::wstring title = L"DevTools";
    if (target && target->IsValid() && target->GetMainFrame()) {
      const std::wstring hostName = HostOf(target->GetMainFrame()->GetURL().ToString());
      if (!hostName.empty()) title += L" \u2014 " + hostName;
    }
    title += L" \u00b7 ROOTED";
    wchar_t current[512]{};
    GetWindowTextW(window, current, 512);
    if (title != current) SetWindowTextW(window, title.c_str());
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
    // Floating inspector = normal app window (icon, taskbar button). Docked
    // panels stay tool windows so they never get their own taskbar entry.
    const LONG_PTR exStyle = mode ? WS_EX_TOOLWINDOW : WS_EX_APPWINDOW;
    const bool visible = IsWindowVisible(window) != FALSE;
    const bool exChanged = (GetWindowLongPtrW(window, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_APPWINDOW)) != exStyle;
    if (visible && exChanged) ShowWindow(window, SW_HIDE);  // taskbar re-reads ex-style on show
    SetWindowLongPtrW(window, GWL_EXSTYLE, exStyle);
    SetWindowLongPtrW(window, GWL_STYLE, style);
    hot = pressed = -1; gripHot = false;
    if (!mode) {
      RECT r{}; GetWindowRect(owner, &r);
      SetWindowPos(window, HWND_TOP, r.left + Px(50), r.top + Px(65), Px(1000), Px(700),
                   SWP_FRAMECHANGED | SWP_NOACTIVATE | (visible ? SWP_SHOWWINDOW : 0));
    } else {
      SetWindowPos(window, nullptr, 0, 0, 0, 0,
        SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (visible && exChanged) ShowWindow(window, SW_SHOWNOACTIVATE);
    ApplyFrameColors();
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

class Client : public CefClient, public CefLifeSpanHandler, public CefKeyboardHandler,
               public CefLoadHandler {
 public:
  explicit Client(std::shared_ptr<Host> h) : h_(std::move(h)) {}
  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefKeyboardHandler> GetKeyboardHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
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
  void OnLoadEnd(CefRefPtr<CefBrowser> b, CefRefPtr<CefFrame> frame, int) override {
    if (!frame || !frame->IsMain() || !h_->dev || !h_->dev->IsSame(b)) return;
    h_->ApplyFrontendTheme();
    h_->UpdateTitle();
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
// Anti-aliased rounded rectangle without GDI+/Direct2D: draw 4x supersampled
// over a copy of the background, then HALFTONE-downscale (8.9.9.2; plain GDI
// RoundRect gave jagged corners on the dock buttons).
void Round(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF edge) {
  constexpr int kScale = 4;
  const int w = int(r.right - r.left), hgt = int(r.bottom - r.top);
  if (w <= 0 || hgt <= 0) return;
  HDC big = CreateCompatibleDC(dc);
  HBITMAP bitmap = big ? CreateCompatibleBitmap(dc, w * kScale, hgt * kScale) : nullptr;
  if (!bitmap) {
    if (big) DeleteDC(big);
    auto pen = CreatePen(PS_SOLID, 1, edge);
    auto brush = CreateSolidBrush(fill);
    auto op = SelectObject(dc, pen), ob = SelectObject(dc, brush);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(pen); DeleteObject(brush);
    return;
  }
  HGDIOBJ oldBitmap = SelectObject(big, bitmap);
  SetStretchBltMode(big, COLORONCOLOR);
  StretchBlt(big, 0, 0, w * kScale, hgt * kScale, dc, r.left, r.top, w, hgt, SRCCOPY);
  auto pen = CreatePen(PS_SOLID, kScale, edge);
  auto brush = CreateSolidBrush(fill);
  auto op = SelectObject(big, pen), ob = SelectObject(big, brush);
  const int inset = kScale / 2;
  RoundRect(big, inset, inset, w * kScale - inset + 1, hgt * kScale - inset + 1,
            radius * kScale, radius * kScale);
  SelectObject(big, op); SelectObject(big, ob); DeleteObject(pen); DeleteObject(brush);
  const int oldMode = SetStretchBltMode(dc, HALFTONE);
  POINT oldOrigin{};
  SetBrushOrgEx(dc, 0, 0, &oldOrigin);
  StretchBlt(dc, r.left, r.top, w, hgt, big, 0, 0, w * kScale, hgt * kScale, SRCCOPY);
  SetBrushOrgEx(dc, oldOrigin.x, oldOrigin.y, nullptr);
  SetStretchBltMode(dc, oldMode);
  SelectObject(big, oldBitmap); DeleteObject(bitmap); DeleteDC(big);
}
// Fallback line icons when no icon font exists (pre-Windows 10 images).
void LineIcon(HDC dc, const Host& h, int index, const RECT& r, COLORREF ink) {
  auto pen = CreatePen(PS_SOLID, 1, ink);
  auto op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
  const int gx = (r.left + r.right - h.Px(14)) / 2, gy = (r.top + r.bottom - h.Px(12)) / 2;
  if (index == 3) {
    MoveToEx(dc, gx + h.Px(2), gy + h.Px(1), nullptr); LineTo(dc, gx + h.Px(12), gy + h.Px(11));
    MoveToEx(dc, gx + h.Px(12), gy + h.Px(1), nullptr); LineTo(dc, gx + h.Px(2), gy + h.Px(11));
  } else {
    Rectangle(dc, gx, gy, gx + h.Px(14), gy + h.Px(12));
    if (index == 1) { MoveToEx(dc, gx + h.Px(9), gy, nullptr); LineTo(dc, gx + h.Px(9), gy + h.Px(12)); }
    else { MoveToEx(dc, gx, gy + h.Px(index == 2 ? 8 : 3), nullptr); LineTo(dc, gx + h.Px(14), gy + h.Px(index == 2 ? 8 : 3)); }
  }
  SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(pen);
}
void PaintBar(HDC dc, Host& h, const RECT& client) {
  const auto c = RootedCurrentColors();
  h.EnsureFonts();
  Fill(dc, client, c.bg);
  // Docked resize edge: hairline, accent while hovered or dragged.
  if (h.mode == 1) Fill(dc, RECT{h.Px(kGrip) - 1, 0, h.Px(kGrip), client.bottom},
                        h.gripHot || h.dragging ? c.accent : c.line);
  if (h.mode == 2) Fill(dc, RECT{0, h.Px(kGrip) - 1, client.right, h.Px(kGrip)},
                        h.gripHot || h.dragging ? c.accent : c.line);
  const int x = h.GripX(), y = h.GripY();
  Fill(dc, RECT{x, h.BarBottom() - 1, client.right, h.BarBottom()}, c.line);
  SetBkMode(dc, TRANSPARENT);
  // Title: accent dot + "DevTools" + inspected host (muted, ellipsised).
  const int dot = h.Px(8), cy = y + h.Px(kBar) / 2;
  const int dx = x + h.Px(12);
  {
    auto pen = CreatePen(PS_SOLID, 1, c.accent);
    auto brush = CreateSolidBrush(c.accent);
    auto op = SelectObject(dc, pen), ob = SelectObject(dc, brush);
    Ellipse(dc, dx, cy - dot / 2, dx + dot, cy + dot / 2);
    SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(pen); DeleteObject(brush);
  }
  auto oldFont = SelectObject(dc, h.textFont ? h.textFont : GetStockObject(DEFAULT_GUI_FONT));
  const int textRight = h.hit[0].left - h.Px(10);
  RECT title{dx + dot + h.Px(8), y, textRight, h.BarBottom() - 1};
  if (title.right > title.left) {
    SetTextColor(dc, c.text);
    RECT measure = title;
    DrawTextW(dc, L"DevTools", -1, &measure, DT_LEFT | DT_SINGLELINE | DT_CALCRECT);
    DrawTextW(dc, L"DevTools", -1, &title, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    std::wstring hostName;
    if (h.target && h.target->IsValid() && h.target->GetMainFrame())
      hostName = HostOf(h.target->GetMainFrame()->GetURL().ToString());
    RECT sub{measure.right + h.Px(8), y, textRight, h.BarBottom() - 1};
    if (!hostName.empty() && sub.right - sub.left > h.Px(40)) {
      SetTextColor(dc, Mix(c.text, c.bg, 45));
      DrawTextW(dc, hostName.c_str(), -1, &sub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
  }
  // Segmented dock control.
  RECT group{h.hit[0].left - h.Px(2), h.hit[0].top - h.Px(2), h.hit[2].right + h.Px(2), h.hit[2].bottom + h.Px(2)};
  if (group.left > title.left) {
    Round(dc, group, h.Px(10), Mix(c.bg, c.raised, 60), c.line);
    const int sepX = h.hit[3].left - h.Px(5);
    Fill(dc, RECT{sepX, group.top + h.Px(4), sepX + 1, group.bottom - h.Px(4)}, c.line);
  }
  for (int i = 0; i < 4; ++i) {
    const RECT& r = h.hit[i];
    if (r.right <= r.left || (i < 3 && group.left <= title.left)) continue;
    const bool selected = i == h.mode, hover = i == h.hot, down = hover && i == h.pressed;
    COLORREF ink = c.text;
    if (i == 3 && hover) {
      Round(dc, r, h.Px(8), down ? RGB(196, 43, 28) : RGB(232, 17, 35), down ? RGB(196, 43, 28) : RGB(232, 17, 35));
      ink = RGB(255, 255, 255);
    } else if (selected) {
      Round(dc, r, h.Px(8), Mix(c.raised, c.accent, IsDark(c.bg) ? 22 : 16), Mix(c.line, c.accent, 50));
      ink = c.accent;
    } else if (hover) {
      Round(dc, r, h.Px(8), Mix(c.bg, c.text, down ? 14 : 8), Mix(c.bg, c.text, down ? 14 : 8));
    } else {
      ink = Mix(c.text, c.bg, 20);
    }
    if (h.glyphs && h.iconFont) {
      SelectObject(dc, h.iconFont);
      SetTextColor(dc, ink);
      RECT g = r;
      wchar_t glyph[2] = {kGlyphs[i], 0};
      DrawTextW(dc, glyph, 1, &g, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else {
      LineIcon(dc, h, i, r, ink);
    }
  }
  SelectObject(dc, oldFont);
}
void SetHot(Host& h, int hot, bool grip) {
  if (hot == h.hot && grip == h.gripHot) return;
  h.hot = hot; h.gripHot = grip;
  if (h.window) InvalidateRect(h.window, nullptr, FALSE);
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
      INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES};
      InitCommonControlsEx(&icc);
      h->tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
        CW_USEDEFAULT, CW_USEDEFAULT, window, nullptr, GetModuleHandleW(nullptr), nullptr);
      if (h->tip) {
        for (int i = 0; i < 4; ++i) {
          TOOLINFOW ti{}; ti.cbSize = sizeof(ti); ti.uFlags = TTF_SUBCLASS;
          ti.hwnd = window; ti.uId = static_cast<UINT_PTR>(i);
          ti.lpszText = const_cast<LPWSTR>(kNames[i]);
          SendMessageW(h->tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
        }
        SendMessageW(h->tip, TTM_SETMAXTIPWIDTH, 0, 400);
      }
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
    case WM_NCHITTEST: {
      // Floating window: empty toolbar space drags the window like a caption.
      if (!h->mode) {
        POINT p{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
        ScreenToClient(window, &p);
        RECT r{}; GetClientRect(window, &r);
        if (PtInRect(&r, p) && p.y < h->BarBottom() && h->HitTest(p) < 0) return HTCAPTION;
      }
      break;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps; HDC dc = BeginPaint(window, &ps);
      RECT client{}; GetClientRect(window, &client);
      // Double-buffered: the bar repaints on every hover change.
      HDC memory = CreateCompatibleDC(dc);
      HBITMAP bitmap = CreateCompatibleBitmap(dc, (std::max)(1, int(client.right)), (std::max)(1, int(client.bottom)));
      HGDIOBJ oldBitmap = SelectObject(memory, bitmap);
      PaintBar(memory, *h, client);
      BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left,
             ps.rcPaint.bottom - ps.rcPaint.top, memory, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
      SelectObject(memory, oldBitmap); DeleteObject(bitmap); DeleteDC(memory);
      EndPaint(window, &ps); return 0;
    }
    case WM_LBUTTONDOWN: {
      POINT p{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
      if (h->OnGrip(p)) {
        h->dragging = true; SetCapture(window); InvalidateRect(window, nullptr, FALSE); return 0;
      }
      const int i = h->HitTest(p);
      if (i >= 0) { h->pressed = i; SetHot(*h, i, false); SetCapture(window); InvalidateRect(window, nullptr, FALSE); return 0; }
      break;
    }
    case WM_MOUSEMOVE: {
      POINT p{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
      if (h->dragging && GetCapture() == window && h->Owner()) {
        POINT s; GetCursorPos(&s); ScreenToClient(h->owner, &s);
        int n = h->mode == 1 ? h->base.right-s.x : h->base.bottom-s.y;
        h->size = (std::max)(120, MulDiv(n, 96, GetDpiForWindow(h->owner)));
        h->LayoutOwner(); return 0;
      }
      if (!h->tracking) {
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, window, 0};
        h->tracking = TrackMouseEvent(&t) != FALSE;
      }
      SetHot(*h, h->HitTest(p), h->OnGrip(p));
      return 0;
    }
    case WM_MOUSELEAVE:
      h->tracking = false;
      if (GetCapture() != window) SetHot(*h, -1, false);
      return 0;
    case WM_LBUTTONUP: {
      if (GetCapture() != window) break;
      POINT p{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
      const int pressed = h->pressed, over = h->HitTest(p);
      h->pressed = -1; h->dragging = false;
      ReleaseCapture();
      SetHot(*h, over, h->OnGrip(p));
      InvalidateRect(window, nullptr, FALSE);
      if (pressed >= 0 && pressed == over) {
        if (pressed == 3) h->RequestClose("close-button");
        else if (pressed != h->mode) h->Mode(pressed);
      }
      return 0;
    }
    case WM_CAPTURECHANGED:
      if (h->dragging || h->pressed >= 0) {
        h->dragging = false; h->pressed = -1; InvalidateRect(window, nullptr, FALSE);
      }
      break;
    case WM_SETCURSOR: {
      POINT p; GetCursorPos(&p); ScreenToClient(window, &p);
      if (LOWORD(lp) == HTCLIENT && (h->OnGrip(p) || h->dragging)) {
        SetCursor(LoadCursorW(nullptr, h->mode == 1 ? IDC_SIZEWE : IDC_SIZENS)); return TRUE;
      }
      if (LOWORD(lp) == HTCLIENT && h->HitTest(p) >= 0) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE;
      }
      break;
    }
    case WM_NCDESTROY:
      h->Trace("host-nc-destroy");
      h->window = nullptr; h->tip = nullptr; SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      delete anchor;
      break;
  }
  return DefWindowProcW(window, msg, wp, lp);
}
void Register() {
  static bool ready = false; if (ready) return;
  WNDCLASSW c{}; c.lpfnWndProc = HostProc; c.hInstance = GetModuleHandleW(nullptr);
  c.lpszClassName = L"RootedDevToolsV63"; c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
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
    h->UpdateTitle();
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
  HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, L"RootedDevToolsV63", L"DevTools \u00b7 ROOTED",
    WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
    r.left+40, r.top+60, 1000, 700, nullptr, nullptr, GetModuleHandleW(nullptr), &h);
  if (!window) { h->Trace("host-create-failed"); return; }
  // Same icon as the browser window (taskbar/Alt+Tab in floating mode).
  for (WPARAM kind : {WPARAM(ICON_BIG), WPARAM(ICON_SMALL)}) {
    auto icon = reinterpret_cast<HICON>(SendMessageW(main_window_, WM_GETICON, kind, 0));
    if (!icon) icon = reinterpret_cast<HICON>(GetClassLongPtrW(main_window_,
      kind == ICON_BIG ? GCLP_HICON : GCLP_HICONSM));
    if (icon) SendMessageW(window, WM_SETICON, kind, reinterpret_cast<LPARAM>(icon));
  }
  hosts[id] = h; h->Mode(lastMode); h->UpdateTitle();
  RECT bounds{}; GetClientRect(window, &bounds);
  CefWindowInfo wi;
  wi.SetAsChild(window, CefRect(h->GripX(), h->BarBottom(),
                                 (std::max)(1, int(bounds.right) - h->GripX()),
                                 (std::max)(1, int(bounds.bottom) - h->BarBottom())));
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
    h->ApplyFrameColors();
    h->ApplyFrontendTheme();
    h->UpdateTitle();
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
