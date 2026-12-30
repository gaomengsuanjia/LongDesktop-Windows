// Exercise OLE routing on an isolated test window under the current cursor.
// No real button events, pointer movement, desktop files or app invocations.
#include <windows.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <cstdio>
#include <chrono>
#include <string>
#include "ld/ui/merge_overlay.h"

namespace {
using Microsoft::WRL::ComPtr;
constexpr auto kSource = L"C:\\LongDesktop-test-only\\source.lnk";
constexpr auto kTarget = L"C:\\LongDesktop-test-only\\target.lnk";

ComPtr<IDataObject> Data(bool multiple) {
  ComPtr<IDataObject> obj;
  if (FAILED(SHCreateDataObject(nullptr, 0, nullptr, nullptr, IID_PPV_ARGS(&obj)))) return {};
  std::wstring paths = kSource;
  paths.push_back(0);
  if (multiple) { paths += kTarget; paths.push_back(0); }
  const auto bytes = (paths.size()+1)*sizeof(wchar_t);
  FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
  STGMEDIUM medium{};
  medium.tymed = TYMED_HGLOBAL;
  medium.hGlobal = GlobalAlloc(GHND, sizeof(DROPFILES)+bytes);
  auto files = static_cast<DROPFILES*>(GlobalLock(medium.hGlobal));
  if (!files) return {};
  files->pFiles = sizeof(DROPFILES);
  files->fWide = TRUE;
  memcpy(files+1, paths.c_str(), bytes);
  GlobalUnlock(medium.hGlobal);
  if (FAILED(obj->SetData(&fmt, &medium, TRUE))) { ReleaseStgMedium(&medium); return {}; }
  return obj;
}

struct Source final : IDropSource {
  HWND window = nullptr;
  ULONGLONG start = 0;
  bool cancel = false;
  DWORD seen = 0;
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    *out = nullptr;
    if (iid != IID_IUnknown && iid != IID_IDropSource) return E_NOINTERFACE;
    *out = static_cast<IDropSource*>(this);
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
  ULONG STDMETHODCALLTYPE Release() override { return 1; }
  HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD) override {
    POINT p{};
    GetCursorPos(&p);
    if (escape || WindowFromPoint(p) != window) return DRAGDROP_S_CANCEL;
    if (GetTickCount64()-start < 90) return S_OK;
    return cancel ? DRAGDROP_S_CANCEL : DRAGDROP_S_DROP;
  }
  HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD effect) override {
    seen |= effect;
    return S_OK;
  }
};

bool Test(ld::ui::MergeOverlay& layer, HWND bg, POINT p, int mode) {
  const RECT a{p.x-40, p.y-40, p.x+40, p.y+40};
  const RECT b{p.x+60, p.y-40, p.x+140, p.y+40};
  const bool multiple = mode == 2;
  auto data = Data(multiple);
  if (!data) { std::puts("No Shell data object"); return false; }
  int commits = 0;
  if (!layer.Begin(bg, {0, {}, mode == 4 ? kTarget : kSource}, {{1,a,kTarget},{2,b,kTarget}}, true,
      [&](const auto& src, const auto& dst, POINT pt) {
        if (src.path != kSource || dst.item != 1 || !PtInRect(&a, pt)) return false;
        ++commits;
        return true;
      })) { std::puts("overlay unavailable"); return false; }
  const bool routed = WindowFromPoint(p) == layer.Window();
  const bool hole = WindowFromPoint({p.x+50,p.y}) == bg;
  if (!routed || !hole) {
    char name[128]{};
    RECT r{};
    GetClassNameA(WindowFromPoint(p), name, sizeof(name));
    GetWindowRect(layer.Window(), &r);
    std::printf("p=%ld,%ld layer=%ld,%ld,%ld,%ld hit=%s bg=%p hitAtGap=%p\n",
        p.x,p.y,r.left,r.top,r.right,r.bottom,name,bg,WindowFromPoint({p.x+50,p.y}));
  }
  Source source;
  source.window = layer.Window();
  source.start = GetTickCount64();
  source.cancel = mode == 1;
  DWORD result = 0;
  const DWORD mask = mode == 3 ? DROPEFFECT_MOVE : mode == 5 ? DROPEFFECT_COPY :
      DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK;
  const auto hr = DoDragDrop(data.Get(), &source, mask, &result);
  const bool preview = layer.PreviewVisible();
  const DWORD expected = mode == 5 ? DROPEFFECT_COPY : DROPEFFECT_LINK;
  const bool ok = routed && hole && (mode == 0 || mode == 5 ?
      hr == DRAGDROP_S_DROP && result == expected && commits == 1 && preview :
      commits == 0 && result == DROPEFFECT_NONE);
  layer.Cancel();
  std::printf("mode=%d routed=%d hole=%d hr=%lx seen=%lu effect=%lu commits=%d preview=%d %s\n",
      mode, routed, hole, hr, source.seen, result, commits, preview, ok ? "PASS" : "FAIL");
  return ok && WindowFromPoint(p) == bg;
}

// Probe the actual shell z-order without moving the cursor, sending input
// or initiating a desktop drag. No fixture is written to the desktop.
bool CheckDesktop() {
  ld::shell::DesktopProbe probe;
  if (!probe.Open()) return false;
  const auto start = std::chrono::steady_clock::now();
  const auto sites = probe.ShortcutSites();
  const double ms = std::chrono::duration<double,std::milli>(
      std::chrono::steady_clock::now()-start).count();
  if (sites.empty()) return false;
  std::vector<POINT> visible, covered;
  for (const auto& site : sites) {
    const auto r = site.rect;
    POINT pt{(r.left+r.right)/2, (r.top+r.bottom)/2};
    (WindowFromPoint(pt) == probe.Window() ? visible : covered).push_back(pt);
  }
  ld::ui::MergeOverlay layer;
  if (!layer.Begin(probe.Window(), {0, {}, kSource}, sites, false,
                   [](const auto&, const auto&, POINT) { return false; })) return false;
  int hits = 0, leaks = 0;
  for (auto pt : visible) hits += WindowFromPoint(pt) == layer.Window();
  for (auto pt : covered) leaks += WindowFromPoint(pt) == layer.Window();
  layer.Cancel();
  std::printf("desktop sites=%zu scan=%.1fms visible=%zu routed=%d covered=%zu leaks=%d\n",
      sites.size(),ms,visible.size(),hits,covered.size(),leaks);
  return hits == static_cast<int>(visible.size()) && !leaks;
}
}

int main(int argc, char** argv) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  if (FAILED(OleInitialize(nullptr))) return 1;
  POINT p{};
  GetCursorPos(&p);
  WNDCLASSW wc{};
  wc.lpfnWndProc = DefWindowProcW;
  wc.lpszClassName = L"LongDesktopTestDesktop";
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
  if (!RegisterClassW(&wc)) return 1;
  HWND bg = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName,
      L"", WS_POPUP, p.x-50, p.y-50, 200, 100, nullptr, nullptr,
      GetModuleHandleW(nullptr), nullptr);
  if (!bg) return 2;
  SetWindowPos(bg, HWND_TOP, 0,0,0,0, SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
  UpdateWindow(bg);
  bool ok = true;
  ld::ui::MergeOverlay layer;
  for (int i=0; i<6; ++i) ok &= Test(layer,bg,p,i);
  layer.Shutdown();
  DestroyWindow(bg);
  if (argc > 1 && std::string(argv[1]) == "--check-desktop") ok &= CheckDesktop();
  OleUninitialize();
  return ok ? 0 : 3;
}
