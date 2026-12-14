#include "process_lifecycle.h"
#include "desktop_services.h"
#include "app_bound.h"
#include "automation.h"
#include "modules.h"
#include "storage.h"
#include "design.h"
#include "jumplist.h"
#include "mcp.h"
#include "installer_integration.h"
#include "ui_profile.h"
#include <windows.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")

#include <shlobj.h>
#include <shellapi.h>
#include <shobjidl.h>
#pragma comment(lib, "ole32.lib")

#include <filesystem>
#include <algorithm>
#include <string>
#include <fstream>
#include <cwctype>
#include <set>
#include <vector>
#include <cmath>
#include <mutex>


HINSTANCE g_hInstance = nullptr;
std::wstring g_rootedTaskIconPath;  // current custom logo .ico (jump list tasks reuse it)
// IO-thread readers must not touch the UI-thread taskbar path directly.
namespace {
std::mutex g_rootedUiIconMutex;
std::wstring g_rootedUiIconPath;
}
std::wstring RootedCurrentIconPath() {
  std::lock_guard<std::mutex> lock(g_rootedUiIconMutex);
  return g_rootedUiIconPath;
}
void RootedJumpListTouch();
COLORREF RootedParseColor(const std::string& value,COLORREF fallback){if(value.size()!=7||value[0]!='#')return fallback;char*end=nullptr;long rgb=strtol(value.c_str()+1,&end,16);if(!end||*end)return fallback;return RGB((rgb>>16)&255,(rgb>>8)&255,rgb&255);}
// Dynamic logo icon: multi-size .ico (16…256 px) rendered from the master
// resource, with an anti-aliased rounded-square shape, so shortcuts, Start and
// the taskbar stay sharp at any DPI instead of upscaling one 32 px frame.
struct RootedIconFrame { int size = 0; std::string dib; };
static const int kRootedIconSizes[] = {16, 20, 24, 32, 40, 48, 64, 256};
// Share of a pixel covered by the rounded square (4x4 supersampling).
double RootedIconShapeCoverage(int x, int y, int size) {
  const double s = size / 32.0, lo = 2 * s, hi = 30 * s, r = 7.5 * s;int hit = 0;
  for (int sy = 0; sy < 4; ++sy) for (int sx = 0; sx < 4; ++sx) {
    const double px = x + (sx + 0.5) / 4.0, py = y + (sy + 0.5) / 4.0;if (px < lo || px > hi || py < lo || py > hi) continue;
    const double cx = (std::clamp)(px, lo + r, hi - r), cy = (std::clamp)(py, lo + r, hi - r), dx = px - cx, dy = py - cy;if (dx * dx + dy * dy <= r * r) ++hit;
  }
  return hit / 16.0;
}
// Master logo at the requested size as top-down 0xAARRGGBB pixels.
bool RootedLoadMasterPixels(int size, std::vector<DWORD>& out) {
  HICON icon = (HICON)LoadImageW(g_hInstance, MAKEINTRESOURCEW(2), IMAGE_ICON, size, size, 0);
  if (!icon) icon = (HICON)LoadImageW(g_hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, 0);
  if (!icon) return false;
  ICONINFO ii{};if (!GetIconInfo(icon, &ii)) { DestroyIcon(icon); return false; }
  BITMAPINFO bi{};bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);bi.bmiHeader.biWidth = size;bi.bmiHeader.biHeight = -size;bi.bmiHeader.biPlanes = 1;bi.bmiHeader.biBitCount = 32;bi.bmiHeader.biCompression = BI_RGB;
  out.assign(size_t(size) * size, 0);HDC dc = GetDC(nullptr);
  bool ok = ii.hbmColor && GetDIBits(dc, ii.hbmColor, 0, size, out.data(), &bi, DIB_RGB_COLORS) == size;
  if (ok && std::none_of(out.begin(), out.end(), [](DWORD p) { return (p >> 24) != 0; })) {
    // Legacy icon without alpha: transparency comes from the AND mask.
    std::vector<DWORD> mask(out.size(), 0);BITMAPINFO mb = bi;
    if (ii.hbmMask && GetDIBits(dc, ii.hbmMask, 0, size, mask.data(), &mb, DIB_RGB_COLORS) == size)
      for (size_t i = 0; i < out.size(); ++i) out[i] = (mask[i] & 0xFFFFFF) ? 0 : (out[i] | 0xFF000000);
    else for (auto& p : out) p |= 0xFF000000;
  }
  ReleaseDC(nullptr, dc);if (ii.hbmColor) DeleteObject(ii.hbmColor);if (ii.hbmMask) DeleteObject(ii.hbmMask);DestroyIcon(icon);return ok;
}
// One frame: logo tinted with the foreground over the background, clipped by the shape. Returns an ICO image (DIB).
std::string RootedRenderIconFrame(int size, COLORREF foreground, COLORREF background) {
  std::vector<DWORD> master;if (!RootedLoadMasterPixels(size, master)) return {};
  std::vector<DWORD> px(master.size(), 0);
  for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
    const double coverage = RootedIconShapeCoverage(x, y, size);if (coverage <= 0) continue;
    const DWORD p = master[size_t(y) * size + x];const double a = (p >> 24) / 255.0;
    const double lum = (((p >> 16) & 255) * 54 + ((p >> 8) & 255) * 183 + (p & 255) * 19) / 256.0;
    auto mix = [&](int fg, int bg) { const double tint = fg * .78 + lum * .22;return DWORD((std::clamp)(int(tint * a + bg * (1 - a) + .5), 0, 255)); };
    px[size_t(y) * size + x] = (DWORD(coverage * 255 + .5) << 24) | (mix(GetRValue(foreground), GetRValue(background)) << 16) | (mix(GetGValue(foreground), GetGValue(background)) << 8) | mix(GetBValue(foreground), GetBValue(background));
  }
  const DWORD maskRow = DWORD((size + 31) / 32) * 4;BITMAPINFOHEADER header{};header.biSize = sizeof(header);header.biWidth = size;header.biHeight = size * 2;header.biPlanes = 1;header.biBitCount = 32;header.biCompression = BI_RGB;header.biSizeImage = DWORD(size) * size * 4 + maskRow * size;
  std::string dib(reinterpret_cast<const char*>(&header), sizeof(header));
  for (int y = size - 1; y >= 0; --y) dib.append(reinterpret_cast<const char*>(px.data() + size_t(y) * size), size_t(size) * 4);
  dib.append(size_t(maskRow) * size, '\0');return dib;
}
// 8.9.10.15 (owner: «Отменить» в Дизайне не возвращает цвет иконки на панели
// задач): going back to a colour pair already used in this run pointed the
// shortcut at a path Explorer had cached, and the pinned button kept the
// newer picture. A pair seen before in this process gets a fresh file name
// (-r<tick>); old -r files beyond the newest few are removed.
std::wstring RootedWriteDynamicIconFile(const std::vector<RootedIconFrame>& frames, COLORREF foreground, COLORREF background) {
  static std::set<unsigned long long> used;static std::wstring lastPath;static unsigned long long lastKey=~0ull;
  const unsigned long long key=(static_cast<unsigned long long>(foreground&0xffffffUL)<<24)|(background&0xffffffUL);
  if(key==lastKey&&!lastPath.empty())return lastPath;
  const bool revisit=used.count(key)>0;
  if (frames.empty()) return L"";
  PWSTR local=nullptr;if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,KF_FLAG_CREATE,nullptr,&local)))return L"";
  std::filesystem::path folder=std::filesystem::path(local)/L"Rooted"/L"dynamic-icons";CoTaskMemFree(local);std::error_code ec;std::filesystem::create_directories(folder,ec);if(ec)return L"";
  // New file name per format version: Explorer caches icons by path.
  wchar_t name[96]{};swprintf_s(name,L"rooted-v2-%06lx-%06lx.ico",static_cast<unsigned long>(foreground)&0xffffffUL,static_cast<unsigned long>(background)&0xffffffUL);auto path=folder/name;
  if(revisit){
    wchar_t fresh[128]{};swprintf_s(fresh,L"rooted-v2-%06lx-%06lx-r%llx.ico",static_cast<unsigned long>(foreground)&0xffffffUL,static_cast<unsigned long>(background)&0xffffffUL,static_cast<unsigned long long>(GetTickCount64()));path=folder/fresh;
    std::vector<std::pair<std::filesystem::file_time_type,std::filesystem::path>> olds;
    for(std::filesystem::directory_iterator it(folder,ec),end;!ec&&it!=end;it.increment(ec)){const std::wstring n=it->path().filename().wstring();if(n.find(L"-r")!=std::wstring::npos&&it->path().extension()==L".ico"&&it->path()!=lastPath){std::error_code tec;olds.emplace_back(std::filesystem::last_write_time(it->path(),tec),it->path());}}
    std::sort(olds.begin(),olds.end(),[](const auto& a,const auto& b){return a.first>b.first;});
    for(size_t i=4;i<olds.size();++i){std::error_code rec;std::filesystem::remove(olds[i].second,rec);}
  }
  used.insert(key);lastKey=key;
  if (!revisit && std::filesystem::exists(path, ec) && std::filesystem::file_size(path, ec) > 0 && !ec) { lastPath=path.wstring(); return lastPath; }
  std::string blob;auto w16 = [&](WORD v) { blob.append(reinterpret_cast<const char*>(&v), sizeof(v)); };auto w32 = [&](DWORD v) { blob.append(reinterpret_cast<const char*>(&v), sizeof(v)); };
  w16(0);w16(1);w16(WORD(frames.size()));DWORD offset = DWORD(6 + 16 * frames.size());
  for (const auto& f : frames) { blob.push_back(char(f.size >= 256 ? 0 : f.size));blob.push_back(char(f.size >= 256 ? 0 : f.size));blob.push_back(0);blob.push_back(0);w16(1);w16(32);w32(DWORD(f.dib.size()));w32(offset);offset += DWORD(f.dib.size()); }
  for (const auto& f : frames) blob += f.dib;
  std::filesystem::path tmp = path;tmp += L".tmp";
  { std::ofstream out(tmp, std::ios::binary | std::ios::trunc);if (!out) return L"";out.write(blob.data(), std::streamsize(blob.size()));out.close();if (!out) { std::filesystem::remove(tmp, ec);return L""; } }
  if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) { std::filesystem::remove(tmp, ec);lastKey=~0ull;return L""; }
  lastPath=path.wstring();
  return lastPath;
}
// Window icon from the nearest frame not smaller than the requested size.
HICON RootedIconFromFrames(const std::vector<RootedIconFrame>& frames, int px) {
  const RootedIconFrame* best = nullptr;
  for (const auto& f : frames) if (f.size >= px && (!best || f.size < best->size)) best = &f;
  if (!best && !frames.empty()) best = &frames.back();
  if (!best) return nullptr;
  return CreateIconFromResourceEx(reinterpret_cast<PBYTE>(const_cast<char*>(best->dib.data())), DWORD(best->dib.size()), TRUE, 0x00030000, px, px, LR_DEFAULTCOLOR);
}
// Window DPI without a hard dependency on the Windows 10 SDK target version.
void RootedWindowIconSizes(HWND hwnd, int* bigPx, int* smallPx) {
  using DpiForWindow = UINT(WINAPI*)(HWND);using MetricsForDpi = int(WINAPI*)(int, UINT);
  HMODULE user = GetModuleHandleW(L"user32.dll");
  auto dpiFor = user ? reinterpret_cast<DpiForWindow>(GetProcAddress(user, "GetDpiForWindow")) : nullptr;
  auto metricsFor = user ? reinterpret_cast<MetricsForDpi>(GetProcAddress(user, "GetSystemMetricsForDpi")) : nullptr;
  const UINT dpi = dpiFor ? dpiFor(hwnd) : 0;
  if (dpi && metricsFor) { *bigPx = metricsFor(SM_CXICON, dpi);*smallPx = metricsFor(SM_CXSMICON, dpi); }
  else { *bigPx = GetSystemMetrics(SM_CXICON);*smallPx = GetSystemMetrics(SM_CXSMICON); }
  if (*bigPx <= 0) *bigPx = 32;if (*smallPx <= 0) *smallPx = 16;
}
void RootedUpdatePinnedTaskbarIcon(const std::wstring& iconPath) {
  if(iconPath.empty())return;static std::wstring last;if(last==iconPath)return;last=iconPath;PWSTR roaming=nullptr;if(FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData,KF_FLAG_DEFAULT,nullptr,&roaming)))return;
  std::filesystem::path folder=std::filesystem::path(roaming)/L"Microsoft"/L"Internet Explorer"/L"Quick Launch"/L"User Pinned"/L"TaskBar";CoTaskMemFree(roaming);wchar_t executable[MAX_PATH]{};GetModuleFileNameW(nullptr,executable,MAX_PATH);std::error_code ec;
  for(std::filesystem::directory_iterator it(folder,ec),end;!ec&&it!=end;it.increment(ec)){if(it->path().extension()!=L".lnk")continue;IShellLinkW* link=nullptr;if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))))continue;IPersistFile* persist=nullptr;bool changed=false;
    if(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist)))&&SUCCEEDED(persist->Load(it->path().c_str(),STGM_READWRITE))){wchar_t target[MAX_PATH]{};link->GetPath(target,MAX_PATH,nullptr,SLGP_RAWPATH);std::wstring stem=it->path().stem().wstring();std::transform(stem.begin(),stem.end(),stem.begin(),[](wchar_t c){return static_cast<wchar_t>(std::towlower(c));});if(_wcsicmp(target,executable)==0||stem.find(L"rooted")!=std::wstring::npos){link->SetIconLocation(iconPath.c_str(),0);changed=SUCCEEDED(persist->Save(nullptr,TRUE));}}
    if(persist)persist->Release();link->Release();if(changed)SHChangeNotify(SHCNE_UPDATEITEM,SHCNF_PATHW|SHCNF_FLUSHNOWAIT,it->path().c_str(),nullptr);
  }
}

