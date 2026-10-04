// Windows decoders over Media Foundation transforms
// (docs/MEDIA-CODECS-PLAN.md §3.3, §9 step 2). Windows ships and licenses
// them: H.264 (CLSID_MSH264DecoderMFT) and AAC (CLSID_MSAACDecMFT) are part
// of Windows 10/11; HEVC and AC-3 / E-AC-3 are used only when a decoder is
// registered (Store extension, OEM). Nothing here implements a codec.
//
// Output: H.264 / HEVC -> NV12 in system memory; audio -> interleaved float.
// Video decoding runs on the GPU when possible (Settings «Аппаратное
// декодирование», default on): the decoder MFT gets a D3D11 device manager
// (DXVA), decoded NV12 textures are copied back through a staging texture.
// Decoding is bit-exact either way (H.264 / HEVC define the output exactly),
// so the picture is identical; only the CPU load differs. Anything going
// wrong on the GPU path (no device, driver refuses the stream, error while
// decoding) falls back to the CPU decoder; after a failure while decoding the
// GPU stays off for this host process. Timestamps go through unchanged (100 ns), the
// decoder reorders B-frames itself.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <codecapi.h>
#include <d3d11.h>
#include <d3d11_4.h>  // ID3D11Multithread (d3d10.h clashes with d3d10_1.h via MF headers)
#include <dxgi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mmreg.h>
#include <wmcodecdsp.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <cstring>
#include <string>
#include <vector>

#include "codec/platform.h"

namespace rooted_codec {
namespace {

template <typename T>
class ComPtr {
 public:
  ComPtr() = default;
  ~ComPtr() { Reset(); }
  ComPtr(const ComPtr&) = delete;
  ComPtr& operator=(const ComPtr&) = delete;
  T* get() const { return p_; }
  T* operator->() const { return p_; }
  T** put() {
    Reset();
    return &p_;
  }
  void Reset() {
    if (p_) p_->Release();
    p_ = nullptr;
  }
  explicit operator bool() const { return p_ != nullptr; }

 private:
  T* p_ = nullptr;
};

std::string Hr(const char* what, HRESULT hr) {
  char buf[96];
  std::snprintf(buf, sizeof(buf), "%s failed (0x%08lX)", what,
                static_cast<unsigned long>(hr));
  return buf;
}

// Creates a synchronous MFT for |subtype| of |category|. Hardware MFTs are
// asynchronous and are left for stage 7.
bool CreateMft(const GUID& category, const GUID& major, const GUID& subtype,
               const CLSID* preferred, IMFTransform** out) {
  if (preferred &&
      SUCCEEDED(CoCreateInstance(*preferred, nullptr, CLSCTX_INPROC_SERVER,
                                 IID_PPV_ARGS(out)))) {
    return true;
  }
  MFT_REGISTER_TYPE_INFO input = {major, subtype};
  IMFActivate** activates = nullptr;
  UINT32 count = 0;
  HRESULT hr = MFTEnumEx(category,
                         MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT |
                             MFT_ENUM_FLAG_SORTANDFILTER,
                         &input, nullptr, &activates, &count);
  bool ok = false;
  if (SUCCEEDED(hr)) {
    for (UINT32 i = 0; i < count; ++i) {
      if (!ok && SUCCEEDED(activates[i]->ActivateObject(IID_PPV_ARGS(out)))) {
        ok = true;
      }
      activates[i]->Release();
    }
    CoTaskMemFree(activates);
  }
  return ok;
}

// ---- shared D3D11 device --------------------------------------------------
std::atomic<bool> g_gpu_wanted{true};
std::atomic<bool> g_gpu_broken{false};  // a GPU decode failed in this process
std::mutex g_gpu_mu;
bool g_gpu_tried = false;
ID3D11Device* g_device = nullptr;  // process lifetime
std::string g_gpu_name, g_gpu_error;

bool GpuDebug() {
  static const bool debug = std::getenv("ROOTED_CODEC_DEBUG") != nullptr;
  return debug;
}

std::string Utf8(const wchar_t* w) {
  std::string out;
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  if (n > 1) {
    out.resize(size_t(n - 1));
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &out[0], n, nullptr, nullptr);
  }
  return out;
}

void CreateSharedGpu() {
  static const D3D_FEATURE_LEVEL kLevels[] = {
      D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
      D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3};
  ID3D11Device* device = nullptr;
  HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                 D3D11_CREATE_DEVICE_VIDEO_SUPPORT, kLevels,
                                 UINT(sizeof(kLevels) / sizeof(kLevels[0])),
                                 D3D11_SDK_VERSION, &device, nullptr, nullptr);
  if (hr == E_INVALIDARG) {  // Windows without D3D 11.1
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                           D3D11_CREATE_DEVICE_VIDEO_SUPPORT, kLevels + 1,
                           UINT(sizeof(kLevels) / sizeof(kLevels[0]) - 1),
                           D3D11_SDK_VERSION, &device, nullptr, nullptr);
  }
  if (FAILED(hr) || !device) {
    g_gpu_error = Hr("D3D11CreateDevice", hr);
    return;
  }
  ComPtr<IDXGIDevice> dxgi;
  ComPtr<IDXGIAdapter> adapter;
  DXGI_ADAPTER_DESC desc = {};
  if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(dxgi.put()))) &&
      SUCCEEDED(dxgi->GetAdapter(adapter.put())) && SUCCEEDED(adapter->GetDesc(&desc))) {
    if (desc.VendorId == 0x1414) {  // Microsoft Basic Render Driver / WARP
      device->Release();
      g_gpu_error = "no hardware GPU (Microsoft Basic Render Driver)";
      return;
    }
    g_gpu_name = Utf8(desc.Description);
  }
  ComPtr<ID3D11Multithread> mt;
  if (FAILED(device->QueryInterface(IID_PPV_ARGS(mt.put())))) {
    device->Release();
    g_gpu_error = "no ID3D11Multithread";
    return;
  }
  mt->SetMultithreadProtected(TRUE);  // decoder MFTs and copies on several threads
  g_device = device;
}

