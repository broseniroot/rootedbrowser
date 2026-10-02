/* Test helper: holds a file open without sharing (simulates an antivirus or
 * another program locking a file) until killed.  locker.exe <path>
 * Build: zig cc -target x86_64-windows-gnu -O2 -municode locker.c -o locker.exe */
#include <windows.h>
int wmain(int argc, wchar_t** argv) {
  if (argc < 2) return 2;
  HANDLE h = CreateFileW(argv[1], GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
  if (h == INVALID_HANDLE_VALUE) return 1;
  Sleep(INFINITE);
  return 0;
}