void RootedRefreshTaskbarIcon(HWND hwnd) {
  if(!hwnd)return;std::string mode=RootedStorage::Setting("logoMode"),themeForeground,themeBackground;RootedDesignIconPalette(&themeForeground,&themeBackground);COLORREF foreground=RootedParseColor(RootedStorage::Setting("logoForeground"),RGB(182,233,199));COLORREF background=RootedParseColor(RootedStorage::Setting("logoBackground"),RGB(19,25,22));
  if(mode.empty()||mode=="theme"){foreground=RootedParseColor(themeForeground,RGB(182,233,199));background=RootedParseColor(themeBackground,RGB(19,25,22));}
  if(mode=="timeOfDay"){SYSTEMTIME st{};GetLocalTime(&st);if(st.wHour<7||st.wHour>=22){foreground=RGB(105,137,218);background=RGB(10,14,28);}else if(st.wHour<11){foreground=RGB(241,179,141);background=RGB(39,25,20);}else if(st.wHour>=16){foreground=RGB(239,143,174);background=RGB(40,18,29);}}
  if(mode=="state"){LONG_PTR busy=GetWindowLongPtrW(hwnd,GWLP_USERDATA)?GetPropW(hwnd,L"RootedDownloadBusy")!=nullptr:0;if(busy)foreground=RGB(106,198,255);}
  static std::vector<RootedIconFrame> frames;static COLORREF framesForeground=0,framesBackground=0;static bool framesReady=false;
  if(!framesReady||framesForeground!=foreground||framesBackground!=background){std::vector<RootedIconFrame> next;for(int size:kRootedIconSizes){std::string dib=RootedRenderIconFrame(size,foreground,background);if(!dib.empty())next.push_back({size,std::move(dib)});}if(next.empty())return;frames.swap(next);framesForeground=foreground;framesBackground=background;framesReady=true;}
  std::wstring pinnedIcon=RootedWriteDynamicIconFile(frames,foreground,background);const bool iconChanged=!pinnedIcon.empty()&&pinnedIcon!=g_rootedTaskIconPath;const std::wstring previousIconPath=g_rootedTaskIconPath;if(iconChanged){g_rootedTaskIconPath=pinnedIcon;RootedJumpListTouch();}
  if (!pinnedIcon.empty()) {
    std::lock_guard<std::mutex> lock(g_rootedUiIconMutex);
    g_rootedUiIconPath = pinnedIcon;
  }
  int bigSize=32,smallSize=16;RootedWindowIconSizes(hwnd,&bigSize,&smallSize);HICON icon=RootedIconFromFrames(frames,bigSize);if(!icon)return;HICON iconSm=RootedIconFromFrames(frames,smallSize);if(!iconSm)iconSm=CopyIcon(icon);
  auto previous=(HICON)GetPropW(hwnd,L"RootedDynamicIcon");auto previousSm=(HICON)GetPropW(hwnd,L"RootedDynamicIconSm");SendMessageW(hwnd,WM_SETICON,ICON_BIG,(LPARAM)icon);SendMessageW(hwnd,WM_SETICON,ICON_SMALL,(LPARAM)iconSm);
  static HICON classIcon=nullptr,classIconSm=nullptr;HICON classCopy=CopyIcon(icon);if(classCopy){SetClassLongPtrW(hwnd,GCLP_HICON,(LONG_PTR)classCopy);if(classIcon)DestroyIcon(classIcon);classIcon=classCopy;}HICON classCopySm=iconSm?CopyIcon(iconSm):nullptr;if(classCopySm){SetClassLongPtrW(hwnd,GCLP_HICONSM,(LONG_PTR)classCopySm);if(classIconSm)DestroyIcon(classIconSm);classIconSm=classCopySm;}
  ITaskbarList3*taskbar=nullptr;if(SUCCEEDED(CoCreateInstance(CLSID_TaskbarList,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&taskbar)))){if(SUCCEEDED(taskbar->HrInit()))taskbar->SetOverlayIcon(hwnd,nullptr,L"");taskbar->Release();}RootedSetWindowTaskbarIcon(hwnd,pinnedIcon);RootedUpdatePinnedTaskbarIcon(pinnedIcon);RootedUpdateShortcutIcons(pinnedIcon);
  // The taskbar keeps the image it extracted for a pinned/launch shortcut until
  // the shell says that image changed: invalidate the previous logo file (and
  // the exe icon used before the first dynamic logo) so the button re-resolves
  // through the updated shortcut immediately instead of on the next Explorer refresh.
  if(iconChanged){wchar_t exePath[MAX_PATH]{};GetModuleFileNameW(nullptr,exePath,MAX_PATH);for(const std::wstring& stale:{previousIconPath,std::wstring(exePath)}){if(stale.empty())continue;const int image=Shell_GetCachedImageIndexW(stale.c_str(),0,0);if(image>=0)SHUpdateImageW(stale.c_str(),0,0,image);}}
  SetPropW(hwnd,L"RootedDynamicIcon",icon);if(iconSm)SetPropW(hwnd,L"RootedDynamicIconSm",iconSm);if(previous&&previous!=icon)DestroyIcon(previous);if(previousSm&&previousSm!=iconSm)DestroyIcon(previousSm);if(iconChanged)SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST|SHCNF_FLUSHNOWAIT,nullptr,nullptr);
}