bool SharedGpu(ID3D11Device** out, std::string* error) {
  std::lock_guard<std::mutex> lock(g_gpu_mu);
  if (!g_gpu_tried) {
    g_gpu_tried = true;
    CreateSharedGpu();
  }
  if (!g_device) {
    *error = g_gpu_error.empty() ? "no D3D11 device" : g_gpu_error;
    return false;
  }
  g_device->AddRef();
  *out = g_device;
  return true;
}

bool GpuAllowed(std::string* why) {
  if (!g_gpu_wanted.load()) {
    *why = "off in settings";
    return false;
  }
  if (g_gpu_broken.load()) {
    *why = "off after a GPU decoding error";
    return false;
  }
  return true;
}

bool MakeSample(const std::vector<uint8_t>& data, int64_t pts, int64_t duration,
                bool keyframe, IMFSample** out) {
  ComPtr<IMFMediaBuffer> buffer;
  if (FAILED(MFCreateMemoryBuffer(DWORD(data.size()), buffer.put()))) return false;
  BYTE* dst = nullptr;
  if (FAILED(buffer->Lock(&dst, nullptr, nullptr))) return false;
  std::memcpy(dst, data.data(), data.size());
  buffer->Unlock();
  buffer->SetCurrentLength(DWORD(data.size()));
  ComPtr<IMFSample> sample;
  if (FAILED(MFCreateSample(sample.put()))) return false;
  sample->AddBuffer(buffer.get());
  sample->SetSampleTime(pts);
  if (duration > 0) sample->SetSampleDuration(duration);
  if (keyframe) sample->SetUINT32(MFSampleExtension_CleanPoint, TRUE);
  *out = sample.get();
  (*out)->AddRef();
  return true;
}

// Shared ProcessInput / ProcessOutput loop.
class MftCore {
 public:
  ~MftCore() {
    if (mft_) {
      mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
    }
  }
  IMFTransform* mft() const { return mft_.get(); }
  void Stop() {
    if (mft_) mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
    mft_.Reset();
  }
  IMFTransform** put() { return mft_.put(); }

  bool Start(std::string* error) {
    HRESULT hr = mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    if (SUCCEEDED(hr)) hr = mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    if (FAILED(hr)) {
      *error = Hr("MFT start", hr);
      return false;
    }
    return true;
  }

  // Feeds one sample; |pull| is called for every output sample.
  template <typename Pull>
  bool Feed(IMFSample* sample, Pull pull, std::string* error) {
    for (int attempt = 0; attempt < 3; ++attempt) {
      HRESULT hr = mft_->ProcessInput(0, sample, 0);
      if (SUCCEEDED(hr)) return Drain(pull, error);
      if (hr != MF_E_NOTACCEPTING) {
        *error = Hr("ProcessInput", hr);
        return false;
      }
      if (!Drain(pull, error)) return false;
    }
    *error = "decoder does not accept input";
    return false;
  }

