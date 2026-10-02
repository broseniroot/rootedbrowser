#include <windows.h>
#include <objbase.h>
#include <propidl.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <audioclientactivationparams.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "audio_visualizer.h"
#include "shell.h"
#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_closure_task.h"

#pragma comment(lib, "mmdevapi.lib")
#pragma comment(lib, "ole32.lib")

namespace {

constexpr int kBands = 24;
constexpr size_t kFftSize = 1024;
constexpr DWORD kSampleRate = 48000;

std::mutex g_mutex;
std::shared_ptr<std::atomic<bool>> g_stop;  // non-null while a capture thread runs
std::atomic<bool> g_unsupported{false};     // process loopback unavailable (old Windows)

class ActivateHandler final : public IActivateAudioInterfaceCompletionHandler,
                              public IAgileObject {
 public:
  ActivateHandler() : done_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
  HANDLE done() const { return done_; }
  HRESULT result() const { return result_; }
  IAudioClient* TakeClient() {
    IAudioClient* client = client_;
    client_ = nullptr;
    return client;
  }

  STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IActivateAudioInterfaceCompletionHandler)) {
      *out = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
    } else if (riid == __uuidof(IAgileObject)) {
      *out = static_cast<IAgileObject*>(this);
    } else {
      *out = nullptr;
      return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
  STDMETHODIMP_(ULONG) Release() override {
    const LONG left = InterlockedDecrement(&refs_);
    if (left == 0) delete this;
    return static_cast<ULONG>(left);
  }
  STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation* operation) override {
    HRESULT activated = E_FAIL;
    IUnknown* unknown = nullptr;
    HRESULT hr = operation ? operation->GetActivateResult(&activated, &unknown) : E_POINTER;
    if (SUCCEEDED(hr)) hr = activated;
    if (SUCCEEDED(hr) && unknown) hr = unknown->QueryInterface(__uuidof(IAudioClient), reinterpret_cast<void**>(&client_));
    else if (SUCCEEDED(hr)) hr = E_NOINTERFACE;
    if (unknown) unknown->Release();
    result_ = hr;
    if (done_) SetEvent(done_);
    return S_OK;
  }

 private:
  ~ActivateHandler() {
    if (client_) client_->Release();
    if (done_) CloseHandle(done_);
  }
  LONG refs_ = 1;
  HANDLE done_ = nullptr;
  HRESULT result_ = E_PENDING;
  IAudioClient* client_ = nullptr;
};

void Fft(std::vector<float>& re, std::vector<float>& im) {
  const size_t n = re.size();
  for (size_t i = 1, j = 0; i < n; ++i) {
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      std::swap(re[i], re[j]);
      std::swap(im[i], im[j]);
    }
  }
  for (size_t len = 2; len <= n; len <<= 1) {
    const double angle = -2.0 * 3.14159265358979323846 / static_cast<double>(len);
    const float wr = static_cast<float>(std::cos(angle)), wi = static_cast<float>(std::sin(angle));
    for (size_t start = 0; start < n; start += len) {
      float cr = 1.0f, ci = 0.0f;
      for (size_t k = 0; k < len / 2; ++k) {
        const size_t a = start + k, b = a + len / 2;
        const float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
        re[b] = re[a] - tr;
        im[b] = im[a] - ti;
        re[a] += tr;
        im[a] += ti;
        const float next = cr * wr - ci * wi;
        ci = cr * wi + ci * wr;
        cr = next;
      }
    }
  }
}

// Log-spaced bands 40 Hz…16 kHz, 0..1 (−60…−6 dBFS). Empty when silent.
std::string BandsJson(const std::vector<float>& ring, size_t head) {
  std::vector<float> re(kFftSize), im(kFftSize, 0.0f);
  for (size_t i = 0; i < kFftSize; ++i) {
    const double window = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979323846 * static_cast<double>(i) / static_cast<double>(kFftSize - 1));
    re[i] = ring[(head + i) % kFftSize] * static_cast<float>(window);
  }
  Fft(re, im);
  const double bin_hz = static_cast<double>(kSampleRate) / static_cast<double>(kFftSize);
  std::string json = "{\"type\":\"audioViz\",\"bands\":[";
  bool audible = false;
  for (int band = 0; band < kBands; ++band) {
    const double lo = 40.0 * std::pow(400.0, static_cast<double>(band) / kBands);
    const double hi = 40.0 * std::pow(400.0, static_cast<double>(band + 1) / kBands);
    size_t from = (std::max)(static_cast<size_t>(1), static_cast<size_t>(lo / bin_hz));
    size_t to = (std::max)(from + 1, static_cast<size_t>(hi / bin_hz));
    to = (std::min)(to, kFftSize / 2);
    float peak = 0.0f;
    for (size_t k = from; k < to; ++k)
      peak = (std::max)(peak, std::sqrt(re[k] * re[k] + im[k] * im[k]) * (4.0f / static_cast<float>(kFftSize)));
    const double db = 20.0 * std::log10(static_cast<double>(peak) + 1e-6);
    const double value = (std::min)(1.0, (std::max)(0.0, (db + 60.0) / 54.0));
    if (value > 0.02) audible = true;
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%s%.2f", band ? "," : "", value);
    json += buffer;
  }
  json += "]}";
  return audible ? json : std::string();
}

