#include "rooted_app.h"

#include "include/cef_scheme.h"
#include "include/wrapper/cef_helpers.h"
#include "scheme.h"

void RootedApp::OnContextInitialized() {
  CEF_REQUIRE_UI_THREAD();
  CefRegisterSchemeHandlerFactory("rooted", "",
                                  new UiSchemeFactory(ExeDirW() + L"\\ui"));
}
