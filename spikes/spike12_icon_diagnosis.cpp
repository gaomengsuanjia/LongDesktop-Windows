// Diagnostic: compare icon extraction paths for real desktop shortcuts.
// Outputs 32bpp BGRA bitmaps so the "blurry / wrong icon" report can be
// settled from pixels instead of guesses.
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

struct Bgra {
  std::vector<unsigned char> bits;
  int w = 0;
  int h = 0;
};

static bool FromBitmap(HBITMAP hb, Bgra* out) {
  BITMAP bm = {};
  if (!hb || !GetObjectW(hb, sizeof(bm), &bm) || bm.bmWidth <= 0 ||
      bm.bmHeight <= 0) {
    return false;
  }
  const int w = bm.bmWidth;
  const int h = bm.bmHeight;
  HDC screen = GetDC(nullptr);
  HDC mem = CreateCompatibleDC(screen);
  BITMAPINFO info = {};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = w;
  info.bmiHeader.biHeight = -h;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  out->bits.assign(static_cast<std::size_t>(w) * h * 4, 0);
  const bool ok = GetDIBits(mem, hb, 0, h, out->bits.data(), &info,
                            DIB_RGB_COLORS) != 0;
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);
  if (!ok) return false;
  out->w = w;
  out->h = h;
  return true;
}

static bool FromIcon(HICON icon, Bgra* out) {
  ICONINFO ii = {};
  if (!icon || !GetIconInfo(icon, &ii)) return false;
  Bgra color, mask;
  const bool hasColor = FromBitmap(ii.hbmColor, &color);
  const bool hasMask = FromBitmap(ii.hbmMask, &mask);
  if (ii.hbmColor) DeleteObject(ii.hbmColor);
  if (ii.hbmMask) DeleteObject(ii.hbmMask);
  if (!hasColor) return false;
  // Some shell icons carry no usable alpha channel in hbmColor; rebuild it
  // from the 1bpp AND mask so the comparison stays fair.
  std::size_t zeroAlpha = 0;
  for (std::size_t i = 3; i < color.bits.size(); i += 4) {
    if (color.bits[i] == 0) ++zeroAlpha;
  }
  if (zeroAlpha == color.bits.size() / 4 && hasMask && mask.w == color.w) {
    for (int y = 0; y < color.h; ++y) {
      const int my = color.h - 1 - y;  // mask is bottom-up in GetDIBits(top-down)
      for (int x = 0; x < color.w; ++x) {
        const std::size_t mo =
            (static_cast<std::size_t>(my) * mask.w + x) * 4;
        const bool opaque = mask.bits[mo] == 0 && mask.bits[mo + 1] == 0 &&
                            mask.bits[mo + 2] == 0;
        color.bits[(static_cast<std::size_t>(y) * color.w + x) * 4 + 3] =
            opaque ? 255 : 0;
      }
    }
  }
  *out = std::move(color);
  return true;
}

static void Dump(const std::wstring& path, const Bgra& b) {
  if (b.w <= 0 || b.h <= 0) return;
  BITMAPFILEHEADER fh = {};
  fh.bfType = 0x4D42;
  fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
  fh.bfSize = static_cast<DWORD>(fh.bfOffBits + b.bits.size());
  BITMAPINFOHEADER ih = {};
  ih.biSize = sizeof(ih);
  ih.biWidth = b.w;
  ih.biHeight = -b.h;
  ih.biPlanes = 1;
  ih.biBitCount = 32;
  ih.biCompression = BI_RGB;
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return;
  std::fwrite(&fh, sizeof(fh), 1, f);
  std::fwrite(&ih, sizeof(ih), 1, f);
  std::fwrite(b.bits.data(), 1, b.bits.size(), f);
  std::fclose(f);
}

static void Stats(const char* tag, const Bgra& b) {
  if (b.w <= 0) {
    std::printf("  %-26s FAILED\n", tag);
    return;
  }
  std::size_t zero = 0, full = 0, partial = 0, impossible = 0;
  unsigned long long sum = 0;
  for (std::size_t i = 0; i < b.bits.size(); i += 4) {
    const int a = b.bits[i + 3];
    const int mx = std::max(b.bits[i], std::max(b.bits[i + 1], b.bits[i + 2]));
    if (a == 0) ++zero;
    else if (a == 255) ++full;
    else ++partial;
    if (mx > a + 8) ++impossible;  // straight alpha, not premultiplied
    sum += a;
  }
  const std::size_t n = b.bits.size() / 4;
  std::printf("  %-26s %3dx%-3d alpha0=%5zu a255=%5zu partial=%5zu "
              "straight=%5zu avgA=%.1f\n",
              tag, b.w, b.h, zero, full, partial, impossible,
              n ? static_cast<double>(sum) / n : 0.0);
}

