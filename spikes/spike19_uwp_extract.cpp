#include <windows.h>
#include <objbase.h>
#include <shlobj.h>

#include <cstdio>
#include <string>
#include <vector>

#include "ld/shell/icon_writer.h"

int wmain(int argc, wchar_t** argv) {
  if (argc < 3 || argc > 4 || (argc == 4 && std::wstring(argv[3]) != L"--dpi")) {
    std::puts("usage: spike19_uwp_extract <shortcut-path> <icon-path> [--dpi]");
    return 2;
  }
  if (argc == 4) SetProcessDpiAwarenessContext(
      DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const std::wstring ico = argv[2];
  HICON icon = nullptr;
  const HRESULT hr = SHDefExtractIconW(ico.c_str(), 0, 0, &icon, nullptr, 64);
  std::printf("SHDefExtractIcon hr=0x%08lX icon=%p\n",
              static_cast<unsigned long>(static_cast<unsigned>(hr)),
              reinterpret_cast<void*>(icon));
  if (icon) DestroyIcon(icon);

  std::vector<unsigned char> bits;
  int w = 0, h = 0;
  const bool ok = ld::shell::ExtractIconBitmap(argv[1], 64, &bits, &w, &h);
  std::printf("ExtractIconBitmap ok=%d %dx%d\n", ok ? 1 : 0, w, h);
  if (ok) {
    FILE* f = nullptr;
    if (fopen_s(&f, "spike19_result.bmp", "wb") == 0 && f) {
      BITMAPFILEHEADER fh = {};
      fh.bfType = 0x4D42;
      fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
      fh.bfSize = static_cast<DWORD>(fh.bfOffBits + bits.size());
      BITMAPINFOHEADER ih = {};
      ih.biSize = sizeof(ih);
      ih.biWidth = w;
      ih.biHeight = -h;
      ih.biPlanes = 1;
      ih.biBitCount = 32;
      ih.biCompression = BI_RGB;
      std::fwrite(&fh, sizeof(fh), 1, f);
      std::fwrite(&ih, sizeof(ih), 1, f);
      std::fwrite(bits.data(), 1, bits.size(), f);
      std::fclose(f);
    }
  }
  CoUninitialize();
  return ok ? 0 : 1;
}