  template <typename Pull>
  bool Drain(Pull pull, std::string* error) {
    for (;;) {
      MFT_OUTPUT_STREAM_INFO info = {};
      HRESULT hr = mft_->GetOutputStreamInfo(0, &info);
      if (FAILED(hr)) {
        *error = Hr("GetOutputStreamInfo", hr);
        return false;
      }
      ComPtr<IMFSample> own;
      MFT_OUTPUT_DATA_BUFFER odb = {};
      odb.dwStreamID = 0;
      bool provides = (info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES |
                                       MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;
      if (!provides) {
        ComPtr<IMFMediaBuffer> buffer;
        DWORD size = std::max<DWORD>(info.cbSize, 4096);
        if (FAILED(MFCreateAlignedMemoryBuffer(
                size, info.cbAlignment ? info.cbAlignment - 1 : 0, buffer.put())) ||
            FAILED(MFCreateSample(own.put()))) {
          *error = "out of memory";
          return false;
        }
        own->AddBuffer(buffer.get());
        odb.pSample = own.get();
      }
      DWORD status = 0;
      hr = mft_->ProcessOutput(0, 1, &odb, &status);
      if (odb.pEvents) odb.pEvents->Release();
      if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
        if (provides && odb.pSample) odb.pSample->Release();
        return true;
      }
      if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
        if (provides && odb.pSample) odb.pSample->Release();
        if (!OnStreamChange(error)) return false;
        continue;
      }
      if (FAILED(hr)) {
        if (provides && odb.pSample) odb.pSample->Release();
        *error = Hr("ProcessOutput", hr);
        return false;
      }
      bool ok = odb.pSample ? pull(odb.pSample, error) : true;
      if (provides && odb.pSample) odb.pSample->Release();
      if (!ok) return false;
    }
  }

  void Flush() { mft_->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0); }

  template <typename Pull>
  bool EndOfStream(Pull pull, std::string* error) {
    mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
    mft_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
    bool ok = Drain(pull, error);
    mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    return ok;
  }

  // Set by the owner: picks the output type again after a format change.
  bool (*on_stream_change)(void* self, std::string* error) = nullptr;
  void* owner = nullptr;

 private:
  bool OnStreamChange(std::string* error) {
    return on_stream_change ? on_stream_change(owner, error) : false;
  }
  ComPtr<IMFTransform> mft_;
};

class MfVideoDecoder : public VideoDecoder {
 public:
  explicit MfVideoDecoder(CodecId codec) : codec_(codec) {
    core_.owner = this;
    core_.on_stream_change = [](void* self, std::string* error) {
      return static_cast<MfVideoDecoder*>(self)->SelectOutput(error);
    };
  }

  bool Configure(const TrackInfo& track, std::string* error) override {
    track_ = track;
    std::string why;
    if (GpuAllowed(&why)) {
      if (Open(true, &why)) return true;
    }
    if (GpuDebug()) std::fprintf(stderr, "mf: video decoding on CPU: %s\n", why.c_str());
    return Open(false, error);
  }

  bool hardware() const override { return gpu_ && last_frame_gpu_; }

  bool Decode(const DecoderInput& input, std::vector<VideoFrame>* out,
              std::string* error) override {
    ComPtr<IMFSample> sample;
    if (!MakeSample(input.data, input.pts, input.duration, input.keyframe,
                    sample.put())) {
      *error = "out of memory";
      return false;
    }
    if (wait_idr_) {
      if (!input.keyframe) return true;  // CPU decoder after a GPU failure
      wait_idr_ = false;
    }
    std::string e;
    if (core_.Feed(sample.get(),
                   [this, out](IMFSample* s, std::string* er) { return Copy(s, out, er); },
                   &e)) {
      return true;
    }
    if (!gpu_) {
      *error = e;
      return false;
    }
    // GPU decoding failed mid-stream (driver error, device removed): CPU
    // decoder from the next IDR (the session sends SPS/PPS before every IDR);
    // the frames in between are lost, the session puts a keyframe after the
    // hole. The GPU stays off for this process.
    g_gpu_broken.store(true);
    std::fprintf(stderr, "mf: GPU video decoding failed (%s), switching to CPU\n", e.c_str());
    if (!Open(false, error)) return false;
    wait_idr_ = !input.keyframe;
    if (!input.keyframe) return true;
    return core_.Feed(sample.get(),
                      [this, out](IMFSample* s, std::string* er) { return Copy(s, out, er); },
                      error);
  }

  void Flush() override { core_.Flush(); }

  bool Drain(std::vector<VideoFrame>* out, std::string* error) override {
    return core_.EndOfStream(
        [this, out](IMFSample* s, std::string* e) { return Copy(s, out, e); }, error);
  }

