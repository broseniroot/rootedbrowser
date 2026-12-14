#include "window_layout.h"

#include "include/cef_image.h"
#include "include/views/cef_display.h"
#include "window_icons.inc"

namespace rooted::linux_pilot {

namespace {
CefRect WorkArea(CefRefPtr<CefWindow> window) {
  auto display = window && window->IsValid() && !window->IsClosed() ? window->GetDisplay() : nullptr;
  if (!display) display = CefDisplay::GetPrimaryDisplay();
  return display ? display->GetWorkArea() : CefRect();
}
}  // namespace

CefSize PilotWindowMinimum(CefRefPtr<CefView> view) {
  return PilotMinimumSize(WorkArea(view && view->IsValid() ? view->GetWindow() : nullptr));
}

void CenterPilotWindow(CefRefPtr<CefWindow> window) {
  // Use the original ICO layers for both title and task switcher. Do not
  // perform file I/O on the CEF UI thread or expose icons to web content.
  auto title = CefImage::CreateImage();
  auto app = CefImage::CreateImage();
  for (const auto& icon : kPilotIcons) {
    if (icon.size <= 32)
      title->AddPNG(icon.size / 16.f, icon.data, icon.bytes);
    if (icon.size >= 32)
      app->AddPNG(icon.size / 32.f, icon.data, icon.bytes);
  }
  if (!title->IsEmpty()) window->SetWindowIcon(title);
  if (!app->IsEmpty()) window->SetWindowAppIcon(app);
  window->CenterWindow(PilotWindowSize(WorkArea(window)));
}

}  // namespace rooted::linux_pilot
