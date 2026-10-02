/* Test stand-in for rooted.exe / rooted_module_host.exe (installer tests only).
 *
 * Behaves like the real browser where the installer cares:
 *  - `--rooted-uninstall-prepare`: deletes HKCU\Software\Rooted\Setup, exits 0;
 *  - otherwise opens a top-level window of class "RootedMainWindow" that closes
 *    on WM_CLOSE (the installer's graceful close); `--stubborn` ignores WM_CLOSE
 *    so the forced-termination path is exercised;
 *  - `--host` (rooted_module_host.exe) has no window and just waits.
 * Every start is appended to %TEMP%\rooted-stub.log.
 * Build: zig cc -target x86_64-windows-gnu -O2 rooted_stub.c -o rooted.exe -luser32 -ladvapi32
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>

static BOOL g_stubborn = FALSE;

static void LogLine(const wchar_t* what) {
  wchar_t path[MAX_PATH];
  DWORD n = GetTempPathW(MAX_PATH, path);
  if (!n || n > MAX_PATH - 20) return;
  wcscat(path, L"rooted-stub.log");
  HANDLE f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
  if (f == INVALID_HANDLE_VALUE) return;
  char buf[2048];
  int len = WideCharToMultiByte(CP_UTF8, 0, what, -1, buf, sizeof(buf) - 2, NULL, NULL);
  if (len > 0) {
    buf[len - 1] = '\r'; buf[len] = '\n';
    DWORD w; WriteFile(f, buf, (DWORD)len + 1, &w, NULL);
  }
  CloseHandle(f);
}

static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_CLOSE) {
    if (g_stubborn) return 0;
    DestroyWindow(h);
    return 0;
  }
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmd, int show) {
  (void)prev; (void)show;
  const wchar_t* line = GetCommandLineW();
  wchar_t msg[1800];
  _snwprintf(msg, 1700, L"start %ls", line);
  msg[1700] = 0;
  LogLine(msg);
  if (wcsstr(line, L"--rooted-uninstall-prepare")) {
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Rooted\\Setup");
    LogLine(L"prepare done");
    return 0;
  }
  if (wcsstr(line, L"--host")) { Sleep(INFINITE); return 0; }
  g_stubborn = wcsstr(line, L"--stubborn") != NULL;
  WNDCLASSW wc = {0};
  wc.lpfnWndProc = Proc;
  wc.hInstance = inst;
  wc.lpszClassName = L"RootedMainWindow";
  RegisterClassW(&wc);
  HWND h = CreateWindowExW(0, L"RootedMainWindow", L"Rooted", WS_OVERLAPPEDWINDOW, 0, 0, 200, 100, NULL, NULL, inst, NULL);
  if (!h) return 2;
  MSG m;
  while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
  LogLine(L"closed");
  return 0;
}