 private:
  // Creates and starts the decoder MFT; |gpu| attaches the shared D3D11
  // device first (must precede SetInputType).
  bool Open(bool gpu, std::string* error) {
    core_.Stop();
    manager_.Reset();
    staging_.Reset();
    context_.Reset();
    multithread_.Reset();
    device_.Reset();
    gpu_ = false;
    last_frame_gpu_ = false;
    const GUID& subtype = codec_ == CodecId::kHevc ? MFVideoFormat_HEVC
                                                    : MFVideoFormat_H264;
    const CLSID* preferred =
        codec_ == CodecId::kH264 ? &CLSID_MSH264DecoderMFT : nullptr;
    if (!CreateMft(MFT_CATEGORY_VIDEO_DECODER, MFMediaType_Video, subtype,
                   preferred, core_.put())) {
      *error = "codec-unavailable";
      return false;
    }
    if (gpu && !AttachGpu(error)) {
      core_.Stop();
      return false;
    }
    // CODECAPI_AVLowLatencyMode stays off for now: with it the decoder stops
    // holding frames for B-frame reordering, and VOD / most sites use
    // B-frames. Twitch LL streams have none, so stage 7 turns it on per
    // stream once the first GOP shows pts == dts (MEDIA-CODECS-PLAN §9).
    ComPtr<IMFMediaType> in;
    MFCreateMediaType(in.put());
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    in->SetGUID(MF_MT_SUBTYPE, subtype);
    if (track_.width && track_.height) {
      MFSetAttributeSize(in.get(), MF_MT_FRAME_SIZE, track_.width, track_.height);
    }
    in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    HRESULT hr = core_.mft()->SetInputType(0, in.get(), 0);
    if (FAILED(hr)) {
      *error = gpu ? Hr("SetInputType(video, GPU)", hr)
               : codec_ == CodecId::kHevc ? "codec-unavailable"
                                          : Hr("SetInputType(video)", hr);
      core_.Stop();
      return false;
    }
    if (!SelectOutput(error) || !core_.Start(error)) {
      core_.Stop();
      return false;
    }
    gpu_ = gpu;
    if (GpuDebug()) {
      std::fprintf(stderr, "mf: video decoding on %s\n", gpu ? "GPU (D3D11)" : "CPU");
    }
    return true;
  }

