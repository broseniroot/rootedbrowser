#include "window_layout.h"

#include "include/cef_image.h"
#include "include/views/cef_display.h"
#include "window_icons.inc"

namespace rooted::linux_pilot {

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
  auto display = window->GetDisplay();
  if (!display) display = CefDisplay::GetPrimaryDisplay();
  window->CenterWindow(PilotWindowSize(display ? display->GetWorkArea() : CefRect()));
}

}  // namespace rooted::linux_pilot
