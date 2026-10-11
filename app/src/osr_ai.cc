#include "osr_ai.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <utility>

#include "include/base/cef_callback.h"
#include "include/cef_devtools_message_observer.h"
#include "include/cef_image.h"
#include "include/cef_parser.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_closure_task.h"

int RootedDevToolsNextId();  // ai_network.cc: shared explicit DevTools message id

#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002
#endif

bool RootedOsrCapture(HWND hwnd, bool client_only, rooted::osr::Image* out) {
  if (!hwnd || !::IsWindow(hwnd) || !out) return false;
  RECT rc{};
  if (client_only) ::GetClientRect(hwnd, &rc);
  else {
    ::GetWindowRect(hwnd, &rc);
    ::OffsetRect(&rc, -rc.left, -rc.top);
  }
  const int w = rc.right - rc.left, h = rc.bottom - rc.top;
  if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return false;
  HDC screen = ::GetDC(nullptr);
  HDC dc = ::CreateCompatibleDC(screen);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;  // top-down
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP bmp = ::CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  bool ok = false;
  if (dc && bmp && bits) {
    HGDIOBJ old = ::SelectObject(dc, bmp);
    ok = ::PrintWindow(hwnd, dc, (client_only ? PW_CLIENTONLY : 0) | PW_RENDERFULLCONTENT) != FALSE;
    ::GdiFlush();
    if (ok) {
      out->Resize(w, h);
      const uint32_t* src = static_cast<const uint32_t*>(bits);
      for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i) out->px[i] = src[i] | 0xFF000000u;  // GDI leaves alpha undefined
    }
    ::SelectObject(dc, old);
  }
  if (bmp) ::DeleteObject(bmp);
  if (dc) ::DeleteDC(dc);
  ::ReleaseDC(nullptr, screen);
  if (ok && rooted::osr::LooksBlank(*out)) {
    RootedOsrLog("capture: blank PrintWindow, no snapshot motion");
    ok = false;
  }
  return ok;
}

namespace {
class AiShot : public CefDevToolsMessageObserver {
 public:
  using Done = std::function<void(bool, rooted::osr::Image)>;
  AiShot(CefRefPtr<CefBrowser> browser, Done done) : browser_(browser), done_(std::move(done)) {}
  void Start(int timeout_ms) {
    CefRefPtr<AiShot> self = this;
    reg_ = browser_->GetHost()->AddDevToolsMessageObserver(this);
    id_ = RootedDevToolsNextId();
    auto params = CefDictionaryValue::Create();
    params->SetString("format", "png");
    params->SetBool("fromSurface", true);
    params->SetBool("captureBeyondViewport", false);
    if (!reg_ || !browser_->GetHost()->ExecuteDevToolsMethod(id_, "Page.captureScreenshot", params)) {
      Finish(false, rooted::osr::Image{}, "captureScreenshot unavailable");
      return;
    }
    CefPostDelayedTask(TID_UI, base::BindOnce(&AiShot::Timeout, self, id_), (std::max)(50, timeout_ms));
  }
  static void Timeout(CefRefPtr<AiShot> self, int id) {
    if (self->id_ == id) self->Finish(false, rooted::osr::Image{}, "captureScreenshot timeout");
  }
  void OnDevToolsMethodResult(CefRefPtr<CefBrowser>, int id, bool success, const void* result, size_t size) override {
    if (id != id_ || !done_) return;
    rooted::osr::Image image;
    std::string why;
    if (!success || !result || size == 0 || size > 96u * 1024u * 1024u) why = "captureScreenshot failed";
    else Decode(std::string(static_cast<const char*>(result), size), &image, &why);
    Finish(why.empty(), std::move(image), why);
  }