  bool AttachGpu(std::string* why) {
    ComPtr<IMFAttributes> attrs;
    if (FAILED(core_.mft()->GetAttributes(attrs.put())) ||
        !MFGetAttributeUINT32(attrs.get(), MF_SA_D3D11_AWARE, FALSE)) {
      *why = "decoder is not D3D11-aware";
      return false;
    }
    if (!SharedGpu(device_.put(), why)) return false;
    UINT token = 0;
    HRESULT hr = MFCreateDXGIDeviceManager(&token, manager_.put());
    if (SUCCEEDED(hr)) hr = manager_->ResetDevice(device_.get(), token);
    if (FAILED(hr)) {
      *why = Hr("MFCreateDXGIDeviceManager", hr);
      return false;
    }
    hr = core_.mft()->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER,
                                     reinterpret_cast<ULONG_PTR>(manager_.get()));
    if (FAILED(hr)) {
      *why = Hr("MFT_MESSAGE_SET_D3D_MANAGER", hr);
      return false;
    }
    device_->GetImmediateContext(context_.put());
    if (!context_ || FAILED(device_->QueryInterface(IID_PPV_ARGS(multithread_.put())))) {
      *why = "no D3D11 context";
      return false;
    }
    return true;
  }

  bool SelectOutput(std::string* error) {
    for (DWORD i = 0;; ++i) {
      ComPtr<IMFMediaType> type;
      HRESULT hr = core_.mft()->GetOutputAvailableType(0, i, type.put());
      if (hr == MF_E_NO_MORE_TYPES) break;
      if (FAILED(hr)) {
        *error = Hr("GetOutputAvailableType(video)", hr);
        return false;
      }
      GUID sub = {};
      type->GetGUID(MF_MT_SUBTYPE, &sub);
      if (sub != MFVideoFormat_NV12) continue;
      hr = core_.mft()->SetOutputType(0, type.get(), 0);
      if (FAILED(hr)) {
        *error = Hr("SetOutputType(NV12)", hr);
        return false;
      }
      UINT32 w = 0, h = 0;
      MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &w, &h);
      coded_w_ = int(w);
      coded_h_ = int(h);
      // Visible area (H.264 pads to 16 lines: 1080 -> 1088).
      MFVideoArea area = {};
      UINT32 size = 0;
      if (SUCCEEDED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE,
                                  reinterpret_cast<UINT8*>(&area), sizeof(area), &size)) &&
          size == sizeof(area) && area.Area.cx > 0 && area.Area.cy > 0) {
        vis_x_ = area.OffsetX.value;
        vis_y_ = area.OffsetY.value;
        vis_w_ = int(area.Area.cx);
        vis_h_ = int(area.Area.cy);
      } else {
        vis_x_ = vis_y_ = 0;
        vis_w_ = coded_w_;
        vis_h_ = coded_h_;
      }
      UINT32 stride = 0;
      default_stride_ = SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride))
                            ? int(int32_t(stride))
                            : coded_w_;
      return true;
    }
    *error = "decoder has no NV12 output";
    return false;
  }

  bool Copy(IMFSample* sample, std::vector<VideoFrame>* out, std::string* error) {
    if (gpu_) {
      ComPtr<IMFMediaBuffer> first;
      ComPtr<IMFDXGIBuffer> dxgi;
      if (SUCCEEDED(sample->GetBufferByIndex(0, first.put())) &&
          SUCCEEDED(first->QueryInterface(IID_PPV_ARGS(dxgi.put())))) {
        last_frame_gpu_ = true;
        return CopyGpu(sample, dxgi.get(), out, error);
      }
      last_frame_gpu_ = false;  // the decoder chose software for this stream
    }
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample->ConvertToContiguousBuffer(buffer.put()))) {
      *error = "ConvertToContiguousBuffer failed";
      return false;
    }
    BYTE* data = nullptr;
    LONG pitch = 0;
    ComPtr<IMF2DBuffer> buffer2d;
    bool locked2d = false;
    if (SUCCEEDED(buffer->QueryInterface(IID_PPV_ARGS(buffer2d.put()))) &&
        SUCCEEDED(buffer2d->Lock2D(&data, &pitch))) {
      locked2d = true;
    } else {
      DWORD length = 0;
      if (FAILED(buffer->Lock(&data, nullptr, &length))) {
        *error = "buffer lock failed";
        return false;
      }
      pitch = default_stride_ > 0 ? default_stride_ : coded_w_;
    }
    const BYTE* uv_plane = data + size_t(pitch) * coded_h_;
    bool ok = Emit(sample, data, uv_plane, size_t(pitch), size_t(pitch) * coded_h_ * 3 / 2, out, error);
    if (locked2d) buffer2d->Unlock2D();
    else buffer->Unlock();
    return ok;
  }

  // Decoded NV12 texture -> staging texture -> system memory.
  bool CopyGpu(IMFSample* sample, IMFDXGIBuffer* dxgi, std::vector<VideoFrame>* out,
               std::string* error) {
    ComPtr<ID3D11Texture2D> texture;
    UINT index = 0;
    HRESULT hr = dxgi->GetResource(IID_PPV_ARGS(texture.put()));
    if (SUCCEEDED(hr)) hr = dxgi->GetSubresourceIndex(&index);
    if (FAILED(hr)) {
      *error = Hr("IMFDXGIBuffer", hr);
      return false;
    }
    D3D11_TEXTURE2D_DESC desc = {};
    texture->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_NV12) {
      *error = "gpu: decoder texture is not NV12";
      return false;
    }
    if (!staging_ || staging_w_ != desc.Width || staging_h_ != desc.Height) {
      staging_.Reset();
      D3D11_TEXTURE2D_DESC s = {};
      s.Width = desc.Width;
      s.Height = desc.Height;
      s.MipLevels = 1;
      s.ArraySize = 1;
      s.Format = DXGI_FORMAT_NV12;
      s.SampleDesc.Count = 1;
      s.Usage = D3D11_USAGE_STAGING;
      s.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      hr = device_->CreateTexture2D(&s, nullptr, staging_.put());
      if (FAILED(hr)) {
        *error = Hr("CreateTexture2D(staging)", hr);
        return false;
      }
      staging_w_ = desc.Width;
      staging_h_ = desc.Height;
    }
    multithread_->Enter();
    context_->CopySubresourceRegion(staging_.get(), 0, 0, 0, 0, texture.get(), index, nullptr);
    D3D11_MAPPED_SUBRESOURCE map = {};
    hr = context_->Map(staging_.get(), 0, D3D11_MAP_READ, 0, &map);
    bool ok = false;
    if (FAILED(hr)) {
      *error = Hr("Map(staging)", hr);
    } else {
      const BYTE* y = static_cast<const BYTE*>(map.pData);
      const BYTE* uv = y + size_t(map.RowPitch) * desc.Height;
      ok = Emit(sample, y, uv, map.RowPitch, size_t(map.RowPitch) * desc.Height * 3 / 2, out, error);
      context_->Unmap(staging_.get(), 0);
    }
    multithread_->Leave();
    return ok;
  }

  // Copies the visible area of one NV12 picture (|size| bytes readable from
  // |y|) into a VideoFrame.
  bool Emit(IMFSample* sample, const BYTE* data, const BYTE* uv_plane, size_t pitch,
            size_t size, std::vector<VideoFrame>* out, std::string* error) {
    int w = vis_w_ & ~1, h = vis_h_ & ~1;  // VP9 / NV12 want even sizes
    if (w <= 0 || h <= 0 || size_t(vis_x_) + size_t(w) > pitch ||
        size_t(uv_plane - data) + (size_t(vis_y_ / 2) + size_t(h / 2)) * pitch > size ||
        (size_t(vis_y_) + size_t(h)) * pitch > size_t(uv_plane - data)) {
      *error = "decoder picture smaller than its visible area";
      return false;
    }
    VideoFrame f;
    LONGLONG t = 0;
    f.pts = SUCCEEDED(sample->GetSampleTime(&t)) ? t : 0;
    f.duration = SUCCEEDED(sample->GetSampleDuration(&t)) ? t : 0;
    f.width = w;
    f.height = h;
    f.nv12.resize(size_t(w) * h * 3 / 2);
    const BYTE* y = data + size_t(vis_y_) * pitch + vis_x_;
    // Chroma plane starts after the coded (padded) height.
    const BYTE* uv = uv_plane + size_t(vis_y_ / 2) * pitch + (vis_x_ & ~1);
    for (int r = 0; r < h; ++r) {
      std::memcpy(&f.nv12[size_t(r) * w], y + size_t(r) * pitch, size_t(w));
    }
    uint8_t* dst_uv = f.nv12.data() + size_t(w) * h;
    for (int r = 0; r < h / 2; ++r) {
      std::memcpy(dst_uv + size_t(r) * w, uv + size_t(r) * pitch, size_t(w));
    }
    out->push_back(std::move(f));
    return true;
  }

  CodecId codec_;
  TrackInfo track_;
  MftCore core_;
  ComPtr<ID3D11Device> device_;
  ComPtr<ID3D11DeviceContext> context_;
  ComPtr<ID3D11Multithread> multithread_;
  ComPtr<IMFDXGIDeviceManager> manager_;
  ComPtr<ID3D11Texture2D> staging_;
  UINT staging_w_ = 0, staging_h_ = 0;
  bool gpu_ = false, last_frame_gpu_ = false, wait_idr_ = false;
  int coded_w_ = 0, coded_h_ = 0, default_stride_ = 0;
  int vis_x_ = 0, vis_y_ = 0, vis_w_ = 0, vis_h_ = 0;
};