// windowsx.h's coordinate macros, defined locally to avoid its GetNextSibling
// macro colliding with cef_dom.h.
#undef GET_X_LPARAM
#define GET_X_LPARAM(lp) ((int)(short)LOWORD(lp))
#undef GET_Y_LPARAM
#define GET_Y_LPARAM(lp) ((int)(short)HIWORD(lp))

#include "include/cef_app.h"
#include "include/cef_command_line.h"

#include "rooted_app.h"
#include "shell.h"
#include "session_osr.h"
#include "osr_surface.h"
#include "osr_crt.h"
#include "omnibox.h"
#include "ai.h"
#include "devtools.h"
#include "shields.h"
#include "tab_drag.h"

namespace {

LRESULT CALLBACK RootedWndProc(HWND hwnd, UINT msg, WPARAM wparam,
                               LPARAM lparam);

constexpr ULONG_PTR kRootedCopyDataMagic = 0x524F4F54;  // 'ROOT'

int g_cascade = 0;

std::string WideToUtf8(const std::wstring& w) {
  if (w.empty()) {
    return "";
  }
  int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                nullptr, 0, nullptr, nullptr);
  std::string s(n, '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                        s.data(), n, nullptr, nullptr);
  return s;
}

std::wstring GetRootedDataDir() {
  std::wstring dir;
  PWSTR local_app_data = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr,
                                     &local_app_data))) {
    dir = std::wstring(local_app_data) + L"\\Rooted";
    CoTaskMemFree(local_app_data);
  }
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  return dir;
}

