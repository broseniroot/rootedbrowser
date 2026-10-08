#include <windows.h>
#include <objbase.h>
#include <propidl.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <tlhelp32.h>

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

  // OWNER-REQUESTS-8.9.10.6 §4: overall loudness — the bars always follow it.
  // RMS of the whole window, −50…−6 dBFS → 0..1, attack ~50 ms / release
  // ~300 ms at ~30 frames/s. The bands above keep their AGC («form»); app.js
  // scales the height by this level («size») only when the user asks for it.
  static constexpr double kLevelFloorDb = -50.0;
  static constexpr double kLevelTopDb = -6.0;
  static constexpr double kLevelAttack = 0.48;   // 1 − e^(−33/50)
  static constexpr double kLevelRelease = 0.10;  // 1 − e^(−33/300)

  // Empty when silent.
  std::string Json(const std::vector<float>& ring, size_t head) {
    double db[kBands];
    const double loudest = Analyze(ring, head, db);
    double sum = 0.0;
    for (float sample : ring) sum += static_cast<double>(sample) * sample;
    const double rms_db = 10.0 * std::log10(sum / static_cast<double>(ring.size()) + 1e-14);
    const double goal = (std::min)(1.0, (std::max)(0.0, (rms_db - kLevelFloorDb) / (kLevelTopDb - kLevelFloorDb)));
    level_ += (goal - level_) * (goal > level_ ? kLevelAttack : kLevelRelease);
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
    char tail[64];
    std::snprintf(tail, sizeof(tail), "],\"level\":%.2f,\"win\":%.2f}", level_,
                  static_cast<double>(RootedAudioWindowsVolume()));
    json += tail;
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
  double level_ = 0.0;
};

void DeliverFrame(const std::string& json) { RootedShell::BroadcastAudioViz(json); }

// ---- «С учётом громкости Windows» (OWNER-REQUESTS-8.9.10.6 §4) ----
// Process loopback hears ROOTED before the Windows mixer: the mixer slider of
// ROOTED (its audio sessions: the browser and its child processes, e.g. the
// audio service) and the device master volume / mute are read here, on an own
// MTA thread. The thread runs only while frames ask for the value and stops
// ~5 s after the last request. Default device changes rebuild the objects at
// once (IMMNotificationClient), plus every 2 s for new audio sessions. Any
// failure leaves the multiplier at 1 — the visualizer then looks as before.
std::atomic<bool> g_volume_enabled{true};
std::atomic<bool> g_volume_running{false};
std::atomic<ULONGLONG> g_volume_asked{0};
std::atomic<float> g_volume{1.0f};

class DeviceWatcher final : public IMMNotificationClient {
 public:
  explicit DeviceWatcher(HANDLE wake) : wake_(wake) {}
  bool TakeChanged() { return changed_.exchange(false); }

  STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
      *out = static_cast<IMMNotificationClient*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
  STDMETHODIMP_(ULONG) Release() override {
    const LONG left = InterlockedDecrement(&refs_);
    if (left == 0) delete this;
    return static_cast<ULONG>(left);
  }
  STDMETHODIMP OnDefaultDeviceChanged(EDataFlow flow, ERole, LPCWSTR) override {
    if (flow == eRender || flow == eAll) Changed();
    return S_OK;
  }
  STDMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override { Changed(); return S_OK; }
  STDMETHODIMP OnDeviceAdded(LPCWSTR) override { return S_OK; }
  STDMETHODIMP OnDeviceRemoved(LPCWSTR) override { Changed(); return S_OK; }
  STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

 private:
  ~DeviceWatcher() = default;
  void Changed() {
    changed_.store(true);
    if (wake_) SetEvent(wake_);
  }
  LONG refs_ = 1;
  HANDLE wake_ = nullptr;
  std::atomic<bool> changed_{false};
};

// The browser process and its direct children (CEF's audio service plays the sound).
std::vector<DWORD> RootedProcessIds() {
  std::vector<DWORD> ids{GetCurrentProcessId()};
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE) return ids;
  PROCESSENTRY32W entry{};
  entry.dwSize = sizeof(entry);
  for (BOOL ok = Process32FirstW(snapshot, &entry); ok; ok = Process32NextW(snapshot, &entry))
    if (entry.th32ParentProcessID == ids[0]) ids.push_back(entry.th32ProcessID);
  CloseHandle(snapshot);
  return ids;
}

