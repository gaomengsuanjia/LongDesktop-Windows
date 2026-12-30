// Live verification of the clip-icon refresh problem, WITHOUT touching the
// user's window layout: PrintWindow() renders explorer's desktop ListView
// offscreen so we can see whether the shell picked up a new iconLocation.
//
// Sequence: capture -> switch our own clip .lnk to a magenta marker .ico ->
// run the legacy three-stage notify -> capture -> restore original -> capture.
// Use only on a disposable LongDesktop test clip.
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>

#include <cstdio>
#include <string>
#include <vector>

#include "ld/shell/desktop_fs.h"
#include "ld/shell/icon_writer.h"
#include "ld/shell/paths.h"
#include "ld/shell/shell_link.h"

namespace {

HWND FindDesktopListView() {
  HWND progman = FindWindowW(L"Progman", nullptr);
  HWND view = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
  if (!view) {
    HWND worker = nullptr;
    while ((worker = FindWindowExW(nullptr, worker, L"WorkerW", nullptr))) {
      view = FindWindowExW(worker, nullptr, L"SHELLDLL_DefView", nullptr);
      if (view) break;
    }
  }
  return view ? FindWindowExW(view, nullptr, L"SysListView32", nullptr)
              : nullptr;
}

bool Capture(HWND list, const std::wstring& file) {
  RECT rc = {};
  if (!list || !GetWindowRect(list, &rc)) return false;
  const int w = rc.right - rc.left;
  const int h = rc.bottom - rc.top;
  if (w <= 0 || h <= 0) return false;
  HDC screen = GetDC(nullptr);
  HDC mem = CreateCompatibleDC(screen);
  HBITMAP bm = CreateCompatibleBitmap(screen, w, h);
  HGDIOBJ old = SelectObject(mem, bm);
  const BOOL ok = PrintWindow(list, mem, 2);  // PW_RENDERFULLCONTENT
  SelectObject(mem, old);
  BITMAPINFO info = {};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = w;
  info.bmiHeader.biHeight = -h;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  std::vector<unsigned char> bits(static_cast<std::size_t>(w) * h * 4, 0);
  const bool read = GetDIBits(mem, bm, 0, h, bits.data(), &info,
                              DIB_RGB_COLORS) != 0;
  DeleteDC(mem);
  DeleteObject(bm);
  ReleaseDC(nullptr, screen);
  if (!ok || !read) return false;

  BITMAPFILEHEADER fh = {};
  fh.bfType = 0x4D42;
  fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
  fh.bfSize = static_cast<DWORD>(fh.bfOffBits + bits.size());
  BITMAPINFOHEADER ih = info.bmiHeader;
  FILE* f = nullptr;
  if (_wfopen_s(&f, file.c_str(), L"wb") != 0 || !f) return false;
  std::fwrite(&fh, sizeof(fh), 1, f);
  std::fwrite(&ih, sizeof(ih), 1, f);
  std::fwrite(bits.data(), 1, bits.size(), f);
  std::fclose(f);
  std::printf("capture %ls -> %dx%d ok=%d\n", file.c_str(), w, h,
              ok ? 1 : 0);
  return true;
}

// Count strongly magenta pixels: the marker is the only magenta thing on the
// desktop, so this is an objective "did explorer redraw the new icon" test.
std::size_t MagentaPixels(const std::wstring& file) {
  FILE* f = nullptr;
  if (_wfopen_s(&f, file.c_str(), L"rb") != 0 || !f) return 0;
  BITMAPFILEHEADER fh = {};
  BITMAPINFOHEADER ih = {};
  std::fread(&fh, sizeof(fh), 1, f);
  std::fread(&ih, sizeof(ih), 1, f);
  std::fseek(f, fh.bfOffBits, SEEK_SET);
  std::vector<unsigned char> bits(static_cast<std::size_t>(ih.biWidth) *
                                  std::abs(ih.biHeight) * 4);
  std::fread(bits.data(), 1, bits.size(), f);
  std::fclose(f);
  std::size_t n = 0;
  for (std::size_t i = 0; i + 3 < bits.size(); i += 4) {
    const int b = bits[i], g = bits[i + 1], r = bits[i + 2];
    if (r > 150 && b > 120 && g < 90) ++n;
  }
  return n;
}

// Repaint the generated plate solid magenta (premultiplied BGRA) so explorer's
// redraw is objectively detectable in a pixel diff.
bool PaintMarkerMagenta(const std::wstring& path) {
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"r+b") != 0 || !f) return false;
  std::fseek(f, 22 + sizeof(BITMAPINFOHEADER), SEEK_SET);
  const std::size_t n = 256u * 256u * 4;
  std::vector<unsigned char> bits(n);
  const std::size_t got = std::fread(bits.data(), 1, n, f);
  if (got != n) {
    std::fclose(f);
    return false;
  }
  for (std::size_t i = 0; i < n; i += 4) {
    if (bits[i + 3] == 0) continue;
    bits[i] = 195;      // B (248 * 200/255)
    bits[i + 1] = 0;    // G
    bits[i + 2] = 248;  // R
    bits[i + 3] = 248;
  }
  std::fseek(f, 22 + sizeof(BITMAPINFOHEADER), SEEK_SET);
  const std::size_t wrote = std::fwrite(bits.data(), 1, n, f);
  std::fclose(f);
  return wrote == n;
}

