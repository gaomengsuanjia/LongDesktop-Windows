// Which shell API still returns the REAL icon for a shortcut with an empty
// target when the process is per-monitor DPI aware v2?
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shellapi.h>

#include <cstdio>
#include <string>
#include <vector>

static void SaveBmp(const char* name, HICON icon) {
  ICONINFO ii = {};
  if (!icon || !GetIconInfo(icon, &ii)) return;
  BITMAP bm = {};
  GetObjectW(ii.hbmColor, sizeof(bm), &bm);
  const int w = bm.bmWidth, h = bm.bmHeight;
  HDC dc = CreateCompatibleDC(nullptr);
  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  std::vector<unsigned char> bits(static_cast<std::size_t>(w) * h * 4);
  GetDIBits(dc, ii.hbmColor, 0, h, bits.data(), &bi, DIB_RGB_COLORS);
  DeleteDC(dc);
  BITMAPFILEHEADER fh = {};
  fh.bfType = 0x4D42;
  fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
  fh.bfSize = static_cast<DWORD>(fh.bfOffBits + bits.size());
  FILE* f = nullptr;
  if (fopen_s(&f, name, "wb") == 0 && f) {
    std::fwrite(&fh, sizeof(fh), 1, f);
    std::fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f);
    std::fwrite(bits.data(), 1, bits.size(), f);
    std::fclose(f);
  }
  if (ii.hbmColor) DeleteObject(ii.hbmColor);
  if (ii.hbmMask) DeleteObject(ii.hbmMask);
}

static void Dump(const char* tag, HICON icon) {
  if (!icon) {
    std::printf("  %-24s FAILED\n", tag);
    return;
  }
  ICONINFO ii = {};
  if (GetIconInfo(icon, &ii)) {
    BITMAP bm = {};
    GetObjectW(ii.hbmColor, sizeof(bm), &bm);
    std::printf("  %-24s %ldx%ld\n", tag, bm.bmWidth, bm.bmHeight);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
  }
  DestroyIcon(icon);
}

int wmain(int argc, wchar_t** argv) {
  if (argc < 2 || argc > 3 || (argc == 3 && std::wstring(argv[2]) != L"--dpi")) {
    std::puts("usage: spike17_shell_icon_paths <shortcut-path> [--dpi]");
    return 2;
  }
  const bool dpi = argc == 3;
  if (dpi) SetProcessDpiAwarenessContext(
      DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const std::wstring path = argv[1];
  std::printf("dpi-aware=%d\n", dpi ? 1 : 0);

  SHFILEINFOW loc = {};
  if (SHGetFileInfoW(path.c_str(), 0, &loc, sizeof(loc),
                     SHGFI_ICONLOCATION)) {
    std::wprintf(L"  SHGFI_ICONLOCATION  = %s (index=%d)\n",
                 loc.szDisplayName, loc.iIcon);
    HICON icon = nullptr;
    SHDefExtractIconW(loc.szDisplayName, loc.iIcon, 0, &icon, nullptr, 64);
    Dump("SHDefExtractIcon(loc)", icon);
  } else {
    std::puts("  SHGFI_ICONLOCATION failed");
  }

  SHFILEINFOW sfi = {};
  if (SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi),
                     SHGFI_ICON | SHGFI_LARGEICON)) {
    SaveBmp(dpi ? "spike17_shgfi_pm.bmp" : "spike17_shgfi_un.bmp", sfi.hIcon);
    Dump("SHGFI_ICON(large)", sfi.hIcon);
  }
  CoUninitialize();
  return 0;
}