static bool MethodFactory(const std::wstring& path, int size, Bgra* out) {
  IShellItemImageFactory* factory = nullptr;
  if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr,
                                         IID_PPV_ARGS(&factory)))) {
    return false;
  }
  SIZE wanted = {size, size};
  HBITMAP bitmap = nullptr;
  const HRESULT hr = factory->GetImage(
      wanted, SIIGBF_RESIZETOFIT | SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK,
      &bitmap);
  factory->Release();
  if (FAILED(hr) || !bitmap) return false;
  const bool ok = FromBitmap(bitmap, out);
  DeleteObject(bitmap);
  return ok;
}

static bool MethodDefExtract(const std::wstring& path, int index, int size,
                             Bgra* out) {
  wchar_t expanded[MAX_PATH] = {};
  ExpandEnvironmentStringsW(path.c_str(), expanded, MAX_PATH);
  HICON large = nullptr;
  const HRESULT hr = SHDefExtractIconW(expanded, index, 0, &large, nullptr,
                                       size);
  if (FAILED(hr) || !large) return false;
  const bool ok = FromIcon(large, out);
  DestroyIcon(large);
  return ok;
}

struct LinkInfo {
  std::wstring target;
  std::wstring iconPath;
  int iconIndex = 0;
};

static bool ReadLink(const std::wstring& path, LinkInfo* out) {
  IShellLinkW* link = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&link)))) {
    return false;
  }
  IPersistFile* file = nullptr;
  bool ok = SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)));
  if (ok) ok = SUCCEEDED(file->Load(path.c_str(), STGM_READ));
  if (ok) {
    wchar_t buf[MAX_PATH] = {};
    if (SUCCEEDED(link->GetPath(buf, MAX_PATH, nullptr, SLGP_RAWPATH))) {
      out->target = buf;
    }
    wchar_t icon[MAX_PATH] = {};
    if (SUCCEEDED(link->GetIconLocation(icon, MAX_PATH, &out->iconIndex))) {
      out->iconPath = icon;
    }
  }
  if (file) file->Release();
  link->Release();
  return ok;
}

int wmain(int argc, wchar_t** argv) {
  if (argc < 2) {
    std::puts("usage: spike12_icon_diagnosis <shortcut-path> [...]");
    return 2;
  }
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  const int size = 120;
  for (int i = 1; i < argc; ++i) {
    const std::wstring path = argv[i];
    LinkInfo info;
    const bool read = ReadLink(path, &info);
    std::wprintf(L"\n=== %s ===\n", path.c_str());
    std::wprintf(L"  target    : %s\n", info.target.c_str());
    std::wprintf(L"  iconLoc   : %s , %d\n", info.iconPath.c_str(),
                 info.iconIndex);
    (void)read;
    Bgra b;
    const std::wstring stem = std::to_wstring(i);
    if (MethodFactory(path, size, &b)) {
      Stats("A factory(.lnk) [current]", b);
      Dump(L"spike12_A_" + stem + L".bmp", b);
    } else {
      Stats("A factory(.lnk) [current]", b);
    }
    if (!info.iconPath.empty() &&
        MethodDefExtract(info.iconPath, info.iconIndex, size, &b)) {
      Stats("B DefExtract(iconLocation)", b);
      Dump(L"spike12_B_" + stem + L".bmp", b);
    } else {
      Stats("B DefExtract(iconLocation)", b);
    }
    if (!info.target.empty() && MethodDefExtract(info.target, 0, size, &b)) {
      Stats("C DefExtract(target)", b);
      Dump(L"spike12_C_" + stem + L".bmp", b);
    } else {
      Stats("C DefExtract(target)", b);
    }
    if (!info.target.empty() && MethodFactory(info.target, size, &b)) {
      Stats("D factory(target)", b);
      Dump(L"spike12_D_" + stem + L".bmp", b);
    } else {
      Stats("D factory(target)", b);
    }
  }
  CoUninitialize();
  return 0;
}