void CollectSessions(IAudioSessionManager2* manager, std::vector<ISimpleAudioVolume*>* out) {
  IAudioSessionEnumerator* sessions = nullptr;
  if (FAILED(manager->GetSessionEnumerator(&sessions)) || !sessions) return;
  const std::vector<DWORD> ids = RootedProcessIds();
  int count = 0;
  if (FAILED(sessions->GetCount(&count))) count = 0;
  for (int i = 0; i < count && out->size() < 16; ++i) {
    IAudioSessionControl* control = nullptr;
    if (FAILED(sessions->GetSession(i, &control)) || !control) continue;
    IAudioSessionControl2* control2 = nullptr;
    DWORD pid = 0;
    AudioSessionState state = AudioSessionStateExpired;
    if (SUCCEEDED(control->QueryInterface(__uuidof(IAudioSessionControl2), reinterpret_cast<void**>(&control2))) && control2) {
      if (FAILED(control2->GetProcessId(&pid))) pid = 0;
      if (FAILED(control2->GetState(&state))) state = AudioSessionStateExpired;
      control2->Release();
    }
    const bool ours = pid && state != AudioSessionStateExpired && std::find(ids.begin(), ids.end(), pid) != ids.end();
    ISimpleAudioVolume* volume = nullptr;
    if (ours && SUCCEEDED(control->QueryInterface(__uuidof(ISimpleAudioVolume), reinterpret_cast<void**>(&volume))) && volume)
      out->push_back(volume);
    control->Release();
  }
  sessions->Release();
}

bool VolumeWanted() {
  const ULONGLONG asked = g_volume_asked.load();
  const ULONGLONG now = GetTickCount64();
  return g_volume_enabled.load() && (now < asked || now - asked < 5000);
}

void VolumeLoop(HANDLE wake) {
  const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (SUCCEEDED(com)) {
    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void**>(&enumerator))))
      enumerator = nullptr;
    DeviceWatcher* watcher = enumerator ? new DeviceWatcher(wake) : nullptr;
    if (watcher && FAILED(enumerator->RegisterEndpointNotificationCallback(watcher))) {
      watcher->Release();
      watcher = nullptr;
    }
    IAudioEndpointVolume* endpoint = nullptr;
    std::vector<ISimpleAudioVolume*> ours;
    auto drop = [&] {
      if (endpoint) endpoint->Release();
      endpoint = nullptr;
      for (auto* v : ours) v->Release();
      ours.clear();
    };
    ULONGLONG rebuilt = 0;
    while (VolumeWanted()) {
      if (!enumerator) {  // no audio API: stay at 1 until nobody asks
        g_volume.store(1.0f);
        WaitForSingleObject(wake, 250);
        continue;
      }
      const ULONGLONG now = GetTickCount64();
      const bool changed = watcher && watcher->TakeChanged();
      if (!rebuilt || changed || now - rebuilt >= 2000) {
        drop();
        rebuilt = now;
        IMMDevice* device = nullptr;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) && device) {
          if (FAILED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&endpoint))))
            endpoint = nullptr;
          IAudioSessionManager2* manager = nullptr;
          if (SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&manager))) && manager) {
            CollectSessions(manager, &ours);
            manager->Release();
          }
          device->Release();
        }
      }
      float master = 1.0f;
      if (endpoint) {
        float value = 1.0f;
        BOOL mute = FALSE;
        if (SUCCEEDED(endpoint->GetMasterVolumeLevelScalar(&value)) && value >= 0.0f) master = (std::min)(1.0f, value);
        if (SUCCEEDED(endpoint->GetMute(&mute)) && mute) master = 0.0f;
      }
      // Several ROOTED sessions (rare): the loudest one is what the user hears.
      float session = 1.0f;
      bool any = false;
      for (auto* v : ours) {
        float value = 1.0f;
        BOOL mute = FALSE;
        if (FAILED(v->GetMasterVolume(&value)) || !(value >= 0.0f)) continue;
        if (SUCCEEDED(v->GetMute(&mute)) && mute) value = 0.0f;
        session = any ? (std::max)(session, value) : value;
        any = true;
      }
      g_volume.store((std::min)(1.0f, master * (std::min)(1.0f, session)));
      WaitForSingleObject(wake, 250);
    }
    drop();
    if (watcher) {
      enumerator->UnregisterEndpointNotificationCallback(watcher);
      watcher->Release();
    }
    if (enumerator) enumerator->Release();
    CoUninitialize();
  } else {
    while (VolumeWanted()) WaitForSingleObject(wake, 250);
  }
  g_volume.store(1.0f);
  g_volume_running.store(false);
}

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

void RootedAudioVisualizerUseWindowsVolume(bool enabled) {
  g_volume_enabled.store(enabled);
  if (!enabled) g_volume.store(1.0f);
}

float RootedAudioWindowsVolume() {
  if (!g_volume_enabled.load()) return 1.0f;
  g_volume_asked.store(GetTickCount64());
  if (!g_volume_running.exchange(true)) {
    // One wake event for the process lifetime (the monitor may restart).
    static HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wake) {
      g_volume_running.store(false);
      return 1.0f;
    }
    try {
      std::thread(VolumeLoop, wake).detach();
    } catch (...) {
      g_volume_running.store(false);
      return 1.0f;
    }
  }
  return g_volume.load();
}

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
