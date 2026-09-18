#include "password_popup.h"
#include "design.h"
#include <algorithm>
#include <map>
#include <memory>
#include <utility>
#include "include/cef_parser.h"

namespace {
struct Popup {
  int browser_id = 0, dpi = 96; HWND owner = nullptr, edit = nullptr;
  bool suggest = false, mouse_down = false; ULONGLONG expires = 0;
  int page = 0, selected = -1; std::vector<std::string> names; std::vector<HWND> rows; HWND prev = nullptr, next = nullptr;
  HFONT font = nullptr, title_font = nullptr, row_font = nullptr; HBRUSH brush = nullptr;
  COLORREF bg = RGB(29,37,33), fg = RGB(237,242,238), muted = RGB(163,176,169), accent = RGB(182,233,199);
  std::function<void(bool, const std::string&)> saved;
  std::function<void(int)> chosen;
  int Scale(int n) const { return MulDiv(n, dpi, 96); }
  ~Popup() { if (font) DeleteObject(font); if (title_font) DeleteObject(title_font); if (row_font) DeleteObject(row_font); if (brush) DeleteObject(brush); }
};
std::map<HWND, std::shared_ptr<Popup>> windows;
COLORREF Hex(const std::string& text, COLORREF fallback) {
  if (text.size() != 7 || text[0] != '#') return fallback;
  unsigned color = 0;
  for (size_t i = 1; i < text.size(); ++i) {
    const char c = text[i]; int n = c >= '0' && c <= '9' ? c-'0' : c >= 'a' && c <= 'f' ? c-'a'+10 : c >= 'A' && c <= 'F' ? c-'A'+10 : -1;
    if (n < 0) return fallback; color = color * 16 + n;
  }
  return RGB((color >> 16) & 255, (color >> 8) & 255, color & 255);
}
void Theme(Popup& p) {
  auto value = CefParseJSON(RootedDesignJson(), JSON_PARSER_RFC);
  auto root = value && value->GetType() == VTYPE_DICTIONARY ? value->GetDictionary() : nullptr;
  auto appearance = root ? root->GetDictionary("appearance") : nullptr;
  if (appearance && appearance->GetString("theme") == "light") {
    p.bg = RGB(249,250,249); p.fg = RGB(27,35,30); p.muted = RGB(83,97,89); p.accent = RGB(34,112,69);
  }
  auto apply = [&](CefRefPtr<CefDictionaryValue> tokens) {
    if (!tokens) return;
    p.bg = Hex(tokens->GetString("surface"), p.bg); p.fg = Hex(tokens->GetString("text"), p.fg);
    p.muted = Hex(tokens->GetString("muted"), p.muted); p.accent = Hex(tokens->GetString("accent"), p.accent);
  };
  apply(root ? root->GetDictionary("tokens") : nullptr);
  auto scopes = root ? root->GetDictionary("scopes") : nullptr;
  auto popup = scopes ? scopes->GetDictionary("popup") : nullptr;
  apply(popup ? popup->GetDictionary("tokens") : nullptr);
  p.brush = CreateSolidBrush(p.bg);
  p.font = CreateFontW(-p.Scale(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
  p.title_font = CreateFontW(-p.Scale(16),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
  p.row_font = CreateFontW(-p.Scale(12),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
}
std::wstring Label(const std::string& text) {
  auto result = CefString(text).ToWString();
  for (auto& c : result) if (c < 32 || (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069)) c = L' ';
  if (result.size() > 180) result = result.substr(0,180) + L"…";
  return result;
}
void UpdateSuggestions(const std::shared_ptr<Popup>& state) {
  for(size_t i=0;i<state->rows.size();++i) {
    const size_t index=static_cast<size_t>(state->page)*8+i;
    const auto label=index<state->names.size() ? Label(state->names[index].empty()?"Без логина":state->names[index]) : L"";
    SetWindowTextW(state->rows[i],label.c_str()); ShowWindow(state->rows[i],index<state->names.size()?SW_SHOWNOACTIVATE:SW_HIDE);
    InvalidateRect(state->rows[i],nullptr,TRUE);
  }
  if(state->prev) EnableWindow(state->prev,state->page>0);
  if(state->next) EnableWindow(state->next,(static_cast<size_t>(state->page)+1)*8<state->names.size());
}
void Complete(HWND hwnd, int choice) {
  auto it = windows.find(hwnd); if (it == windows.end()) return;
  auto state = it->second; // Reentrant callbacks may destroy their owner/browser.
  std::string username;
  if (!state->suggest && choice == 1 && state->edit) {
    const int length = GetWindowTextLengthW(state->edit);
    std::wstring value(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(state->edit, value.data(), length + 1); value.resize(length);
    username = CefString(value).ToString();
  }
  auto save = std::move(state->saved); auto choose = std::move(state->chosen);
  DestroyWindow(hwnd);
  if (save) save(choice == 1, username);
  if (choose) choose(choice);
}
LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  auto it = windows.find(hwnd);
  if (it == windows.end()) return DefWindowProcW(hwnd,msg,wp,lp);
  auto state = it->second;
  switch (msg) {
    case WM_MOUSEACTIVATE: if (state->suggest) return MA_NOACTIVATE; break;
    case WM_ERASEBKGND: { RECT r{}; GetClientRect(hwnd,&r); FillRect(reinterpret_cast<HDC>(wp),&r,state->brush); return 1; }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT: SetTextColor(reinterpret_cast<HDC>(wp),state->fg); SetBkColor(reinterpret_cast<HDC>(wp),state->bg); return reinterpret_cast<LRESULT>(state->brush);
    case WM_DRAWITEM: {
      auto draw = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
      const int row = GetDlgCtrlID(draw->hwndItem) - 100;
      const bool selected = (draw->itemState & (ODS_SELECTED | ODS_FOCUS)) != 0 ||
          (state->suggest && row >= 0 && row < 8 && state->selected == state->page*8+row);
      FillRect(draw->hDC,&draw->rcItem,state->brush);
      SetTextColor(draw->hDC,selected ? state->accent : state->fg); SetBkMode(draw->hDC,TRANSPARENT);
      SelectObject(draw->hDC,row >= 0 ? state->row_font : state->font);
      wchar_t text[256]{}; GetWindowTextW(draw->hwndItem,text,256);
      RECT r = draw->rcItem; InflateRect(&r,-state->Scale(row >= 0 ? 10 : 12),0);
      DrawTextW(draw->hDC,text,-1,&r,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
      if (selected) DrawFocusRect(draw->hDC,&draw->rcItem);
      return TRUE;
    }
    case WM_COMMAND:
      if (HIWORD(wp) == BN_CLICKED) {
        const int id = LOWORD(wp);
        if(state->suggest && (id==10 || id==11)) {
          const int last = static_cast<int>((state->names.size()-1)/8);
          state->page=(std::max)(0,(std::min)(last,state->page+(id==10?-1:1)));
          if(state->selected>=0)state->selected=state->page*8;
          UpdateSuggestions(state); return 0;
        }
        if (id == 1 || id == 2 || id >= 100) { Complete(hwnd,state->suggest ? state->page*8+id-100 : id == 1 ? 1 : -1); return 0; }
      }
      break;
    case WM_KEYDOWN: if (wp == VK_ESCAPE) { Complete(hwnd,-1); return 0; } break;
    case WM_CLOSE: Complete(hwnd,-1); return 0;
    case WM_TIMER: {
      POINT cursor{}; GetCursorPos(&cursor); RECT r{}; GetWindowRect(hwnd,&r);
      const HWND foreground = GetForegroundWindow();
      const bool down=(GetAsyncKeyState(VK_LBUTTON) & 0x8000)!=0, pressed=down && !state->mouse_down; state->mouse_down=down;
      if (!IsWindow(state->owner) || IsIconic(state->owner) || GetTickCount64() >= state->expires ||
          GetAncestor(foreground,GA_ROOTOWNER) != GetAncestor(state->owner,GA_ROOTOWNER) ||
          (pressed && !PtInRect(&r,cursor))) Complete(hwnd,-1);
      return 0;
    }
    case WM_NCDESTROY: windows.erase(hwnd); break;
  }
  return DefWindowProcW(hwnd,msg,wp,lp);
}
HWND Create(int id, HWND owner, const RECT& anchor, bool suggest, int height, int width = 352) {
  RootedPasswordClosePopup(id,suggest);
  static ATOM atom = 0;
  if (!atom) { WNDCLASSW wc{}; wc.lpfnWndProc = Proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"ROOTED.PasswordPopup"; wc.hCursor = LoadCursorW(nullptr,IDC_ARROW); atom = RegisterClassW(&wc); }
  auto state = std::make_shared<Popup>(); state->browser_id = id; state->owner = owner; state->suggest = suggest;
  state->mouse_down=(GetAsyncKeyState(VK_LBUTTON) & 0x8000)!=0;
  state->dpi = static_cast<int>(GetDpiForWindow(owner)); if (!state->dpi) state->dpi = 96;
  state->expires = GetTickCount64() + (suggest ? 15000 : 60000); Theme(*state);
  MONITORINFO monitor{sizeof(monitor)}; GetMonitorInfoW(MonitorFromRect(&anchor,MONITOR_DEFAULTTONEAREST),&monitor);
  const int w = state->Scale(width), h = state->Scale(height);
  int x = (std::max)(static_cast<int>(monitor.rcWork.left),(std::min)(static_cast<int>(anchor.left),static_cast<int>(monitor.rcWork.right)-w));
  int y = anchor.bottom + state->Scale(4);
  if (y+h > monitor.rcWork.bottom) y = (std::max)(static_cast<int>(monitor.rcWork.top),static_cast<int>(anchor.top)-h-state->Scale(4));
  HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | (suggest ? WS_EX_NOACTIVATE : 0),L"ROOTED.PasswordPopup",L"ROOTED — Пароли",WS_POPUP|WS_BORDER,
      x,y,w,h,owner,nullptr,GetModuleHandleW(nullptr),nullptr);
  if (!hwnd) return nullptr;
  windows[hwnd] = state; SetTimer(hwnd,1,150,nullptr); return hwnd;
}
// A standard BUTTON calls SetFocus on mouse-down even inside a
// WS_EX_NOACTIVATE popup. That steals the web field's focus and invalidates
// the private renderer probe before the chosen account can be filled.
// Intercept only pointer activation; keep native owner drawing and commands.
std::map<HWND,WNDPROC> choice_procs;
LRESULT CALLBACK ChoiceProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
  auto it=choice_procs.find(hwnd);
  if(it==choice_procs.end())return DefWindowProcW(hwnd,msg,wp,lp);
  const auto original=it->second;
  switch(msg) {
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_LBUTTONDOWN:
      if(IsWindowEnabled(hwnd)){SetCapture(hwnd);SendMessageW(hwnd,BM_SETSTATE,TRUE,0);}
      return 0; // Do not let BUTTON change the focused CEF window.
    case WM_LBUTTONUP: {
      if(GetCapture()!=hwnd)return 0;
      ReleaseCapture();SendMessageW(hwnd,BM_SETSTATE,FALSE,0);
      POINT point{static_cast<short>(LOWORD(lp)),static_cast<short>(HIWORD(lp))};
      RECT bounds{};GetClientRect(hwnd,&bounds);
      if(IsWindowEnabled(hwnd)&&PtInRect(&bounds,point))
        SendMessageW(GetParent(hwnd),WM_COMMAND,MAKEWPARAM(GetDlgCtrlID(hwnd),BN_CLICKED),reinterpret_cast<LPARAM>(hwnd));
      return 0;
    }
    case WM_CAPTURECHANGED:SendMessageW(hwnd,BM_SETSTATE,FALSE,0);break;
    case WM_NCDESTROY:choice_procs.erase(hwnd);break;
  }
  return CallWindowProcW(original,hwnd,msg,wp,lp);
}
HWND Control(HWND parent, const wchar_t* type, const std::wstring& text, DWORD style, int id, int x, int y, int w, int h, bool title=false) {
  auto p = windows.at(parent);
  HWND child = CreateWindowExW(0,type,text.c_str(),WS_CHILD|WS_VISIBLE|style,p->Scale(x),p->Scale(y),p->Scale(w),p->Scale(h),parent,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
  if(child && p->suggest && (style & BS_OWNERDRAW)) {
    auto original=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(child,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&ChoiceProc)));
    if(original)choice_procs[child]=original;
  }
  SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(title?p->title_font:p->font),TRUE); return child;
}
}
void RootedPasswordClosePopup(int browser_id, bool suggestions_only) {
  std::vector<HWND> close;
  for (const auto& [hwnd,state] : windows) if (state->browser_id == browser_id && (!suggestions_only || state->suggest)) close.push_back(hwnd);
  // Programmatic cancellation never commits or invokes the caller again.
  for (auto hwnd : close) DestroyWindow(hwnd);
}
void RootedPasswordSavePopup(int id, HWND owner, const RECT& anchor, const std::string& site,
    const std::string& username, std::function<void(bool,const std::string&)> completion) {
  HWND hwnd = Create(id,owner,anchor,false,234);
  if (!hwnd) { completion(false,""); return; }
  windows.at(hwnd)->saved = std::move(completion);
  Control(hwnd,L"STATIC",L"Сохранить пароль?",SS_LEFT,0,18,14,316,26,true);
  Control(hwnd,L"STATIC",Label(site),SS_LEFT|SS_ENDELLIPSIS|SS_NOPREFIX,0,18,46,316,23);
  Control(hwnd,L"STATIC",L"Логин (необязательно)",SS_LEFT,0,18,80,316,22);
  auto edit = Control(hwnd,L"EDIT",CefString(username).ToWString(),WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,3,18,105,316,31);
  SendMessageW(edit,EM_SETLIMITTEXT,1024,0); windows.at(hwnd)->edit = edit;
  Control(hwnd,L"STATIC",site.rfind("http://",0)==0 ? L"HTTP · соединение не зашифровано" : L"Только на этом устройстве · ROOTED",SS_LEFT,0,18,149,316,23);
  Control(hwnd,L"BUTTON",L"Не сейчас",WS_TABSTOP|BS_OWNERDRAW,2,18,183,142,34);
  Control(hwnd,L"BUTTON",L"Сохранить",WS_TABSTOP|BS_OWNERDRAW,1,178,183,156,34);
  ShowWindow(hwnd,SW_SHOWNOACTIVATE); UpdateWindow(hwnd);
}
bool RootedPasswordSuggestPopup(int id, HWND owner, const RECT& anchor, const std::string& site, const std::vector<std::string>& usernames, std::function<void(int)> choose) {
  if (usernames.empty()) return false;
  const int count = (std::min)(static_cast<int>(usernames.size()),8);
  (void)site;  // Compact autofill list: rows only, no header, like mainstream browsers.
  HWND hwnd = Create(id,owner,anchor,true,4+count*28+(usernames.size()>8?30:0),324);
  if (!hwnd) return false;
  auto state=windows.at(hwnd); state->chosen = std::move(choose); state->names=usernames;
  for (int i=0;i<count;++i) state->rows.push_back(Control(hwnd,L"BUTTON",L"",WS_TABSTOP|BS_OWNERDRAW,100+i,4,2+i*28,316,28));
  if(usernames.size()>8) {
    state->prev=Control(hwnd,L"BUTTON",L"‹ Назад",WS_TABSTOP|BS_OWNERDRAW,10,4,2+count*28,154,26);
    state->next=Control(hwnd,L"BUTTON",L"Далее ›",WS_TABSTOP|BS_OWNERDRAW,11,162,2+count*28,158,26);
  }
  UpdateSuggestions(state);
  ShowWindow(hwnd,SW_SHOWNOACTIVATE); UpdateWindow(hwnd);
  return true;
}
bool RootedPasswordSuggestKey(int browser_id, const std::string& key) {
  for (const auto& [hwnd,state] : windows) {
    if (state->browser_id!=browser_id || !state->suggest || state->names.empty()) continue;
    if (key=="Enter") {
      if(state->selected<0)return false;
      const int choice=state->selected; Complete(hwnd,choice); return true;
    }
    const int count=static_cast<int>(state->names.size());
    if(key=="ArrowDown")state->selected=(state->selected+1)%count;
    else if(key=="ArrowUp")state->selected=state->selected<0?count-1:(state->selected+count-1)%count;
    else return false;
    state->page=state->selected/8; UpdateSuggestions(state); return true;
  }
  return false;
}
