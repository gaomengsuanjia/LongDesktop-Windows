#include "ld/app/application.h"

#include <windows.h>

namespace {

// The desktop ListView (explorer) and the low-level mouse hook both work in
// *physical* screen coordinates. Being DPI-unaware made Windows stretch our
// panel surface to the 125% scale factor, blurring every glyph and icon while
// leaving hit testing in a different coordinate space. Set per-monitor v2
// before any window, DC or D2D factory is created. Dynamic lookup keeps the
// binary loadable on older Windows 10 builds (falls back to unaware).
void EnablePerMonitorDpiAwareness() {
  HMODULE user32 = LoadLibraryW(L"user32.dll");
  if (!user32) return;
  auto setDpi = reinterpret_cast<BOOL(WINAPI*)(void*)>(
      GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
  if (setDpi) {
    // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (DPI_AWARENESS_CONTEXT)-4
    setDpi(reinterpret_cast<void*>(static_cast<INT_PTR>(-4)));
  }
  FreeLibrary(user32);
}

}  // namespace

int main(int argc, char** argv) {
  EnablePerMonitorDpiAwareness();
  ld::app::Application app;
  return app.Run(argc, argv);
}
