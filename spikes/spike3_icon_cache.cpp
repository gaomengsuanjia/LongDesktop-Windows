// Spike 3: can a versioned icon filename + iconLocation rewrite bypass the
// shell icon cache? All files are created in build/spike-sandbox; the real
// Desktop is untouched. No files are deleted by this spike.

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objidl.h>

#include <cstdio>
#include <vector>

#include "spike_common.h"

namespace {

struct Rgb { unsigned char b, g, r, a; };

bool WriteIco(const std::wstring& path, Rgb color) {
  const int kSize = 32;
  const DWORD xorBytes = kSize * kSize * 4;
  const DWORD andBytes = kSize * kSize / 8;
  std::vector<unsigned char> image;
  image.reserve(40 + xorBytes + andBytes);
  std::vector<unsigned char> file;

  const auto pushWord = [&file](WORD v) {
    file.push_back(v & 0xff);
    file.push_back((v >> 8) & 0xff);
  };
  const auto pushDword = [&file](DWORD v) {
    for (int i = 0; i < 4; ++i) file.push_back((v >> (8 * i)) & 0xff);
  };

  BITMAPINFOHEADER bih = {};
  bih.biSize = sizeof(bih);
  bih.biWidth = kSize;
  bih.biHeight = kSize * 2;
  bih.biPlanes = 1;
  bih.biBitCount = 32;
  bih.biCompression = BI_RGB;
  bih.biSizeImage = xorBytes + andBytes;
  const unsigned char* header = reinterpret_cast<const unsigned char*>(&bih);
  image.insert(image.end(), header, header + sizeof(bih));
  for (DWORD i = 0; i < kSize * kSize; ++i) {
    image.push_back(color.b);
    image.push_back(color.g);
    image.push_back(color.r);
    image.push_back(color.a);
  }
  image.insert(image.end(), andBytes, 0);

  pushWord(0);
  pushWord(1);
  pushWord(1);
  file.push_back(kSize);
  file.push_back(kSize);
  file.push_back(0);
  file.push_back(0);
  pushWord(1);
  pushWord(32);
  pushDword(static_cast<DWORD>(image.size()));
  pushDword(22);
  file.insert(file.end(), image.begin(), image.end());

  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  const BOOL ok = WriteFile(h, file.data(), static_cast<DWORD>(file.size()),
                            &written, nullptr);
  FlushFileBuffers(h);
  CloseHandle(h);
  return ok && written == file.size();
}

bool SetLinkIcon(IShellLinkW* link, IPersistFile* persist,
                 const std::wstring& lnk, const std::wstring& icon) {
  if (FAILED(link->SetIconLocation(icon.c_str(), 0))) return false;
  return SUCCEEDED(persist->Save(lnk.c_str(), TRUE));
}

Rgb SampleIconCenter(HICON icon) {
  Rgb px = {};
  if (!icon) return px;
  ICONINFO info = {};
  if (!GetIconInfo(icon, &info)) return px;
  BITMAP bm = {};
  if (info.hbmColor && GetObject(info.hbmColor, sizeof(bm), &bm) &&
      bm.bmWidth > 0 && bm.bmHeight > 0) {
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = bm.bmWidth;
    bi.bmiHeader.biHeight = -bm.bmHeight;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    std::vector<unsigned char> bits(
        static_cast<std::size_t>(bm.bmWidth) * bm.bmHeight * 4);
    if (GetDIBits(mem, info.hbmColor, 0, bm.bmHeight, bits.data(), &bi,
                  DIB_RGB_COLORS)) {
      const std::size_t off =
          (static_cast<std::size_t>(bm.bmHeight) / 2 * bm.bmWidth +
           bm.bmWidth / 2) * 4;
      px.b = bits[off];
      px.g = bits[off + 1];
      px.r = bits[off + 2];
      px.a = bits[off + 3];
    }
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
  }
  if (info.hbmMask) DeleteObject(info.hbmMask);
  if (info.hbmColor) DeleteObject(info.hbmColor);
  return px;
}

Rgb ExtractLinkIcon(const std::wstring& lnk) {
  SHFILEINFOW sfi = {};
  if (!SHGetFileInfoW(lnk.c_str(), 0, &sfi, sizeof(sfi),
                      SHGFI_ICON | SHGFI_LARGEICON)) {
    return {};
  }
  const Rgb px = SampleIconCenter(sfi.hIcon);
  DestroyIcon(sfi.hIcon);
  return px;
}

}  // namespace

int main() {
  spike::PrintHeader("spike3 versioned icon vs shell cache",
                     "verify new icon filename + iconLocation rewrite + SHChangeNotify");

  const std::wstring sandbox = spike::SandboxDir() + L"\\icon";
  if (!spike::EnsureDir(spike::SandboxDir()) || !spike::EnsureDir(sandbox)) {
    std::printf("RESULT: FAIL - sandbox dir\n");
    return 2;
  }
  const std::wstring iconV1 = sandbox + L"\\clip_v1.ico";
  const std::wstring iconV2 = sandbox + L"\\clip_v7.ico";
  const std::wstring lnk = sandbox + L"\\tools.lnk";
  const Rgb red{0, 0, 220, 255};
  const Rgb blue{220, 0, 0, 255};
  if (!WriteIco(iconV1, red) || !WriteIco(iconV2, blue)) {
    std::printf("RESULT: FAIL - cannot write test icons\n");
    return 2;
  }
  std::printf("wrote 32x32 32bpp icons: v1(red) / v7(blue)\n");

  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
    std::printf("RESULT: FAIL - COM init\n");
    return 2;
  }
  IShellLinkW* link = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&link));
  if (FAILED(hr)) {
    std::printf("RESULT: FAIL - CoCreateInstance(ShellLink) hr=0x%08lx\n", hr);
    CoUninitialize();
    return 2;
  }
  link->SetPath(L"C:\\Windows\\notepad.exe");
  IPersistFile* persist = nullptr;
  hr = link->QueryInterface(IID_PPV_ARGS(&persist));
  if (FAILED(hr)) {
    std::printf("RESULT: FAIL - IPersistFile hr=0x%08lx\n", hr);
    link->Release();
    CoUninitialize();
    return 2;
  }

  const bool saved1 = SetLinkIcon(link, persist, lnk, iconV1);
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
  const Rgb first = ExtractLinkIcon(lnk);
  std::printf("after v1: center BGRA=(%u,%u,%u,%u) [expect red ~0,0,220]\n",
              first.b, first.g, first.r, first.a);

  const bool saved2 = SetLinkIcon(link, persist, lnk, iconV2);
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
  const Rgb second = ExtractLinkIcon(lnk);
  std::printf("after v7: center BGRA=(%u,%u,%u,%u) [expect blue ~220,0,0]\n",
              second.b, second.g, second.r, second.a);

  const bool firstRed = first.r > 140 && first.b < 90;
  const bool secondBlue = second.b > 140 && second.r < 90;
  const bool changed = !(first.b == second.b && first.g == second.g &&
                         first.r == second.r);
  std::printf("saved1=%d saved2=%d iconChanged=%d\n", saved1, saved2, changed);
  std::printf("RESULT: %s - %s\n", (saved1 && saved2 && firstRed && secondBlue)
                                      ? "PASS" : "INCONCLUSIVE",
              (saved1 && saved2 && firstRed && secondBlue)
                  ? "versioned filename defeats icon cache immediately"
                  : "shell did not return the expected icon colors; investigate "
                    "SHChangeNotify / caching in ADR");

  persist->Release();
  link->Release();
  CoUninitialize();
  return (saved1 && saved2 && firstRed && secondBlue) ? 0 : 3;
}