void DeliverFrame(const std::string& json) { RootedShell::BroadcastAudioViz(json); }

void CaptureWith(IAudioClient* client, const std::atomic<bool>& stop) {
  WAVEFORMATEX format{};
  format.wFormatTag = WAVE_FORMAT_PCM;
  format.nChannels = 2;
  format.nSamplesPerSec = kSampleRate;
  format.wBitsPerSample = 16;
  format.nBlockAlign = static_cast<WORD>(format.nChannels * format.wBitsPerSample / 8);
  format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
  HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  if (!ready) return;
  IAudioCaptureClient* capture = nullptr;
  HRESULT hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                  AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                  200000, 0, &format, nullptr);
  if (SUCCEEDED(hr)) hr = client->SetEventHandle(ready);
  if (SUCCEEDED(hr)) hr = client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&capture));
  if (SUCCEEDED(hr)) hr = client->Start();
  if (SUCCEEDED(hr)) {
    std::vector<float> ring(kFftSize, 0.0f);
    size_t head = 0;
    ULONGLONG last_sent = 0;
    bool was_audible = false;
    while (!stop.load()) {
      WaitForSingleObject(ready, 50);
      UINT32 packet = 0;
      while (SUCCEEDED(capture->GetNextPacketSize(&packet)) && packet > 0) {
        BYTE* data = nullptr;
        UINT32 frames = 0;
        DWORD flags = 0;
        if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
        const auto* samples = reinterpret_cast<const int16_t*>(data);
        const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !data;
        for (UINT32 frame = 0; frame < frames; ++frame) {
          ring[head] = silent ? 0.0f : (static_cast<float>(samples[2 * frame]) + static_cast<float>(samples[2 * frame + 1])) / 65536.0f;
          head = (head + 1) % kFftSize;
        }
        capture->ReleaseBuffer(frames);
      }
      const ULONGLONG now = GetTickCount64();
      if (now - last_sent < 33) continue;
      last_sent = now;
      std::string json = BandsJson(ring, head);
      const bool audible = !json.empty();
      if (!audible && !was_audible) continue;
      was_audible = audible;
      if (!audible) json = "{\"type\":\"audioViz\",\"bands\":[]}";
      CefPostTask(TID_UI, base::BindOnce(&DeliverFrame, json));
    }
    client->Stop();
  }
  if (capture) capture->Release();
  CloseHandle(ready);
}

void CaptureLoop(std::shared_ptr<std::atomic<bool>> stop) {
  const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (FAILED(com)) return;
  AUDIOCLIENT_ACTIVATION_PARAMS params{};
  params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
  params.ProcessLoopbackParams.TargetProcessId = GetCurrentProcessId();
  params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
  PROPVARIANT activation{};
  activation.vt = VT_BLOB;
  activation.blob.cbSize = sizeof(params);
  activation.blob.pBlobData = reinterpret_cast<BYTE*>(&params);
  auto* handler = new ActivateHandler();
  IActivateAudioInterfaceAsyncOperation* operation = nullptr;
  IAudioClient* client = nullptr;
  HRESULT hr = handler->done() ? ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &activation, handler, &operation) : E_FAIL;
  if (SUCCEEDED(hr) && WaitForSingleObject(handler->done(), 5000) == WAIT_OBJECT_0 && SUCCEEDED(handler->result()))
    client = handler->TakeClient();
  if (operation) operation->Release();
  handler->Release();
  if (!client) {
    g_unsupported.store(true);
  } else {
    CaptureWith(client, *stop);
    client->Release();
  }
  CoUninitialize();
}

}  // namespace

void RootedAudioVisualizerSetActive(bool active) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (active && g_unsupported.load()) active = false;
  if (active == (g_stop != nullptr)) return;
  if (!active) {
    g_stop->store(true);
    g_stop.reset();
    return;
  }
  auto stop = std::make_shared<std::atomic<bool>>(false);
  g_stop = stop;
  std::thread(CaptureLoop, stop).detach();
}
