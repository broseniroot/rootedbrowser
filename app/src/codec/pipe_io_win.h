// Overlapped named-pipe I/O shared by rooted.exe (codec_bridge.cc) and
// rooted_codec_host.exe (codec_host_ipc.cc). Both sides read on one thread
// and write on others; on a handle opened WITHOUT FILE_FLAG_OVERLAPPED
// Windows serializes those calls, so a blocked ReadFile would hold every
// reply forever. Each call uses its own OVERLAPPED + event.
#ifndef ROOTED_CODEC_PIPE_IO_WIN_H_
#define ROOTED_CODEC_PIPE_IO_WIN_H_

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace rooted_codec {

// One overlapped transfer. `cancel` (optional, manual-reset) aborts the wait.
inline bool PipeTransfer(HANDLE pipe, bool write, uint8_t* p, DWORD want, DWORD* done,
                         HANDLE cancel) {
  OVERLAPPED ov{};
  ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (!ov.hEvent) return false;
  BOOL ok = write ? WriteFile(pipe, p, want, nullptr, &ov)
                  : ReadFile(pipe, p, want, nullptr, &ov);
  bool result = false;
  if (ok || GetLastError() == ERROR_IO_PENDING) {
    HANDLE waits[2] = {ov.hEvent, cancel};
    DWORD w = WaitForMultipleObjects(cancel ? 2 : 1, waits, FALSE, INFINITE);
    if (w == WAIT_OBJECT_0) {
      result = GetOverlappedResult(pipe, &ov, done, FALSE) && *done > 0;
    } else {
      CancelIoEx(pipe, &ov);
      GetOverlappedResult(pipe, &ov, done, TRUE);
    }
  }
  CloseHandle(ov.hEvent);
  return result;
}

inline bool PipeReadAll(HANDLE pipe, uint8_t* p, size_t n, HANDLE cancel = nullptr) {
  while (n) {
    DWORD got = 0;
    if (!PipeTransfer(pipe, false, p, DWORD(std::min<size_t>(n, 1u << 20)), &got, cancel))
      return false;
    p += got;
    n -= got;
  }
  return true;
}

inline bool PipeWriteAll(HANDLE pipe, const uint8_t* p, size_t n, HANDLE cancel = nullptr) {
  while (n) {
    DWORD put = 0;
    if (!PipeTransfer(pipe, true, const_cast<uint8_t*>(p),
                      DWORD(std::min<size_t>(n, 1u << 20)), &put, cancel))
      return false;
    p += put;
    n -= put;
  }
  return true;
}

}  // namespace rooted_codec

#endif  // _WIN32
#endif  // ROOTED_CODEC_PIPE_IO_WIN_H_
