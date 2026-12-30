// Spike 7: CreateSurface requires a device created with a D2D rendering device.
// Verify the documented D3D11 -> IDXGIDevice -> ID2D1Device ->
// DCompositionCreateDevice2 chain, then CreateSurface + BeginDraw(ID2D1DeviceContext).

#include <windows.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>

#include <cstdio>

#include "spike_common.h"

namespace {

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_DESTROY) PostQuitMessage(0);
  return DefWindowProcW(hwnd, msg, wp, lp);
}

const char* Hr(unsigned hr) {
  static char buf[32];
  std::snprintf(buf, sizeof(buf), "0x%08X", hr);
  return buf;
}

template <typename T>
void SafeRelease(T*& p) {
  if (p) { p->Release(); p = nullptr; }
}

}  // namespace

int main() {
  spike::PrintHeader("spike7 DComp device2 + D2D device surface",
                     "verify the documented D3D/D2D device chain for GPU animation");

  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"LongDesktopSpike7";
  RegisterClassExW(&wc);
  HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED,
                              wc.lpszClassName, L"LongDesktop spike7", WS_POPUP,
                              10, 10, 400, 300, nullptr, nullptr, wc.hInstance,
                              nullptr);
  if (!hwnd) return 2;
  SetLayeredWindowAttributes(hwnd, 0, 235, LWA_ALPHA);

  ID3D11Device* d3d = nullptr;
  HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                 D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                 D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
  std::printf("D3D11CreateDevice(hardware): %s\n", Hr(hr));
  if (FAILED(hr)) {
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                           D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                           D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
    std::printf("D3D11CreateDevice(WARP fallback): %s\n", Hr(hr));
  }
  if (FAILED(hr)) return 2;

  IDXGIDevice* dxgi = nullptr;
  hr = d3d->QueryInterface(IID_PPV_ARGS(&dxgi));
  std::printf("QueryInterface(IDXGIDevice): %s\n", Hr(hr));

  ID2D1Device* d2dDevice = nullptr;
  if (dxgi) {
    D2D1_CREATION_PROPERTIES props = {};
    props.options = D2D1_DEVICE_CONTEXT_OPTIONS_NONE;
    hr = D2D1CreateDevice(dxgi, props, &d2dDevice);
    std::printf("D2D1CreateDevice: %s\n", Hr(hr));
  }

  IDCompositionDevice* device = nullptr;
  if (d2dDevice) {
    hr = DCompositionCreateDevice2(d2dDevice, __uuidof(IDCompositionDevice),
                                   reinterpret_cast<void**>(&device));
    std::printf("DCompositionCreateDevice2(IDCompositionDevice): %s\n", Hr(hr));
  }
  if (!device) {
    std::printf("RESULT: FAIL - no DComp device bound to a D2D device\n");
    SafeRelease(d2dDevice); SafeRelease(dxgi); SafeRelease(d3d);
    DestroyWindow(hwnd);
    return 2;
  }

  IDCompositionTarget* target = nullptr;
  hr = device->CreateTargetForHwnd(hwnd, TRUE, &target);
  std::printf("CreateTargetForHwnd: %s\n", Hr(hr));
  IDCompositionVisual* visual = nullptr;
  device->CreateVisual(&visual);
  IDCompositionSurface* surface = nullptr;
  hr = device->CreateSurface(400, 300, DXGI_FORMAT_B8G8R8A8_UNORM,
                             DXGI_ALPHA_MODE_PREMULTIPLIED, &surface);
  std::printf("CreateSurface(BGRA/premultiplied): %s\n", Hr(hr));

  bool drawOk = false;
  if (SUCCEEDED(hr) && surface) {
    POINT offset = {};
    ID2D1DeviceContext* dc = nullptr;
    hr = surface->BeginDraw(nullptr, __uuidof(ID2D1DeviceContext),
                            reinterpret_cast<void**>(&dc), &offset);
    std::printf("BeginDraw(ID2D1DeviceContext): %s dc=%s\n", Hr(hr),
                dc ? "ok" : "null");
    if (dc) {
      dc->Clear(D2D1::ColorF(0.2f, 0.4f, 0.8f, 0.9f));
      dc->Release();
      hr = surface->EndDraw();
      std::printf("EndDraw: %s\n", Hr(hr));
      drawOk = SUCCEEDED(hr);
    }
    if (visual) visual->SetContent(surface);
    if (target) target->SetRoot(visual);
    std::printf("Commit: %s\n", Hr(device->Commit()));
  }

  SafeRelease(surface);
  SafeRelease(visual);
  SafeRelease(target);
  SafeRelease(device);
  SafeRelease(d2dDevice);
  SafeRelease(dxgi);
  SafeRelease(d3d);
  DestroyWindow(hwnd);
  std::printf("RESULT: %s - surface %s, D2D BeginDraw %s\n",
              drawOk ? "PASS" : "FAIL",
              (FAILED(hr) ? "unavailable" : "usable"),
              drawOk ? "works" : "failed");
  return drawOk ? 0 : 3;
}