// AudioSpecificConfig core sampling rate and channel configuration.
void AscCore(const std::vector<uint8_t>& asc, UINT32* rate, UINT32* channels) {
  static const UINT32 kRates[13] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                    22050, 16000, 12000, 11025, 8000,  7350};
  if (asc.size() < 2) return;
  unsigned aot = asc[0] >> 3;
  unsigned bit = 5;
  if (aot == 31) bit += 6;
  auto read = [&](unsigned n) {
    unsigned v = 0;
    for (unsigned i = 0; i < n; ++i, ++bit) {
      if (bit / 8 >= asc.size()) return v;
      v = (v << 1) | ((asc[bit / 8] >> (7 - bit % 8)) & 1u);
    }
    return v;
  };
  unsigned index = read(4);
  if (index == 15) *rate = read(24);
  else if (index < 13) *rate = kRates[index];
  unsigned cfg = read(4);
  static const UINT32 kCh[8] = {0, 1, 2, 3, 4, 5, 6, 8};
  if (cfg > 0 && cfg < 8) *channels = kCh[cfg];
}

class MfAudioDecoder : public AudioDecoder {
 public:
  explicit MfAudioDecoder(CodecId codec) : codec_(codec) {
    core_.owner = this;
    core_.on_stream_change = [](void* self, std::string* error) {
      return static_cast<MfAudioDecoder*>(self)->SelectOutput(error);
    };
  }