 private:
  static void Decode(const std::string& json, rooted::osr::Image* out, std::string* why) {
    auto value = CefParseJSON(json, JSON_PARSER_RFC);
    auto dict = value && value->GetType() == VTYPE_DICTIONARY ? value->GetDictionary() : nullptr;
    const std::string data = dict && dict->GetType("data") == VTYPE_STRING ? dict->GetString("data").ToString() : std::string();
    auto png = data.empty() ? nullptr : CefBase64Decode(data);
    if (!png || png->GetSize() == 0) { *why = "captureScreenshot: no data"; return; }
    std::vector<unsigned char> bytes(png->GetSize());
    png->GetData(bytes.data(), bytes.size(), 0);
    auto image = CefImage::CreateImage();
    int w = 0, h = 0;
    auto bitmap = image && image->AddPNG(1.0f, bytes.data(), bytes.size())
                      ? image->GetAsBitmap(1.0f, CEF_COLOR_TYPE_BGRA_8888, CEF_ALPHA_TYPE_PREMULTIPLIED, w, h)
                      : nullptr;
    if (!bitmap || w <= 0 || h <= 0 || w > 16384 || h > 16384 || bitmap->GetSize() < static_cast<size_t>(w) * h * 4) {
      *why = "captureScreenshot: PNG decode failed";
      return;
    }
    out->Resize(w, h);
    bitmap->GetData(out->px.data(), static_cast<size_t>(w) * h * 4, 0);
    for (auto& p : out->px) p |= 0xFF000000u;  // the viewport is opaque
    if (rooted::osr::LooksBlank(*out)) *why = "captureScreenshot: blank picture";
  }
  void Finish(bool ok, rooted::osr::Image image, const std::string& why) {
    CefRefPtr<AiShot> keep = this;
    if (!done_) return;
    id_ = -1;
    auto done = std::move(done_);
    done_ = nullptr;
    reg_ = nullptr;
    browser_ = nullptr;
    if (!ok) RootedOsrLog("ai: " + why);
    done(ok, std::move(image));
  }
  CefRefPtr<CefBrowser> browser_;
  CefRefPtr<CefRegistration> reg_;
  Done done_;
  int id_ = 0;
  IMPLEMENT_REFCOUNTING(AiShot);
};
}  // namespace

void RootedAiDevToolsShot(CefRefPtr<CefBrowser> browser, int timeout_ms, std::function<void(bool, rooted::osr::Image)> done) {
  if (!done) return;
  if (!browser || !browser->GetHost()) {
    done(false, rooted::osr::Image{});
    return;
  }
  CefRefPtr<AiShot> shot = new AiShot(browser, std::move(done));
  shot->Start(timeout_ms);
}

void RootedAiFitShot(rooted::osr::Image& shot, int w, int h, int radius) {
  if (shot.Empty() || w <= 0 || h <= 0) return;
  if (shot.w != w || shot.h != h) {
    rooted::osr::Source src;
    src.Set(shot);
    rooted::osr::Image fit;
    fit.Resize(w, h);
    const double kx = static_cast<double>(src.image().w) / w, ky = static_cast<double>(src.image().h) / h;
    for (int y = 0; y < h; ++y) {
      uint32_t* row = fit.Row(y);
      for (int x = 0; x < w; ++x) {
        double c[4];
        src.Bilinear((std::min)(shot.w - 0.5, (std::max)(0.5, (x + 0.5) * kx)), (std::min)(shot.h - 0.5, (std::max)(0.5, (y + 0.5) * ky)), c);
        const auto ch = [](double v) { return static_cast<uint32_t>(std::lround((std::min)(255.0, (std::max)(0.0, v)))); };
        row[x] = 0xFF000000u | (ch(c[2]) << 16) | (ch(c[1]) << 8) | ch(c[0]);
      }
    }
    shot = std::move(fit);
  }
  if (radius <= 0) return;
  // Float card: the window region rounds it; the snapshot gets the same AA corners.
  const rooted::osr::Rect r{0, 0, static_cast<double>(shot.w), static_cast<double>(shot.h)};
  for (int y = 0; y < shot.h; ++y) {
    if (y >= radius && y < shot.h - radius) continue;
    uint32_t* row = shot.Row(y);
    for (int x = 0; x < shot.w; ++x) {
      const double c = rooted::osr::RoundRectCoverage(x, y, r, radius);
      if (c >= 1) continue;
      const uint32_t p = row[x];
      const auto ch = [&](int sh) { return static_cast<uint32_t>(std::lround(((p >> sh) & 255) * c)) << sh; };
      row[x] = ch(24) | ch(16) | ch(8) | ch(0);
    }
  }
}

