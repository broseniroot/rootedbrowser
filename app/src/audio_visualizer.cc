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

// Log-spaced bands 40 Hz…16 kHz → 0..1. Each band is its summed power (not
// the loudest bin: broadband / quiet material used to fall under the fixed
// −60 dBFS floor and the visualizer did not react). An automatic gain follows
// the loudest band — instant attack, ~6 dB/s release, clamped to −42…+6 dB —
// so quiet tabs and low page volume still move the bars (the loudest band
// sits at ~0.9), while digital
// silence stays silent (the gate is absolute, below the AGC).
class BandAnalyzer {
 public:
  static constexpr double kRange = 54.0;      // dB shown: ref − 48 … ref + 6
  static constexpr double kRefMin = -42.0;    // most gain the AGC may add
  static constexpr double kRefMax = 6.0;
  static constexpr double kRelease = 0.2;     // dB per frame (~6 dB/s at 30 frames/s)
  static constexpr double kGate = -90.0;      // loudest band below → silence

  // Empty when silent.
  std::string Json(const std::vector<float>& ring, size_t head) {
    double db[kBands];
    const double loudest = Analyze(ring, head, db);
    if (loudest < kGate) {
      ref_ = (std::max)(kRefMin, ref_ - kRelease);
      return std::string();
    }
    ref_ = loudest > ref_ ? loudest : ref_ - kRelease;
    ref_ = (std::min)(kRefMax, (std::max)(kRefMin, ref_));
    std::string json = "{\"type\":\"audioViz\",\"bands\":[";
    bool audible = false;
    for (int band = 0; band < kBands; ++band) {
      const double value = (std::min)(1.0, (std::max)(0.0, (db[band] - (ref_ + 6.0 - kRange)) / kRange));
      if (value > 0.02) audible = true;
      char buffer[16];
      std::snprintf(buffer, sizeof(buffer), "%s%.2f", band ? "," : "", value);
      json += buffer;
    }
    json += "]}";
    return audible ? json : std::string();
  }

  // Band power in dBFS (a full-scale sine ≈ +1.8 dB); returns the loudest band.
  static double Analyze(const std::vector<float>& ring, size_t head, double* db) {
    std::vector<float> re(kFftSize), im(kFftSize, 0.0f);
    for (size_t i = 0; i < kFftSize; ++i) {
      const double window = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979323846 * static_cast<double>(i) / static_cast<double>(kFftSize - 1));
      re[i] = ring[(head + i) % kFftSize] * static_cast<float>(window);
    }
    Fft(re, im);
    const double bin_hz = static_cast<double>(kSampleRate) / static_cast<double>(kFftSize);
    const double norm = 4.0 / static_cast<double>(kFftSize);
    double loudest = -200.0;
    for (int band = 0; band < kBands; ++band) {
      const double lo = 40.0 * std::pow(400.0, static_cast<double>(band) / kBands);
      const double hi = 40.0 * std::pow(400.0, static_cast<double>(band + 1) / kBands);
      size_t from = (std::max)(static_cast<size_t>(1), static_cast<size_t>(lo / bin_hz));
      size_t to = (std::max)(from + 1, static_cast<size_t>(hi / bin_hz));
      to = (std::min)(to, kFftSize / 2);
      double power = 0.0;
      for (size_t k = from; k < to; ++k)
        power += (static_cast<double>(re[k]) * re[k] + static_cast<double>(im[k]) * im[k]) * norm * norm;
      db[band] = 10.0 * std::log10(power + 1e-14);
      loudest = (std::max)(loudest, db[band]);
    }
    return loudest;
  }

 private:
  double ref_ = kRefMin;  // first sound attacks instantly
};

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
    BandAnalyzer analyzer;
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
      std::string json = analyzer.Json(ring, head);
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