// BUGS-r8955 §6: CefSettings.background_color is fixed before storage/Design
// load, so it used to be the hard-coded default green-dark surface (visible on
// launch and for the first frame of new views). The last themed surface is
// cached in a tiny plain file and read back with no CEF dependency.
unsigned int RootedBootSurfaceFallback() {
  std::ifstream in(GetRootedDataDir() + L"\\boot-surface.txt");
  std::string hex;
  if (in >> hex && hex.size() == 8 && hex.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos) {
    const unsigned long v = std::stoul(hex, nullptr, 16);
    return static_cast<unsigned int>(v) | 0xFF000000u;
  }
  return CefColorSetARGB(255, 19, 25, 22);
}
void RootedRememberBootSurface(unsigned int argb) {
  char hex[9] = {};
  ::sprintf_s(hex, "%08X", argb | 0xFF000000u);
  if (RootedBootSurfaceFallback() == (argb | 0xFF000000u)) return;
  std::ofstream out(GetRootedDataDir() + L"\\boot-surface.txt", std::ios::trunc);
  out << hex;
}

void EnsureWindowClass(HINSTANCE hInstance) {
  static bool registered = false;
  if (registered) {
    return;
  }
  WNDCLASSEXW wc = {sizeof(wc)};
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = &RootedWndProc;
  wc.hInstance = hInstance;
  wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
  wc.hIcon = (HICON)::LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                32, 32, LR_DEFAULTSIZE);
  wc.hIconSm = (HICON)::LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   16, 16, LR_DEFAULTSIZE);
  // Фон окна под тему (BUGS-r8952 §1): захардкоженная тёмная кисть давала вспышку
  // до первого кадра CEF при светлой теме/кастомных токенах. RootedThemeSurfaceArgb()
  // уже учитывает тему, системный режим и Design-токены; вызывается после
  // CefInitialize, libcef загружен. Регистрируется один раз — стартового кадра
  // достаточно: дальше клиентскую область полностью перекрывает CEF.
  const unsigned int boot_bg = RootedThemeSurfaceArgb();
  RootedRememberBootSurface(boot_bg);
  wc.hbrBackground = ::CreateSolidBrush(
      RGB((boot_bg >> 16) & 255, (boot_bg >> 8) & 255, boot_bg & 255));
  wc.lpszClassName = L"RootedMainWindow";
  ::RegisterClassExW(&wc);
  registered = true;
}