  bool Configure(const TrackInfo& track, std::string* error) override {
    const GUID& subtype = codec_ == CodecId::kAac    ? MFAudioFormat_AAC
                          : codec_ == CodecId::kAc3 ? MFAudioFormat_Dolby_AC3
                                                    : MFAudioFormat_Dolby_DDPlus;
    const CLSID* preferred = codec_ == CodecId::kAac ? &CLSID_MSAACDecMFT : nullptr;
    if (!CreateMft(MFT_CATEGORY_AUDIO_DECODER, MFMediaType_Audio, subtype,
                   preferred, core_.put())) {
      *error = "codec-unavailable";
      return false;
    }
    ComPtr<IMFMediaType> in;
    MFCreateMediaType(in.put());
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    in->SetGUID(MF_MT_SUBTYPE, subtype);
    UINT32 rate = track.sample_rate ? track.sample_rate : 48000;
    UINT32 channels = track.channels ? track.channels : 2;
    if (codec_ == CodecId::kAac) {
      AscCore(track.codec_config, &rate, &channels);
      in->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0);  // raw AAC frames
      in->SetUINT32(MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0xFE);
      // HEAACWAVEINFO tail (12 bytes) + AudioSpecificConfig.
      std::vector<UINT8> user(12, 0);
      user[2] = 0xFE;  // wAudioProfileLevelIndication = 0xFE (unknown)
      user.insert(user.end(), track.codec_config.begin(), track.codec_config.end());
      in->SetBlob(MF_MT_USER_DATA, user.data(), UINT32(user.size()));
    }
    in->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
    in->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, channels);
    HRESULT hr = core_.mft()->SetInputType(0, in.get(), 0);
    if (FAILED(hr)) {
      *error = codec_ == CodecId::kAac ? Hr("SetInputType(audio)", hr)
                                       : "codec-unavailable";
      return false;
    }
    if (!SelectOutput(error)) return false;
    return core_.Start(error);
  }

  bool Decode(const DecoderInput& input, std::vector<AudioFrame>* out,
              std::string* error) override {
    ComPtr<IMFSample> sample;
    if (!MakeSample(input.data, input.pts, input.duration, true, sample.put())) {
      *error = "out of memory";
      return false;
    }
    return core_.Feed(sample.get(),
                      [this, out](IMFSample* s, std::string* e) { return Copy(s, out, e); },
                      error);
  }

  void Flush() override { core_.Flush(); }

  bool Drain(std::vector<AudioFrame>* out, std::string* error) override {
    return core_.EndOfStream(
        [this, out](IMFSample* s, std::string* e) { return Copy(s, out, e); }, error);
  }

 private:
  bool SelectOutput(std::string* error) {
    // Prefer float; fall back to 16-bit PCM (older decoders).
    for (int pass = 0; pass < 2; ++pass) {
      for (DWORD i = 0;; ++i) {
        ComPtr<IMFMediaType> type;
        HRESULT hr = core_.mft()->GetOutputAvailableType(0, i, type.put());
        if (hr == MF_E_NO_MORE_TYPES) break;
        if (FAILED(hr)) {
          *error = Hr("GetOutputAvailableType(audio)", hr);
          return false;
        }
        GUID sub = {};
        type->GetGUID(MF_MT_SUBTYPE, &sub);
        UINT32 bits = 0;
        type->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
        bool want = pass == 0 ? (sub == MFAudioFormat_Float && bits == 32)
                              : (sub == MFAudioFormat_PCM && bits == 16);
        if (!want) continue;
        if (FAILED(core_.mft()->SetOutputType(0, type.get(), 0))) continue;
        UINT32 rate = 0, ch = 0;
        type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
        type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch);
        out_rate_ = int(rate);
        out_channels_ = int(ch);
        float_ = pass == 0;
        return out_rate_ > 0 && out_channels_ > 0;
      }
    }
    *error = "audio decoder has no PCM output";
    return false;
  }

  bool Copy(IMFSample* sample, std::vector<AudioFrame>* out, std::string* error) {
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample->ConvertToContiguousBuffer(buffer.put()))) {
      *error = "ConvertToContiguousBuffer failed";
      return false;
    }
    BYTE* data = nullptr;
    DWORD length = 0;
    if (FAILED(buffer->Lock(&data, nullptr, &length))) {
      *error = "buffer lock failed";
      return false;
    }
    AudioFrame f;
    LONGLONG t = 0;
    f.pts = SUCCEEDED(sample->GetSampleTime(&t)) ? t : -1;
    f.sample_rate = out_rate_;
    f.channels = out_channels_;
    if (float_) {
      f.pcm.resize(length / sizeof(float));
      std::memcpy(f.pcm.data(), data, f.pcm.size() * sizeof(float));
    } else {
      size_t n = length / 2;
      f.pcm.resize(n);
      const int16_t* s = reinterpret_cast<const int16_t*>(data);
      for (size_t i = 0; i < n; ++i) f.pcm[i] = float(s[i]) / 32768.f;
    }
    buffer->Unlock();
    // Whole frames only.
    f.pcm.resize(f.pcm.size() / size_t(out_channels_) * size_t(out_channels_));
    if (!f.pcm.empty()) out->push_back(std::move(f));
    return true;
  }

  CodecId codec_;
  MftCore core_;
  int out_rate_ = 0, out_channels_ = 0;
  bool float_ = true;
};

std::unique_ptr<VideoDecoder> MakeVideo(CodecId codec) {
  if (codec != CodecId::kH264 && codec != CodecId::kHevc) return nullptr;
  return std::unique_ptr<VideoDecoder>(new MfVideoDecoder(codec));
}