CefRefPtr<RootedAiStage> RootedAiStage::Create(HWND main) {
  if (!RootedOsrFeature("ai") || !main) return nullptr;
  CefRefPtr<RootedAiStage> s = new RootedAiStage(main);
  if (!s->CreateWindowNow()) {
    RootedOsrLog("ai: stage window failed, native motion");
    return nullptr;
  }
  s->SetHitRect(RECT{0, 0, 0, 0});  // never takes input
  s->SetInputEnabled(false);
  return s;
}

RootedAiStage::RootedAiStage(HWND main) : RootedOsrSurface(main, Options{false, false}) {}

void RootedAiStage::Play(rooted::osr::Effect effect, const rooted::osr::Image& snapshot, const RECT& card, const RECT& anchor,
                         bool ai_right, uint32_t accent, bool show, int ms, std::function<void()> on_done,
                         std::shared_ptr<const rooted::osr::CustomMotion> custom) {
  if (!hwnd() || snapshot.Empty()) return;
  RECT client{};
  ::GetClientRect(parent(), &client);
  SetOutput(client, client);
  snap_.Set(snapshot);
  using rooted::osr::Rect;
  scene_ = rooted::osr::Scene{};
  scene_.inner = Rect{static_cast<double>(card.left), static_cast<double>(card.top), static_cast<double>(snapshot.w), static_cast<double>(snapshot.h)};
  scene_.R = scene_.inner;
  scene_.A = Rect{static_cast<double>(anchor.left), static_cast<double>(anchor.top), static_cast<double>(anchor.right - anchor.left),
                  static_cast<double>(anchor.bottom - anchor.top)};
  scene_.dir = rooted::osr::DirectionFor(scene_.inner, scene_.A);
  scene_.scale = Scale();
  scene_.accent = accent;
  scene_.stage_w = client.right;
  scene_.stage_h = client.bottom;
  scene_.ai_right = ai_right;
  scene_.scrim = 0;
  custom_ = std::move(custom);
  scene_.custom = custom_.get();
  effect_ = effect == rooted::osr::Effect::kCustom && !custom_ ? rooted::osr::Effect::kFade : effect;
  show_ = show;
  hold_ = 0;
  u_ = show ? 0.0 : 1.0;
  duration_ = (std::max)(1, ms);
  on_done_ = std::move(on_done);
  started_ = std::chrono::steady_clock::now();
  playing_ = true;
  Draw();
  Raise();
  ShowWindowNow(true);
  SetTicking(true);
}

void RootedAiStage::Stop() {
  playing_ = false;
  hold_ = 0;
  on_done_ = nullptr;
  SetTicking(false);
  ShowWindowNow(false);
}

void RootedAiStage::Draw() {
  const RECT o = output();
  const int w = o.right - o.left, h = o.bottom - o.top;
  if (w <= 0 || h <= 0) return;
  if (out_.w != w || out_.h != h) out_.Resize(w, h);
  rooted::osr::Render(effect_, true, snap_, scene_, u_, out_);
  Present(out_);
}

void RootedAiStage::OnTick() {
  if (hold_ > 0) {
    if (--hold_ == 0) {
      SetTicking(false);
      ShowWindowNow(false);
    }
    return;
  }
  if (!playing_) {
    SetTicking(false);
    return;
  }
  const double k = rooted::osr::Clamp01(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started_).count() / duration_);
  u_ = show_ ? k : 1.0 - k;
  Draw();
  if (k < 1) return;
  playing_ = false;
  auto done = std::move(on_done_);
  on_done_ = nullptr;
  if (show_) hold_ = 2;  // live window under the last frame for two vsyncs
  else {
    SetTicking(false);
    ShowWindowNow(false);
  }
  if (done) done();
}
