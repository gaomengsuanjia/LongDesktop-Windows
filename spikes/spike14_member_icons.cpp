// Diagnostic: why some panel member icons fall back to a placeholder.
// Prints link resolution facts and extraction results at several sizes.
#include <objbase.h>
#include <shlobj.h>
#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "ld/shell/desktop_fs.h"
#include "ld/shell/icon_writer.h"
#include "ld/shell/paths.h"
#include "ld/shell/shell_link.h"

static void DumpBmp(const std::string& name,
                    const std::vector<unsigned char>& bits, int w, int h) {
  if (w <= 0 || h <= 0) return;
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
  FILE* f = nullptr;
  if (fopen_s(&f, name.c_str(), "wb") != 0 || !f) return;
  std::fwrite(&fh, sizeof(fh), 1, f);
  std::fwrite(&ih, sizeof(ih), 1, f);
  std::fwrite(bits.data(), 1, bits.size(), f);
  std::fclose(f);
}

int wmain(int argc, wchar_t** argv) {
  if (argc < 2) {
    std::puts("usage: spike14_member_icons [--dpi] <shortcut-path> [...]");
    return 2;
  }
  const bool dpi = std::wstring(argv[1]) == L"--dpi";
  if (dpi && argc < 3) return 2;
  if (dpi) SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  for (int i = dpi ? 2 : 1; i < argc; ++i) {
    const std::wstring path = argv[i];
    ld::shell::LinkInfo info;
    const bool read = ld::shell::ReadLink(path, &info);
    std::printf("[%d] read=%d\n", i, read ? 1 : 0);
    if (read) {
      std::wprintf(L"  target   = %s (exists=%d)\n", info.target.c_str(),
                   ld::shell::PathExists(info.target) ? 1 : 0);
      std::wprintf(L"  iconPath = %s (index=%d)\n", info.iconPath.c_str(),
                   info.iconIndex);
    }
    const int sizes[] = {48, 60, 61, 64, 72, 96};
    for (int size : sizes) {
      std::vector<unsigned char> bits;
      int w = 0, h = 0;
      const bool ok =
          ld::shell::ExtractIconBitmap(path, size, &bits, &w, &h);
      std::size_t opaque = 0;
      for (std::size_t k = 3; k < bits.size(); k += 4) {
        if (bits[k] > 8) ++opaque;
      }
      std::printf("  size=%3d ok=%d dims=%dx%d opaque=%zu/%zu\n", size,
                  ok ? 1 : 0, w, h, opaque, bits.size() / 4);
      if (ok && (size == 60 || size == 61 || size == 64 || size == 96)) {
        DumpBmp(std::string("spike14_") + std::to_string(i) + "_" +
                    std::to_string(size) + ".bmp", bits, w, h);
      }
    }
  }
  CoUninitialize();
  return 0;
}
