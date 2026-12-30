// Offscreen render of the real panel into a BMP so the visual design and icon
// sharpness can be inspected without opening a window on the user's desktop.
#include <d2d1_1.h>
#include <d3d11.h>
#include <objbase.h>
#include <windows.h>

#include <cstdio>
#include <algorithm>
#include <cwchar>
#include <string>
#include <vector>

#include "ld/core/layout.h"
#include "ld/shell/desktop_fs.h"
#include "ld/shell/paths.h"
#include "ld/shell/icon_writer.h"
#include "ld/ui/renderer.h"

template <typename T>
void SafeRelease(T*& p) {
  if (p) { p->Release(); p = nullptr; }
}

static void WriteBmp(const std::wstring& path,
                     const std::vector<unsigned char>& bgra, int w, int h) {
  BITMAPFILEHEADER fh = {};
  fh.bfType = 0x4D42;
  fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
  fh.bfSize = static_cast<DWORD>(fh.bfOffBits + bgra.size());
  BITMAPINFOHEADER ih = {};
  ih.biSize = sizeof(ih);
  ih.biWidth = w;
  ih.biHeight = -h;
  ih.biPlanes = 1;
  ih.biBitCount = 32;
  ih.biCompression = BI_RGB;
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return;
  std::fwrite(&fh, sizeof(fh), 1, f);
  std::fwrite(&ih, sizeof(ih), 1, f);
  std::fwrite(bgra.data(), 1, bgra.size(), f);
  std::fclose(f);
}

