// A link with no target path or iconLocation may be a PIDL-based (UWP)
// shortcut. Find an API that still yields the real icon in a PMv2 process.
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <cstdio>
#include <string>
#include <vector>

static void SaveBmp(const char* name, HBITMAP hb) {
  BITMAP bm = {};
  if (!hb || !GetObjectW(hb, sizeof(bm), &bm)) return;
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
  const bool ok = GetDIBits(dc, hb, 0, h, bits.data(), &bi,
                            DIB_RGB_COLORS) != 0;
  DeleteDC(dc);
  if (!ok) return;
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
    std::printf("  wrote %s %dx%d\n", name, w, h);
  }
}

int wmain(int argc, wchar_t** argv) {
  if (argc != 2) {
    std::puts("usage: spike18_uwp_icon <shortcut-path>");
    return 2;
  }
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const std::wstring path = argv[1];

  IShellLinkW* link = nullptr;
  IPersistFile* pf = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&link))) ||
      FAILED(link->QueryInterface(IID_PPV_ARGS(&pf))) ||
      FAILED(pf->Load(path.c_str(), STGM_READ))) {
    if (pf) pf->Release();
    if (link) link->Release();
    CoUninitialize();
    return 1;
  }
  PIDLIST_ABSOLUTE pidl = nullptr;
  const HRESULT hrPidl = link->GetIDList(&pidl);
  std::printf("GetIDList hr=0x%08lX pidl=%p\n",
              static_cast<unsigned long>(static_cast<unsigned>(hrPidl)),
              reinterpret_cast<void*>(pidl));

  if (pidl) {
    IShellItem* item = nullptr;
    if (SUCCEEDED(SHCreateItemFromIDList(pidl, IID_PPV_ARGS(&item)))) {
      IShellItemImageFactory* f = nullptr;
      if (SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(&f)))) {
        SIZE sz = {64, 64};
        HBITMAP hb = nullptr;
        const HRESULT hr = f->GetImage(
            sz, SIIGBF_RESIZETOFIT | SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK,
            &hb);
        std::printf("pidl GetImage hr=0x%08lX\n",
                    static_cast<unsigned long>(static_cast<unsigned>(hr)));
        SaveBmp("spike18_pidl.bmp", hb);
        if (hb) DeleteObject(hb);
        f->Release();
      }
      IExtractIconW* extract = nullptr;
      if (SUCCEEDED(item->QueryInterface(IID_PPV_ARGS(&extract)))) {
        wchar_t loc[MAX_PATH] = {};
        int index = 0;
        UINT flags = 0;
        const HRESULT hr = extract->GetIconLocation(0, loc, MAX_PATH, &index,
                                                    &flags);
        std::wprintf(L"IExtractIcon loc=%s index=%d hr=0x%08lX\n", loc, index,
                     static_cast<unsigned long>(static_cast<unsigned>(hr)));
        extract->Release();
      }
      item->Release();
    }
    CoTaskMemFree(pidl);
  }

  // Desktop folder's IExtractIcon for the .lnk's own PIDL.
  IShellFolder* desktop = nullptr;
  SHGetDesktopFolder(&desktop);
  ULONG eaten = 0;
  DWORD attrs = 0;
  PIDLIST_RELATIVE rel = nullptr;
  if (desktop && SUCCEEDED(desktop->ParseDisplayName(
                     nullptr, nullptr,
                     const_cast<LPWSTR>(path.c_str()), &eaten, &rel, &attrs))) {
    LPCITEMIDLIST child = rel;
    IExtractIconW* extract = nullptr;
    if (SUCCEEDED(desktop->GetUIObjectOf(
            nullptr, 1, &child,
            IID_IExtractIconW, nullptr,
            reinterpret_cast<void**>(&extract)))) {
      wchar_t loc[MAX_PATH] = {};
      int index = 0;
      UINT flags = 0;
      const HRESULT hr = extract->GetIconLocation(GIL_FORSHELL, loc, MAX_PATH,
                                                  &index, &flags);
      std::wprintf(L"desktop IExtractIcon loc=%s index=%d flags=%u hr=0x%08lX\n",
                   loc, index, flags,
                   static_cast<unsigned long>(static_cast<unsigned>(hr)));
      HICON big = nullptr, smallIcon = nullptr;
      const HRESULT ehr = extract->Extract(loc, index, &big, &smallIcon,
                                           MAKELONG(64, 16));
      std::printf("Extract hr=0x%08lX big=%p\n",
                  static_cast<unsigned long>(static_cast<unsigned>(ehr)),
                  reinterpret_cast<void*>(big));
      if (big) {
        ICONINFO ii = {};
        if (GetIconInfo(big, &ii)) {
          SaveBmp("spike18_extract.bmp", ii.hbmColor);
          if (ii.hbmColor) DeleteObject(ii.hbmColor);
          if (ii.hbmMask) DeleteObject(ii.hbmMask);
        }
        DestroyIcon(big);
      }
      if (smallIcon) DestroyIcon(smallIcon);
      extract->Release();
    }
    CoTaskMemFree(rel);
  }
  if (desktop) desktop->Release();
  pf->Release();
  link->Release();
  CoUninitialize();
  return 0;
}