// One browser window = one custom-chrome Win32 window + one RootedShell
// (chrome UI browser + its tabs). Called for the first window at startup and
// for every second-launch handoff.
HWND CreateRootedWindow(const std::wstring& url, int show_cmd, bool empty = false, const POINT* point = nullptr, bool incognito = false) {
  EnsureWindowClass(g_hInstance);

  RECT workarea;
  ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &workarea, 0);
  if(point){MONITORINFO mi{sizeof(mi)};if(GetMonitorInfoW(MonitorFromPoint(*point,MONITOR_DEFAULTTONEAREST),&mi))workarea=mi.rcWork;}
  const int wa_w = workarea.right - workarea.left;
  const int wa_h = workarea.bottom - workarea.top;
  // Start at ~85% of the workarea so that maximize visibly grows the window.
  const bool small_screen = wa_w < 1100 || wa_h < 620;
  const int width = small_screen ? wa_w : wa_w * 85 / 100;
  const int height = small_screen ? wa_h : wa_h * 85 / 100;
  const int x = point?(std::clamp)(int(point->x)-80,int(workarea.left),int(workarea.right)-width):workarea.left+(wa_w-width)/2;
  const int y = point?(std::clamp)(int(point->y)-16,int(workarea.top),int(workarea.bottom)-height):workarea.top+(wa_h-height)/2;
  const int offset = point?0:(g_cascade++ % 4) * 36;

  HWND hwnd = ::CreateWindowExW(
      0, L"RootedMainWindow", L"Rooted",
      WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x + offset, y + offset, width,
      height, nullptr, nullptr, g_hInstance, nullptr);

  if(!hwnd)return nullptr;
  // Force the (customized) WM_NCCALCSIZE to run once, then apply the final
  // geometry. Without this the frame lingers until the first real resize.
  ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED |
                     SWP_NOACTIVATE);
  ::SetWindowPos(hwnd, nullptr, x + offset, y + offset, width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);

  RootedShell* shell = new RootedShell();
  shell->SetIncognito(incognito);
  if (incognito) ::SetWindowTextW(hwnd, L"Rooted — приватное окно");
  shell->Init(hwnd);
  if (!url.empty()) {
    shell->NewTab(WideToUtf8(url));
  } else if (incognito) {
    shell->NewTab("");  // a private window never offers the saved session
  } else if (!empty) {
    const auto saved = RootedShell::LoadSavedSession();
    shell->NewTab("");  // always show a usable new-tab page immediately
    if (!saved.empty()) shell->PromptRestoreSession(saved);
  }
  ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(shell));
  ::SetTimer(hwnd,0x524C,60000,nullptr);

  ::ShowWindow(hwnd, show_cmd);
  ::UpdateWindow(hwnd);
  // Explorer creates the taskbar button when the window becomes visible. Set
  // the generated icon afterwards so the live button does not keep the class
  // resource that was present during CreateWindowEx.
  RootedRefreshTaskbarIcon(hwnd);
  ::RedrawWindow(hwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE | RDW_NOERASE);
  ::SetForegroundWindow(hwnd);
  return hwnd;
}