void RunOldSequence(const std::wstring& clip) {
  // The pre-fix behaviour: one immediate notify + two weak, non-FLUSHed
  // UPDATEITEM follow-ups and no delayed image-list flush.
  SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, clip.c_str(), nullptr);
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
  Sleep(200);
  SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, clip.c_str(), nullptr);
  Sleep(450);
  SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, clip.c_str(), nullptr);
  Sleep(400);
}

void RunNotifySequence(const std::wstring& clip, const std::wstring& icon,
                       bool useOld) {
  if (useOld) {
    RunOldSequence(clip);
    return;
  }
  ld::shell::NotifyShellChange(clip);
  const UINT delays[] = {180, 420, 700};
  for (int stage = 0; stage < 3; ++stage) {
    Sleep(delays[stage]);
    ld::shell::NotifyIconUpdate(clip, icon, stage > 0);
  }
  Sleep(400);
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  const bool capture = argc == 2 && std::wstring(argv[1]) == L"--capture-only";
  const bool useOld = argc == 4 && std::wstring(argv[3]) == L"--old";
  if (!capture && !((argc == 3 || useOld) && std::wstring(argv[1]) == L"--test-clip")) {
    std::puts("usage: spike15_icon_refresh_probe --capture-only | --test-clip <desktop-name.lnk> [--old]");
    return 2;
  }
  const std::wstring tag = useOld ? L"_old" : L"_new";
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  struct Uninit { ~Uninit() { CoUninitialize(); } } uninit;
  HWND list = FindDesktopListView();
  std::printf("desktop listview=%p\n", reinterpret_cast<void*>(list));
  if (!list) return 1;
  if (capture) return Capture(list, L"spike15_live.bmp") ? 0 : 1;

  const std::wstring name = argv[2];
  const auto desktop = ld::shell::DesktopDir();
  const auto clip = ld::shell::Join(desktop, name);
  ld::shell::LinkInfo original;
  std::string id;
  if (desktop.empty() || name != ld::shell::Leaf(name) ||
      name.find(L':') != std::wstring::npos || !name.ends_with(L".lnk") ||
      ld::shell::IsReparsePoint(clip) || !ld::shell::ReadLink(clip, &original) ||
      _wcsicmp(ld::shell::Leaf(original.target).c_str(), L"LongDesktop.exe") ||
      !ld::shell::ParseClipFolderId(original, &id) || !id.starts_with("f_") ||
      original.iconIndex != 0 || !ld::shell::PathExists(original.iconPath)) {
    std::puts("Expected a LongDesktop test clip on the current user's desktop.");
    return 2;
  }
  const auto marker = ld::shell::Join(ld::shell::ExeDir(),
      L"spike15_marker_" + std::to_wstring(GetCurrentProcessId()) + L".ico");
  if (ld::shell::PathExists(marker) || !ld::shell::WritePreviewIcon(marker, {})) {
    std::puts("marker ico failed");
    return 1;
  }
  if (!PaintMarkerMagenta(marker)) {
    std::puts("marker repaint failed");
    return 1;
  }
  Capture(list, L"spike15_before" + tag + L".bmp");

  if (!ld::shell::SetLinkIconLocation(clip, marker)) {
    std::puts("set marker iconLocation failed");
    return 1;
  }
  RunNotifySequence(clip, marker, useOld);
  Capture(list, L"spike15_after_marker" + tag + L".bmp");

  // Always restore, even if a capture failed.
  const bool restored = ld::shell::SetLinkIconLocation(clip, original.iconPath);
  RunNotifySequence(clip, original.iconPath, false);
  if (restored) DeleteFileW(marker.c_str());
  Capture(list, L"spike15_restored" + tag + L".bmp");
  std::printf("restored=%d\n", restored ? 1 : 0);

  ld::shell::LinkInfo info;
  if (ld::shell::ReadLink(clip, &info)) {
    std::wprintf(L"final iconLocation=%s\n", info.iconPath.c_str());
  }
  std::printf("mode=%ls magenta before=%zu after=%zu restored=%zu\n",
              tag.c_str(),
              MagentaPixels(L"spike15_before" + tag + L".bmp"),
              MagentaPixels(L"spike15_after_marker" + tag + L".bmp"),
              MagentaPixels(L"spike15_restored" + tag + L".bmp"));
  return restored ? 0 : 2;
}