std::unique_ptr<AudioDecoder> MakeAudio(CodecId codec) {
  if (codec != CodecId::kAac && codec != CodecId::kAc3 && codec != CodecId::kEac3) {
    return nullptr;
  }
  return std::unique_ptr<AudioDecoder>(new MfAudioDecoder(codec));
}

bool HasDecoder(const GUID& category, const GUID& major, const GUID& subtype,
                const CLSID* preferred) {
  ComPtr<IMFTransform> mft;
  return CreateMft(category, major, subtype, preferred, mft.put());
}

}  // namespace

bool PlatformStartup(std::string* error) {
  HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
    *error = Hr("CoInitializeEx", hr);
    return false;
  }
  hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
  if (FAILED(hr)) {
    // Windows N / KN without the Media Feature Pack, Server without
    // Server-Media-Foundation.
    *error = Hr("MFStartup", hr);
    return false;
  }
  return true;
}

void PlatformThreadInit() { CoInitializeEx(nullptr, COINIT_MULTITHREADED); }
void PlatformThreadExit() { CoUninitialize(); }
void PlatformShutdown() {
  MFShutdown();
  CoUninitialize();
}

void PlatformSetGpuDecode(bool enabled) { g_gpu_wanted.store(enabled); }

DecoderFactory PlatformDecoderFactory() {
  DecoderFactory f;
  f.video = &MakeVideo;
  f.audio = &MakeAudio;
  return f;
}

std::string PlatformProbeJson() {
  bool h264 = HasDecoder(MFT_CATEGORY_VIDEO_DECODER, MFMediaType_Video,
                         MFVideoFormat_H264, &CLSID_MSH264DecoderMFT);
  bool hevc = HasDecoder(MFT_CATEGORY_VIDEO_DECODER, MFMediaType_Video,
                         MFVideoFormat_HEVC, nullptr);
  bool aac = HasDecoder(MFT_CATEGORY_AUDIO_DECODER, MFMediaType_Audio,
                        MFAudioFormat_AAC, &CLSID_MSAACDecMFT);
  bool ac3 = HasDecoder(MFT_CATEGORY_AUDIO_DECODER, MFMediaType_Audio,
                        MFAudioFormat_Dolby_AC3, nullptr);
  bool eac3 = HasDecoder(MFT_CATEGORY_AUDIO_DECODER, MFMediaType_Audio,
                         MFAudioFormat_Dolby_DDPlus, nullptr);
  auto b = [](bool v) { return v ? "true" : "false"; };
  std::string json = "{\"h264\":";
  json += b(h264);
  json += ",\"aac\":";
  json += b(aac);
  json += ",\"hevc\":";
  json += b(hevc);
  json += ",\"ac3\":";
  json += b(ac3);
  json += ",\"eac3\":";
  json += b(eac3);
  // GPU video decoding: "gpu" = adapter name when the H.264 decoder accepts
  // the D3D11 device, otherwise "" and the reason in "gpuNote".
  std::string gpu, note;
  if (GpuAllowed(&note)) {
    ComPtr<ID3D11Device> device;
    if (SharedGpu(device.put(), &note)) {
      ComPtr<IMFTransform> mft;
      ComPtr<IMFAttributes> attrs;
      UINT token = 0;
      ComPtr<IMFDXGIDeviceManager> manager;
      if (!h264 || FAILED(CoCreateInstance(CLSID_MSH264DecoderMFT, nullptr, CLSCTX_INPROC_SERVER,
                                           IID_PPV_ARGS(mft.put())))) {
        note = "no H.264 decoder";
      } else if (FAILED(mft->GetAttributes(attrs.put())) ||
                 !MFGetAttributeUINT32(attrs.get(), MF_SA_D3D11_AWARE, FALSE)) {
        note = "decoder is not D3D11-aware";
      } else if (FAILED(MFCreateDXGIDeviceManager(&token, manager.put())) ||
                 FAILED(manager->ResetDevice(device.get(), token)) ||
                 FAILED(mft->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER,
                                            reinterpret_cast<ULONG_PTR>(manager.get())))) {
        note = "decoder refused the D3D11 device";
      } else {
        std::lock_guard<std::mutex> lock(g_gpu_mu);
        gpu = g_gpu_name.empty() ? "GPU" : g_gpu_name;
      }
    }
  }
  auto quote = [](const std::string& v) {
    std::string out = "\"";
    for (unsigned char c : v) {
      if (c == '"' || c == '\\') out += '\\';
      if (c < 0x20) continue;
      out += char(c);
    }
    return out + "\"";
  };
  json += ",\"gpu\":" + quote(gpu) + ",\"gpuNote\":" + quote(note) + "}";
  return json;
}

}  // namespace rooted_codec