LRESULT CALLBACK RootedWndProc(HWND hwnd, UINT msg, WPARAM wparam,
                               LPARAM lparam) {
  auto* shell = reinterpret_cast<RootedShell*>(
      ::GetWindowLongPtrW(hwnd, GWLP_USERDATA));

  switch (msg) {
    case WM_ERASEBKGND: {
      // BUGS-r8953 §2: фон перерисовки — из живой темы, а не захардкоженный
      // тёмный. Класс окна красится один раз при регистрации, а ERASEBKGND
      // прилетает на каждый ресайз/показ — хардкод давал вспышку тёмного при
      // светлой теме и кастомных Design-токенах.
      RECT r; ::GetClientRect(hwnd,&r);
      const unsigned int erase_bg = RootedThemeSurfaceArgb();
      HBRUSH b=::CreateSolidBrush(
          RGB((erase_bg >> 16) & 255, (erase_bg >> 8) & 255, erase_bg & 255));
      ::FillRect(reinterpret_cast<HDC>(wparam),&r,b); ::DeleteObject(b);
      return 1;
    }
    case WM_DPICHANGED: {
      auto r=reinterpret_cast<RECT*>(lparam);
      ::SetWindowPos(hwnd,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);
      if(shell){if(shell->IsFullscreen())shell->ApplyFullscreen();else shell->Layout();}
      return 0;
    }
    case WM_KEYDOWN:
      if(shell && wparam==VK_F11){if(!(lparam&(1L<<30)))shell->ToggleFullscreen();return 0;}
      break;
    case WM_DISPLAYCHANGE:
      if(shell&&shell->IsFullscreen())shell->ApplyFullscreen();break;
    case WM_NCCALCSIZE: {
      if(shell&&shell->IsFullscreen())return 0;
      // Custom chrome with NATIVE resize borders: the client rect is inset by
      // the frame padding on left/right/bottom (DefWindowProc then provides
      // resize zones + cursors there), while the top stays flush with the
      // window so our tab strip sits at the very top. When maximized the
      // window inflates past the monitor on all sides, so inset all four.
      if (wparam) {
        auto* rc = reinterpret_cast<LPRECT>(lparam);
        const int pad = ::GetSystemMetrics(SM_CXFRAME) +
                        ::GetSystemMetrics(SM_CXPADDEDBORDER);
        rc->left += pad;
        rc->right -= pad;
        rc->bottom -= pad;
        if (::IsZoomed(hwnd)) {
          rc->top += pad;
        }
        return 0;
      }
      break;
    }
    case WM_COPYDATA: {
      // Handoff from a second rooted.exe launch: open a new window with our
      // own shell (like Brave does), never a chrome-style window.
      auto* cds = reinterpret_cast<COPYDATASTRUCT*>(lparam);
      // A hidden window of a closing ROOTED must not adopt the new launch
      // (DOWNLOADS-STALL-ANALYSIS, cause C): hand it to a live window, or
      // refuse so the new rooted.exe waits for this process to exit.
      if (shell && shell->IsClosing()) {
        shell = RootedShell::Primary();
        if (!shell || !shell->NativeWindow()) return FALSE;
        hwnd = shell->NativeWindow();
      }
      if (shell && cds && cds->lpData && cds->cbData >= sizeof(wchar_t) && cds->cbData <= 65536 && cds->cbData % sizeof(wchar_t) == 0 && cds->dwData == kRootedCopyDataMagic) {
        const std::wstring payload(static_cast<const wchar_t*>(cds->lpData),
                                   cds->cbData / sizeof(wchar_t) - 1);
        std::wstring url;
        if (payload.rfind(L"url|", 0) == 0) {
          url = payload.substr(4);
        }
        // Jump list «Сайты»/«Недавно закрытые»/«Новая вкладка»: a tab in this
        // window (like Brave), not one more window per click.
        if (payload.rfind(L"tab|", 0) == 0 && shell) {
          if (::IsIconic(hwnd)) ::ShowWindow(hwnd, SW_RESTORE);
          shell->NewTab(WideToUtf8(payload.substr(4)));
          ::SetForegroundWindow(hwnd);
          return TRUE;
        }
        // A file or link opened while ROOTED runs: a tab in this window
        // (a private window hands it to a normal one).
        if (payload.rfind(L"open|", 0) == 0) {
          const std::wstring target = payload.substr(5);
          if (!shell->incognito()) {
            if (::IsIconic(hwnd)) ::ShowWindow(hwnd, SW_RESTORE);
            shell->NewTab(WideToUtf8(target));
            ::SetForegroundWindow(hwnd);
            return TRUE;
          }
          CreateRootedWindow(target, SW_SHOW);
          return TRUE;
        }
        const bool incognito = payload.rfind(L"private|", 0) == 0;
        if (incognito) url = payload.substr(8);
        CreateRootedWindow(url, SW_SHOW, false, nullptr, incognito);
        ::SetForegroundWindow(hwnd);
      }
      return TRUE;
    }
    // DefWindowProc enters a nested OS loop during border dragging. Tell CEF
    // to keep dispatching browser/compositor tasks in that loop.
    case WM_ENTERSIZEMOVE:
      CefSetOSModalLoop(true);
      return 0;
    case WM_EXITSIZEMOVE:
      CefSetOSModalLoop(false);
      if(shell){shell->Layout();shell->PresentAfterResize();}
      return 0;
    case WM_MOVE:
    case WM_SIZE:
      if (shell) {
        shell->Layout();
        if (msg == WM_SIZE && wparam != SIZE_MINIMIZED) {
          shell->PresentAfterResize();
          // Phase 7: force DWM/ANGLE surfaces to present after rapid resize.
          ::RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_NOERASE);
        }
      }
      break;
    case kRootedNotificationMessage:
      if(shell&&(LOWORD(lparam)==NIN_BALLOONUSERCLICK||LOWORD(lparam)==WM_LBUTTONUP||LOWORD(lparam)==NIN_SELECT))shell->OpenAIResult();return 0;
    case WM_SETTINGCHANGE:
      if(shell)shell->SettingsChanged();break;
    case WM_TIMER:
      if(wparam==0x524C){RootedRefreshTaskbarIcon(hwnd);return 0;}
      if(wparam==0x524D&&shell){shell->TickAIMotion();return 0;}
      if(wparam==0x524E&&shell){shell->TickMenuMotion();return 0;}
      if(wparam==0x524F&&shell){shell->TickSessionMotion();return 0;}
      if(wparam==0x5250&&shell){RootedOmniboxTick(shell);return 0;}
      if(wparam==0x5251&&shell){shell->TickToolbarMotion();return 0;}break;
    case WM_ACTIVATE:
      if(shell){if(LOWORD(wparam)==WA_INACTIVE){
        // A click on a suggestion activates the omnibox host window (owned
        // top-level). That is not "leaving the browser": hiding here dropped the
        // card before its pointerdown reached the page, so mouse picks did nothing.
        wchar_t cls[32]{};HWND to=reinterpret_cast<HWND>(lparam);
        const bool suggestions=to&&GetWindow(to,GW_OWNER)==hwnd&&GetClassNameW(to,cls,32)&&wcscmp(cls,L"RootedOmniboxHost")==0;
        if(!suggestions)RootedOmniboxHide(shell);}else{shell->ReadAI();RootedRequestDevToolsLayout(shell);}}break;
    case WM_CLOSE:
      if (shell) {
        shell->CloseWindow();
        return 0;  // quit happens when the last window closes
      }
      break;
    case WM_DESTROY:{KillTimer(hwnd,0x524C);KillTimer(hwnd,0x524D);KillTimer(hwnd,0x524E);KillTimer(hwnd,0x524F);KillTimer(hwnd,0x5251);auto icon=(HICON)RemovePropW(hwnd,L"RootedDynamicIcon");if(icon)DestroyIcon(icon);auto iconSm=(HICON)RemovePropW(hwnd,L"RootedDynamicIconSm");if(iconSm)DestroyIcon(iconSm);RootedRemoveNotification(hwnd);RemovePropW(hwnd,L"RootedExiting");break;}
  }
  return ::DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace

