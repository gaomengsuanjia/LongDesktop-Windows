// Spike 6: which IDCompositionDevice::CreateSurface format/alpha combination
// actually works on this build, and does BeginDraw return a D2D1 device
// context we can render into? Creates one hidden tool window, no Desktop I/O.

#include <windows.h>
#include <d2d1_1.h>
#include <dcomp.h>
#include <dwmapi.h>

#include <cstdio>

#include "spike_common.h"

namespace {

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_DESTROY) PostQuitMessage(0);
  return DefWindowProcW(hwnd, msg, wp, lp);
}

struct Case {
  DXGI_FORMAT format;
  DXGI_ALPHA_MODE alpha;
  const char* name;
};

const char* Hr(unsigned hr) {
  static char buf[32];
  std::snprintf(buf, sizeof(buf), "0x%08X", hr);
  return buf;
}

}  // namespace

int main() {
  spike::PrintHeader("spike6 DComp surface / BeginDraw capabilities",
                     "find the CreateSurface combination that works on this build");

  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"LongDesktopSpike6";
  if (!RegisterClassExW(&wc)) {
    std::printf("RESULT: FAIL - RegisterClassEx\n");
    return 2;
  }
  HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED,
                              wc.lpszClassName, L"LongDesktop spike6", WS_POPUP,
                              10, 10, 400, 300, nullptr, nullptr, wc.hInstance,
                              nullptr);
  if (!hwnd) {
    std::printf("RESULT: FAIL - CreateWindowEx\n");
    return 2;
  }
  SetLayeredWindowAttributes(hwnd, 0, 235, LWA_ALPHA);

  IDCompositionDevice* device = nullptr;
  HRESULT hr = DCompositionCreateDevice(nullptr, __uuidof(IDCompositionDevice),
                                        reinterpret_cast<void**>(&device));
  std::printf("DCompositionCreateDevice: %s\n", Hr(hr));
  if (FAILED(hr)) return 2;
  IDCompositionTarget* target = nullptr;
  hr = device->CreateTargetForHwnd(hwnd, TRUE, &target);
  std::printf("CreateTargetForHwnd: %s\n", Hr(hr));

  const Case cases[] = {
      {DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED,
       "BGRA / premultiplied"},
      {DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_STRAIGHT, "BGRA / straight"},
      {DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_IGNORE, "BGRA / ignore"},
      {DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_UNSPECIFIED,
       "BGRA / unspecified"},
  };
  int working = 0;
  for (const auto& c : cases) {
    IDCompositionSurface* surface = nullptr;
    hr = device->CreateSurface(400, 300, c.format, c.alpha, &surface);
    std::printf("  %-24s CreateSurface=%s", c.name, Hr(hr));
    if (SUCCEEDED(hr) && surface) {
      ++working;
      POINT offset = {};
      ID2D1DeviceContext* dc = nullptr;
      const HRESULT drawHr = surface->BeginDraw(
          nullptr, __uuidof(ID2D1DeviceContext),
          reinterpret_cast<void**>(&dc), &offset);
      std::printf(" BeginDraw=%s dc=%s", Hr(drawHr), dc ? "ok" : "null");
      if (dc) {
        dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        dc->Release();
        std::printf(" EndDraw=%s", Hr(surface->EndDraw()));
      }
      surface->Release();
    }
    std::printf("\n");
  }

  if (target) target->Release();
  device->Release();
  DestroyWindow(hwnd);
  std::printf("RESULT: %s - %d/4 surface combinations usable\n",
              working > 0 ? "PASS" : "FAIL", working);
  return working > 0 ? 0 : 3;
}
