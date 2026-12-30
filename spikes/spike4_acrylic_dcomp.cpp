// Spike 4: is the documented system backdrop / DWM corners / DirectComposition
// path available on this build? Creates one small tool window for <1 s and
// destroys it. No Desktop changes, no input capture.

#include <windows.h>
#include <dwmapi.h>
#include <d2d1.h>
#include <dcomp.h>
#include <dwrite.h>

#include <cstdio>

#include "spike_common.h"

namespace {

constexpr UINT kTimerId = 1;
constexpr DWORD kDwmWaWindowCornerPreference = 33;
constexpr DWORD kDwmWaSystemBackdropType = 38;
constexpr DWORD kDwmSbtTransientWindow = 3;  // acrylic for transient windows
constexpr DWORD kDwmWcpRound = 2;

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(hwnd, &ps);
      RECT rc;
      GetClientRect(hwnd, &rc);
      FillRect(dc, &rc, reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1));
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_TIMER:
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

int main() {
  spike::PrintHeader("spike4 backdrop / corners / DirectComposition",
                     "verify documented DWM APIs and DComp animation prerequisites");

  const unsigned build = spike::OsBuild();
  std::printf("system backdrop requires build >= 22621; this build = %u -> %s\n",
              build, build >= 22621 ? "expected available" : "expected unavailable");

  BOOL composition = FALSE;
  const HRESULT compHr = DwmIsCompositionEnabled(&composition);
  std::printf("DwmIsCompositionEnabled: hr=0x%08lx enabled=%d\n", compHr,
              composition);

  ID2D1Factory* d2d = nullptr;
  const HRESULT d2dHr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d);
  std::printf("D2D1CreateFactory: hr=0x%08lx\n", d2dHr);
  if (d2d) d2d->Release();

  IDCompositionDevice* device = nullptr;
  const HRESULT dcompHr = DCompositionCreateDevice(
      nullptr, __uuidof(IDCompositionDevice),
      reinterpret_cast<void**>(&device));
  std::printf("DCompositionCreateDevice: hr=0x%08lx\n", dcompHr);

  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"LongDesktopSpike4";
  wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
  if (!RegisterClassExW(&wc)) {
    std::printf("RESULT: FAIL - RegisterClassEx (err=%lu)\n", GetLastError());
    if (device) device->Release();
    return 2;
  }

  HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE,
                              wc.lpszClassName, L"LongDesktop spike4",
                              WS_POPUP, 100, 100, 400, 300, nullptr, nullptr,
                              wc.hInstance, nullptr);
  std::printf("CreateWindowEx: %s (err=%lu)\n", hwnd ? "ok" : "FAILED",
              hwnd ? 0 : GetLastError());
  if (!hwnd) {
    if (device) device->Release();
    return 2;
  }

  DWORD backdrop = kDwmSbtTransientWindow;
  const HRESULT backdropHr = DwmSetWindowAttribute(
      hwnd, kDwmWaSystemBackdropType, &backdrop, sizeof(backdrop));
  std::printf("DWMWA_SYSTEMBACKDROP_TYPE(acrylic): hr=0x%08lx -> %s\n",
              backdropHr, SUCCEEDED(backdropHr) ? "supported" : "NOT supported");

  DWORD corner = kDwmWcpRound;
  const HRESULT cornerHr = DwmSetWindowAttribute(
      hwnd, kDwmWaWindowCornerPreference, &corner, sizeof(corner));
  std::printf("DWMWA_WINDOW_CORNER_PREFERENCE(round): hr=0x%08lx -> %s\n",
              cornerHr, SUCCEEDED(cornerHr) ? "supported" : "NOT supported");

  std::printf("SetLayeredWindowAttributes(alpha=200): %d\n",
              SetLayeredWindowAttributes(hwnd, 0, 200, LWA_ALPHA));

  if (device) {
    IDCompositionTarget* target = nullptr;
    IDCompositionVisual* visual = nullptr;
    const HRESULT tHr = device->CreateTargetForHwnd(hwnd, TRUE, &target);
    const HRESULT vHr = device->CreateVisual(&visual);
    std::printf("CreateTargetForHwnd: hr=0x%08lx; CreateVisual: hr=0x%08lx\n",
                tHr, vHr);
    if (SUCCEEDED(tHr) && SUCCEEDED(vHr)) {
      target->SetRoot(visual);
      std::printf("Commit: hr=0x%08lx\n", device->Commit());
    }
    if (visual) visual->Release();
    if (target) target->Release();
  }

  ShowWindow(hwnd, SW_SHOWNOACTIVATE);
  SetTimer(hwnd, kTimerId, 900, nullptr);
  MSG msg = {};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  if (device) device->Release();
  const bool animatedPath = SUCCEEDED(dcompHr) && SUCCEEDED(d2dHr) &&
                            SUCCEEDED(compHr);
  std::printf("RESULT: %s - backdrop=%s, corners=%s, dcomp-animation=%s\n",
              animatedPath ? "PASS" : "FAIL",
              SUCCEEDED(backdropHr) ? "system acrylic" : "fallback needed",
              SUCCEEDED(cornerHr) ? "dwm" : "d2d self-drawn needed",
              animatedPath ? "available" : "unavailable");
  return animatedPath ? 0 : 2;
}