RootedShell* RootedCreateTransferWindow(POINT p) {
  HWND hwnd=CreateRootedWindow(L"",SW_SHOW,true,&p);
  return hwnd?RootedShell::ForWindow(hwnd):nullptr;
}

int APIENTRY wWinMain(HINSTANCE hInstance,
                      HINSTANCE,
                      LPWSTR,
                      int n_cmd_show) {
  g_hInstance = hInstance;
  // App-Bound helper mode: a short-lived process without CEF or browser init.
  // It runs from the target browser's own directory so that browser's
  // elevation service accepts the caller path, and prints "OK <hex key>" to
  // the piped stdout. Everything stays on this machine.
  if (::wcsstr(::GetCommandLineW(), L"--rnm-appbound")) {
    const wchar_t* flag = ::wcsstr(::GetCommandLineW(), L"--rnm-appbound") + 14;
    while (*flag == L' ' || *flag == L'"') ++flag;
    std::string hex;
    for (const wchar_t* p = flag; *p && *p != L' ' && *p != L'"' && hex.size() < 8192; ++p)
      if (*p > 0 && *p < 128) hex.push_back(static_cast<char>(*p));
    return AppBoundElevatorClientMain(hex);
  }
  // Installer: the uninstaller runs this before removing files (jump list,
  // recent destinations, pending setup handoff). No CEF, no user data touched.
  if (::wcsstr(::GetCommandLineW(), L"--rooted-uninstall-prepare"))
    return RootedUninstallPrepareMain();
  ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  CefMainArgs main_args(hInstance);
  CefRefPtr<RootedApp> app(new RootedApp);

  // Subprocess mode: CEF relaunches rooted.exe with --type=... for
  // renderer/GPU/network/utility processes.
  CefRefPtr<CefCommandLine> command_line = CefCommandLine::CreateCommandLine();
  command_line->InitFromString(::GetCommandLineW());
  if (command_line->HasSwitch("type")) {
    RootedEnterChildLifecycle(command_line);
    return CefExecuteProcess(main_args, app, nullptr);
  }

  // Single instance: a second launch hands "open a window" to the running
  // browser and exits, instead of Chromium's profile singleton spawning a
  // chrome-style window without our client.
  HANDLE instance_mutex =
      ::CreateMutexW(nullptr, TRUE, L"Rooted_BrowserSingleInstance");
  if (instance_mutex && ::GetLastError() == ERROR_ALREADY_EXISTS) {
    HWND target = ::FindWindowW(L"RootedMainWindow", nullptr);
    // A window marked RootedExiting belongs to a process that is shutting down.
    bool handed = false;
    if (target && !::GetPropW(target, L"RootedExiting")) {
      std::wstring payload = L"openwindow";
      std::wstring arg;
      if (command_line->HasArguments()) {
        CefCommandLine::ArgumentList args;
        command_line->GetArguments(args);
        if (!args.empty() && !args[0].empty())
          arg = RootedNormalizeLaunchArgument(
              std::wstring(reinterpret_cast<const wchar_t*>(args[0].c_str())));
      }
      if (!arg.empty()) payload = L"open|" + arg;
      // Jump list switches (jumplist.cc): --rooted-tab opens a tab in the
      // running window, --rooted-private a private window.
      if (command_line->HasSwitch("rooted-tab")) payload = L"tab|" + arg;
      if (command_line->HasSwitch("rooted-private")) payload = L"private|" + arg;
      COPYDATASTRUCT cds;
      cds.dwData = kRootedCopyDataMagic;
      cds.cbData = static_cast<DWORD>((payload.size() + 1) * sizeof(wchar_t));
      cds.lpData = (PVOID)payload.c_str();
      DWORD_PTR result = 0;
      ::AllowSetForegroundWindow(ASFW_ANY);
      handed = ::SendMessageTimeoutW(target, WM_COPYDATA, 0, (LPARAM)&cds, SMTO_NORMAL,
                                     2000, &result) != 0 && result != 0;
      if (handed) ::SetForegroundWindow(target);
    }
    if (handed) return 0;
    // The running instance is exiting (or has no window left): wait until it
    // releases the mutex, then start normally instead of losing this launch.
    const DWORD wait = ::WaitForSingleObject(instance_mutex, 30000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) return 0;
  }

  // Profile evidence must be sampled before CEF creates its own files.
  // A second-instance handoff above never changes setup state.
  const RootedSetupHandoff setup_handoff = RootedPeekSetupHandoff();
  RootedUiProfile& ui_profile = RootedUi();
  ui_profile.Open(GetRootedDataDir(), setup_handoff.profile_reused);
  RootedInitializeProcessLifecycle();
  CefSettings settings;
  settings.no_sandbox = true;  // cef_sandbox.lib is wired up in Phase 7
  CefString(&settings.cache_path) = GetRootedDataDir();
  CefString(&settings.log_file) = GetRootedDataDir() + L"\\debug.log";
  settings.log_severity = LOGSEVERITY_WARNING;
  // Global fallback for any view CEF creates before a per-browser colour
  // applies (the default is opaque white). Storage is not loaded yet, so this
  // is the default dark surface; every browser still passes its themed colour.
  settings.background_color = RootedBootSurfaceFallback();
  // 8.9.10.12: the session-restore strip renders off-screen (session_osr.cc).
  // Must be decided before CefInitialize; %LOCALAPPDATA%\Rooted\session-osr-off
  // turns it off (windowed strip, as in 8.9.10.11).
  // 8.9.10.13 (OSR-PLAN stage 0): any windowless surface (session strip,
  // popups, omnibox) needs OSR; one decider reads all kill switches once
  // (osr_surface.h: osr-off, osr-*-off, session-osr-off).
  settings.windowless_rendering_enabled = RootedOsrDecide(GetRootedDataDir());

  if (!CefInitialize(main_args, settings, app.get(), nullptr)) {
    RootedFinishProcessLifecycle();
    return 1;
  }
  // Main thread is now the CEF browser UI thread.

  ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  // BUGS-r8955 §10: one taskbar identity for every window + the jump list.
  RootedJumpListSetAppId();
  RootedShell::SetSessionPath(GetRootedDataDir() + L"\\session.json");
  RootedStorage::SetDataDir(GetRootedDataDir());
  // Installer: profile marker (detects an existing profile on reinstall) and
  // the one-shot first-run handoff from HKCU\Software\Rooted\Setup.
  RootedWriteProfileMarker(GetRootedDataDir());

  // Ф4: filter lists + shield settings live under <profile>\filters\ and must
  // be ready before the first tab issues a request.
  RootedShieldsInit();
  // Phase 6 startup order: browser core -> loopback WS -> isolated host.
  // The browser owns scanning/trust state; module JavaScript never runs here.
  if (!RootedAutomationInitialize()) return 1;
  RootedModulesInitialize(GetRootedDataDir());

  std::wstring startup_url;
  if (command_line->HasArguments()) {
    CefCommandLine::ArgumentList args;
    command_line->GetArguments(args);
    if (!args.empty()) {
      // `rooted.exe -- "%1"` from file/URL associations: a local file path
      // becomes file:///, URLs pass through.
      startup_url = RootedNormalizeLaunchArgument(std::wstring(
          reinterpret_cast<const wchar_t*>(args[0].c_str())));
    }
  }

  // Explicit URLs and private windows keep their original path. An existing
  // session keeps its normal prompt; setup is never added to the saved tabs.
  const bool incognito = command_line->HasSwitch("rooted-private");
  if (startup_url.empty() && !incognito) {
    if (!setup_handoff.profile_reused && ui_profile.pending()) {
      if (ui_profile.Offer(false, false, !RootedShell::LoadSavedSession().empty()))
        startup_url = L"rooted://app/welcome.html";
    } else if (setup_handoff.present) {
      // Upgrades and reused profiles never trigger an automatic import.
      RootedConsumeSetupHandoff();
      RootedSetupHandoffClear();
    }
  }
  CreateRootedWindow(startup_url, n_cmd_show, false, nullptr, incognito);
  // BUGS-r8955 §10: tasks + recently closed in the taskbar jump list.
  RootedJumpListUpdateNow({});
  RootedModulesStartHost();

  CefRunMessageLoop();
  RootedCrtWait();  // 8.9.10.13: let the close CRT finish (≤ 1 s)

  // The host needs the private WS until it has acknowledged shutdown.
  RootedModulesShutdown();
  RootedAutomationShutdown();
  RootedMcpShutdown();
  AiShutdown();
  CefShutdown();
  RootedFinishProcessLifecycle();
  if (instance_mutex) {
    ::ReleaseMutex(instance_mutex);
    ::CloseHandle(instance_mutex);
  }
  return 0;
}