int wmain(int argc, wchar_t** argv) {
  (void)argv;
  const bool dark = argc > 1 && std::wcscmp(argv[1], L"dark") == 0;
  const bool editing = argc > 1 && std::wcscmp(argv[1], L"edit") == 0;
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  const int cx = 1920;
  const int cy = 1040;
  const ld::core::Rect area{0, 0, cx, cy};
  const ld::core::Rect rect = ld::core::ComputePanelRect(area);
  const int w = rect.width;
  const int h = rect.height;
  std::printf("work=%dx%d panel=%dx%d at (%d,%d)\n", cx, cy, w, h, rect.x,
              rect.y);

  ID3D11Device* d3d = nullptr;
  HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                 D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                 D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
  if (FAILED(hr)) {
    D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                      D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                      D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
  }
  IDXGIDevice* dxgi = nullptr;
  if (d3d) d3d->QueryInterface(IID_PPV_ARGS(&dxgi));
  ID2D1Device* device = nullptr;
  if (dxgi) {
    D2D1_CREATION_PROPERTIES cp = {};
    D2D1CreateDevice(dxgi, cp, &device);
  }
  ID2D1DeviceContext* dc = nullptr;
  if (device) {
    device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc);
  }
  if (!dc) {
    std::puts("no D2D device context");
    return 1;
  }
  D2D1_BITMAP_PROPERTIES1 bp = {};
  bp.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
  bp.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
  bp.dpiX = 96.0f;
  bp.dpiY = 96.0f;
  bp.bitmapOptions = D2D1_BITMAP_OPTIONS_TARGET;
  ID2D1Bitmap1* target = nullptr;
  hr = dc->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0, bp, &target);
  if (FAILED(hr)) {
    std::printf("CreateBitmap failed hr=0x%08lX\n",
                static_cast<unsigned long>(static_cast<unsigned>(hr)));
    return 1;
  }
  // CPU_READ cannot be combined with TARGET: render to the target, then copy
  // into a readback bitmap.
  bp.bitmapOptions =
      D2D1_BITMAP_OPTIONS_CANNOT_DRAW | D2D1_BITMAP_OPTIONS_CPU_READ;
  ID2D1Bitmap1* readback = nullptr;
  hr = dc->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0, bp, &readback);
  if (FAILED(hr)) {
    std::printf("readback CreateBitmap failed hr=0x%08lX\n",
                static_cast<unsigned long>(static_cast<unsigned>(hr)));
    return 1;
  }
  dc->SetTarget(target);
  dc->SetDpi(96.0f, 96.0f);

  std::vector<ld::ui::PanelItem> items;
  if (argc > 2) {
    const std::wstring dir = argv[2];
    auto files = ld::shell::ListFiles(dir);
    std::sort(files.begin(), files.end());
    for (const auto& leaf : files) {
      const auto path = ld::shell::Normalize(leaf);
      if (path.ends_with(".lnk") || path.ends_with(".url"))
        items.push_back({ld::shell::WithoutExtension(leaf), ld::shell::Join(dir, leaf)});
    }
  } else {
    for (int i = 1; i <= 8; ++i)
      items.push_back({L"App " + std::to_wstring(i), L"", true});
  }
  if (argc > 4 && !items.empty()) {
    const int count = std::clamp(_wtoi(argv[4]), 1, 30);
    const auto sample = items;
    items.clear();
    for (int i = 0; i < count; ++i) items.push_back(sample[i % sample.size()]);
  }

  ld::ui::Renderer renderer;
  const float s = 1.25f;
  renderer.Initialize(s);
  const int iconPixels = ld::ui::PanelIconSize(ld::core::LayoutApps(
      w, h, s, static_cast<int>(items.size())), s);
  renderer.PrepareIcons(items, iconPixels);
  ld::ui::RenderTheme theme;
  theme.light = !dark;
  theme.uiScale = s;
  theme.roundedSelfDrawn = true;
  theme.plateAlpha = 1.0f;
  std::printf("scale=%.2f iconPixels=%d backdrop=%d cached=%zu\n", s,
              iconPixels, theme.blurredBackdrop ? 1 : 0,
              renderer.CachedIconCount());
  dc->BeginDraw();
  const bool ok =
      renderer.DrawPanel(dc, D2D1::SizeF(static_cast<float>(w),
                                         static_cast<float>(h)),
                         items, 0, 2, theme, argc > 3 ? argv[3] : L"应用夹", editing);
  const HRESULT endHr = dc->EndDraw();
  dc->Flush();
  std::printf("draw=%d endhr=0x%08lX\n", ok ? 1 : 0,
              static_cast<unsigned long>(static_cast<unsigned>(endHr)));
  const HRESULT copyHr = readback->CopyFromBitmap(nullptr, target, nullptr);
  std::printf("copy hr=0x%08lX\n",
              static_cast<unsigned long>(static_cast<unsigned>(copyHr)));

  D2D1_MAPPED_RECT mapped = {};
  if (SUCCEEDED(readback->Map(D2D1_MAP_OPTIONS_READ, &mapped))) {
    std::printf("pitch=%u first=%02X%02X%02X%02X center=%02X%02X%02X%02X\n",
                mapped.pitch, mapped.bits[0], mapped.bits[1], mapped.bits[2],
                mapped.bits[3],
                mapped.bits[static_cast<std::size_t>(h / 2) * mapped.pitch +
                            (w / 2) * 4],
                mapped.bits[static_cast<std::size_t>(h / 2) * mapped.pitch +
                            (w / 2) * 4 + 1],
                mapped.bits[static_cast<std::size_t>(h / 2) * mapped.pitch +
                            (w / 2) * 4 + 2],
                mapped.bits[static_cast<std::size_t>(h / 2) * mapped.pitch +
                            (w / 2) * 4 + 3]);
    std::vector<unsigned char> out(static_cast<std::size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
      const unsigned char* src = mapped.bits + static_cast<std::size_t>(y) *
                                                   mapped.pitch;
      unsigned char* dst = out.data() + static_cast<std::size_t>(y) * w * 4;
      for (int x = 0; x < w; ++x) {
        const int a = src[x * 4 + 3];
        for (int c = 0; c < 3; ++c) {
          dst[x * 4 + c] = a > 0
              ? static_cast<unsigned char>(static_cast<unsigned>(src[x * 4 + c]) *
                                          255u / a)
              : 255;
        }
        dst[x * 4 + 3] = 255;
      }
    }
    WriteBmp(dark ? L"spike13_panel_dark.bmp"
                  : editing ? L"spike13_panel_edit.bmp"
                            : L"spike13_panel.bmp",
             out, w, h);
    readback->Unmap();
    std::puts(dark ? "wrote spike13_panel_dark.bmp"
                   : editing ? "wrote spike13_panel_edit.bmp"
                             : "wrote spike13_panel.bmp");
  } else {
    std::puts("Map failed");
  }

  // Also dump the desktop clip .ico, composited over a wallpaper-like backdrop.
  std::vector<std::wstring> preview;
  for (const auto& item : items) preview.push_back(item.path);
  if (ld::shell::WritePreviewIcon(L"spike13_preview.ico", preview)) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, L"spike13_preview.ico", L"rb") == 0 && f) {
      std::vector<unsigned char> raw;
      unsigned char buf[4096];
      std::size_t got = 0;
      while ((got = std::fread(buf, 1, sizeof(buf), f)) > 0) {
        raw.insert(raw.end(), buf, buf + got);
      }
      std::fclose(f);
      const std::size_t header = 22 + sizeof(BITMAPINFOHEADER);
      if (raw.size() >= header + 256u * 256u * 4) {
        std::vector<unsigned char> ico(256u * 256u * 4);
        for (int y = 0; y < 256; ++y) {
          // stored bottom-up, convert to top-down
          const std::size_t src =
              header + static_cast<std::size_t>(255 - y) * 256 * 4;
          for (int x = 0; x < 256; ++x) {
            const std::size_t d = (static_cast<std::size_t>(y) * 256 + x) * 4;
            const unsigned char a = raw[src + x * 4 + 3];
            for (int c = 0; c < 3; ++c) {
              const int fg = raw[src + x * 4 + c];
              const int bg = c == 0 ? 85 : (c == 1 ? 96 : 112);
              ico[d + c] = static_cast<unsigned char>((fg * a + bg * (255 - a)) / 255);
            }
            ico[d + 3] = 255;
          }
        }
        WriteBmp(L"spike13_ico.bmp", ico, 256, 256);
        std::puts("wrote spike13_ico.bmp");
      }
    }
  }

  renderer.Shutdown();
  SafeRelease(readback);
  SafeRelease(target);
  SafeRelease(dc);
  SafeRelease(device);
  SafeRelease(dxgi);
  SafeRelease(d3d);
  CoUninitialize();
  return 0;
}
