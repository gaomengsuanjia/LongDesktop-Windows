// Interactive diagnostic. Only sample the bounds of our solid test window.
// Pass an optional directory to time read-only icon loading. Never launch apps.
#include <algorithm>
#include <cstdio>
#include <chrono>
#include <dwmapi.h>
#include "ld/ui/panel.h"
#include "ld/shell/desktop_fs.h"
#include "ld/shell/paths.h"

namespace {
constexpr int x = 64, y = 64, w = 960, h = 560;

void Pump() {
  MSG msg;
  while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  DwmFlush();
}

// Sample all four extreme corners together. The stationary background must
// stay visible there even as the panel shrinks, or after the first GDI edit.
bool Corners(const ld::core::Rect& r, const char* stage) {
  HDC screen = GetDC(nullptr);
  HDC dc = CreateCompatibleDC(screen);
  HBITMAP bmp = CreateCompatibleBitmap(screen, r.width, r.height);
  auto old = SelectObject(dc, bmp);
  bool clean = BitBlt(dc, 0, 0, r.width, r.height, screen, r.x, r.y,
                      SRCCOPY | CAPTUREBLT) != FALSE;
  for (int i : {2, r.width-3}) {
    for (int j : {2, r.height-3}) {
      const COLORREF color = GetPixel(dc, i, j);
      if (color != RGB(255,255,255)) {
        if (clean) std::printf("%s: corner (%d,%d)=%06lx\n", stage, i, j, color);
        clean = false;
      }
    }
  }
  SelectObject(dc, old);
  DeleteObject(bmp);
  DeleteDC(dc);
  ReleaseDC(nullptr, screen);
  return clean;
}

bool CheckClose(ld::ui::Panel& panel) {
  int sampled = 0, dirty = 0;
  const auto closing = GetTickCount64();
  while (GetTickCount64()-closing < 400 && panel.IsOpen()) {
    Pump();
    ++sampled;
    if (!Corners(panel.Rect(), "closing")) ++dirty;
  }
  std::printf("close samples=%d dirty=%d\n", sampled, dirty);
  return sampled >= 2 && !dirty && !panel.IsOpen();
}

int Test(const wchar_t* folder, bool warm) {
  HWND bg = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
      L"STATIC", L"", WS_POPUP | SS_WHITERECT, x, y, w, h, nullptr, nullptr,
      GetModuleHandleW(nullptr), nullptr);
  if (!bg) return 1;
  ShowWindow(bg, SW_SHOWNOACTIVATE);
  UpdateWindow(bg);
  Pump();
  ld::ui::Panel panel;
  ld::core::Capabilities caps;
  caps.animation = ld::core::AnimationKind::GpuComposited;
  caps.shape = ld::core::ShapeKind::D2dSelfDrawn;
  caps.backdrop = ld::core::BackdropKind::LayeredSolidAlpha;
  ld::ui::PanelCallbacks callbacks;
  int launch = -1;
  callbacks.onLaunch = [&](int i) { launch = i; };
  int renames = 0;
  std::wstring saved;
  callbacks.onRename = [&](const std::wstring& input) -> std::wstring {
    if (input == L"重复") return L"名称重复";
    ++renames;
    saved = input;
    return {};
  };
  const ld::core::Rect work{x,y,w,h}, icon{x+30,y+30,64,80};
  std::vector<ld::ui::PanelItem> items;
  if (folder) {
    for (const auto& leaf : ld::shell::ListFiles(folder)) {
      auto ext = ld::shell::Normalize(leaf);
      if (ext.ends_with(".lnk") || ext.ends_with(".url"))
        items.push_back({L"Preview", ld::shell::Join(folder, leaf)});
    }
  }
  if (items.size() < 7) items.resize(7, {L"Preview", L"", false});
  using Clock = std::chrono::steady_clock;
  auto clicked = Clock::now();
  auto elapsed = [&] {
    return std::chrono::duration<double, std::milli>(Clock::now()-clicked).count();
  };
  if (warm) {
    const auto area = ld::core::ComputePanelRect(work);
    const float s = GetDpiForWindow(bg) / 96.0f;
    const int pixels = ld::ui::PanelIconSize(ld::core::LayoutApps(
        area.width, area.height, s, static_cast<int>(items.size())), s);
    std::vector<ld::ui::Renderer::IconRequest> requests;
    for (const auto& item : items)
      if (!item.path.empty()) requests.push_back({item.path, pixels});
    panel.PrefetchIcons(std::move(requests));
    panel.WarmGraphics();
    std::printf("startup graphics=%.1fms\n", elapsed());
    while (elapsed() < 500) Pump();
    if (panel.IsOpen() || IsWindow(panel.Window())) return 5;
    clicked = Clock::now();
  }
  const auto backdrop = warm ? ld::core::ComputePanelRect(work) : ld::core::Rect{};
  panel.PrepareGraphics(backdrop);
  std::printf("press preparation=%.1fms\n", elapsed());
  clicked = Clock::now();
  if (!panel.Open(work, caps, items, L"LongDesktop", callbacks, icon)) {
    std::printf("Open: %s\n", panel.LastError().c_str());
    DestroyWindow(bg);
    return 2;
  }
  const auto start = GetTickCount64();
  std::printf("items=%zu first setup=%.1fms\n", items.size(), elapsed());
  const bool sourceInside = panel.ContainsPoint({x+62,y+62});
  HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
  BITMAPINFO info{};
  info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
  void* pixels = nullptr;
  HBITMAP image = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
  auto old = SelectObject(dc, image);
  const auto r = panel.Rect();
  bool expanding = false;
  int lastWidth = 0;
  bool ready = false;
  while (GetTickCount64() - start < 440 && pixels) {
    Pump();
    if (!ready && IsWindowVisible(panel.Window())) {
      ready = true;
      std::printf("interactive=%.1fms\n", elapsed());
    }
    if (!BitBlt(dc, 0, 0, w, h, screen, x, y, SRCCOPY | CAPTUREBLT)) break;
    GdiFlush();
    auto* rgb = static_cast<DWORD*>(pixels);
    int left = w, right = -1, top = h, bottom = -1;
    for (int j = 0; j < h; j += 4) {
      for (int i = 0; i < w; i += 4) {
        if ((rgb[j*w+i] & 0xf8f8f8) == (rgb[0] & 0xf8f8f8)) continue;
        left = std::min(left, i);
        right = std::max(right, i);
        top = std::min(top, j);
        bottom = std::max(bottom, j);
      }
    }
    const int width = std::max(0, right-left+4);
    if (width > 70 && width < r.width-24 && left < r.x-x-12 &&
        lastWidth > 0 && width > lastWidth+8) expanding = true;
    if (width != lastWidth) std::printf("%llums pos=(%d,%d) width=%d height=%d\n",
        GetTickCount64()-start, left, top, width, bottom-top+4);
    lastWidth = width;
  }
  SelectObject(dc, old);
  DeleteObject(image);
  DeleteDC(dc);
  ReleaseDC(nullptr, screen);
  const HWND hwnd = panel.Window();
  bool ok = expanding && IsWindowVisible(hwnd) && abs(lastWidth-r.width) <= 8 &&
            sourceInside && !panel.ContainsPoint({x+62,y+62});
  const LPARAM title = MAKELPARAM(r.width/2, 25);
  ok &= Corners(r, "open");
  SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, title);
  SendMessageW(hwnd, WM_LBUTTONUP, 0, title);
  for (int i = 0; i < 3; ++i) Pump();
  ok &= Corners(r, "editing");
  auto editor = FindWindowExW(hwnd, nullptr, L"Edit", nullptr);
  if (editor) SendMessageW(editor, WM_KEYDOWN, VK_ESCAPE, 0);
  Pump();
  ok &= Corners(r, "cancelled");
  const auto layout = ld::core::LayoutApps(r.width, r.height,
      GetDpiForWindow(hwnd)/96.0f, static_cast<int>(items.size()));
  const auto c = layout.Card(5);
  const LPARAM pt = MAKELPARAM(c.x+c.width/2, c.y+c.height/2);
  SendMessageW(hwnd, WM_MOUSEMOVE, 0, pt);
  ok &= panel.HoverIndex() == 5;
  SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, pt);
  SendMessageW(hwnd, WM_LBUTTONUP, 0, pt);
  ok &= CheckClose(panel);
  ok &= launch == 5 && !panel.IsOpen();
  clicked = Clock::now();
  panel.PrepareGraphics(backdrop);
  std::printf("repeat press=%.1fms\n", elapsed());
  clicked = Clock::now();
  ok &= panel.Open(work, caps, items, L"LongDesktop", callbacks, icon);
  std::printf("repeat setup=%.1fms\n", elapsed());
  HWND zoom = FindWindowExW(nullptr, nullptr, L"LongDesktopZoom_v1", nullptr);
  DWORD pid = 0;
  if (zoom && GetWindowThreadProcessId(zoom, &pid) && pid == GetCurrentProcessId())
    SendMessageW(zoom, WM_KEYDOWN, VK_ESCAPE, 0);
  Pump();
  ok &= !panel.IsOpen();
  if (warm) {
    panel.ReleaseIdleGraphics();
    clicked = Clock::now();
    panel.PrepareGraphics(backdrop);
    std::printf("after idle press=%.1fms\n", elapsed());
    clicked = Clock::now();
    ok &= panel.Open(work, caps, items, L"LongDesktop", callbacks, icon);
    std::printf("after idle setup=%.1fms\n", elapsed());
    panel.ForceClose();
    panel.PrepareGraphics(backdrop);
    panel.DiscardPreparation();
    ok &= !panel.IsOpen();
  }
  caps.animation = ld::core::AnimationKind::Instant;
  ok &= panel.Open(work, caps, items, L"LongDesktop", callbacks, icon);
  ok &= IsWindowVisible(panel.Window()) != FALSE;
  const HWND parent = panel.Window();
  SendMessageW(parent, WM_LBUTTONDOWN, MK_LBUTTON, title);
  SendMessageW(parent, WM_LBUTTONUP, 0, title);
  HWND edit = FindWindowExW(parent, nullptr, L"Edit", nullptr);
  if (!edit) {
    std::puts("FAIL: missing native title control");
    panel.ForceClose();
    DestroyWindow(bg);
    return 4;
  }
  for (int i = 0; i < 3; ++i) Pump();
  const auto selection = SendMessageW(edit, EM_GETSEL, 0, 0);
  const bool selected = LOWORD(selection) == 0 && HIWORD(selection) == 11;
  ok &= selected && IsWindowVisible(edit) && GetFocus() == edit;
  RECT box{};
  GetWindowRect(edit, &box);
  const bool hit = WindowFromPoint({(box.left+box.right)/2, (box.top+box.bottom)/2}) == edit;
  std::printf("edit mouse hit=%d\n", hit);
  ok &= hit;
  HDC display = GetDC(nullptr);
  COLORREF pixel = GetPixel(display, box.left+6, (box.top+box.bottom)/2);
  auto scan = CreateCompatibleDC(display);
  auto strip = CreateCompatibleBitmap(display, box.right-box.left, 1);
  auto prev = SelectObject(scan, strip);
  BitBlt(scan, 0, 0, box.right-box.left, 1, display, box.left,
         (box.top+box.bottom)/2, SRCCOPY | CAPTUREBLT);
  int highlighted = 0;
  for (int i = 0; i < box.right-box.left; ++i) {
    const auto color = GetPixel(scan, i, 0);
    if (color == GetSysColor(COLOR_HIGHLIGHT)) ++highlighted;
  }
  SelectObject(scan, prev);
  DeleteObject(strip);
  DeleteDC(scan);
  ReleaseDC(nullptr, display);
  std::printf("title selected=%d focus=%d bg=%lx highlight=%dpx\n", selected, GetFocus()==edit, pixel, highlighted);
  ok &= highlighted > 5;
  ok &= pixel == RGB(255,255,255) || pixel == RGB(40,44,56);
  SendMessageW(edit, WM_CHAR, L'游', 0);
  SendMessageW(edit, WM_CHAR, L'戏', 0);
  SendMessageW(edit, EM_SETSEL, 1, 1);
  SendMessageW(edit, WM_CHAR, L'玩', 0);
  SendMessageW(edit, WM_IME_STARTCOMPOSITION, 0, 0);
  panel.OnOutsidePress(bg);
  SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
  SendMessageW(edit, WM_IME_ENDCOMPOSITION, 0, 0);
  ok &= !renames && IsWindowVisible(edit);
  SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
  ok &= saved == L"游玩戏" && renames == 1 && !IsWindowVisible(edit);
  SendMessageW(parent, WM_KEYDOWN, VK_F2, 0);
  for (auto name : {L"", L"无效/", L"重复"}) {
    SetWindowTextW(edit, name);
    SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
    ok &= IsWindowVisible(edit) && renames == 1;
  }
  SendMessageW(edit, WM_KEYDOWN, VK_ESCAPE, 0);
  ok &= panel.IsOpen() && !IsWindowVisible(edit) && renames == 1;
  SendMessageW(parent, WM_KEYDOWN, VK_F2, 0);
  SetWindowTextW(edit, L"我的游戏");
  const LPARAM blank = MAKELPARAM(r.width/2, r.height-6);
  SendMessageW(parent, WM_LBUTTONDOWN, MK_LBUTTON, blank);
  SendMessageW(parent, WM_LBUTTONUP, 0, blank);
  ok &= !IsWindowVisible(edit) && saved == L"我的游戏" && renames == 2;
  Pump();
  ok &= Corners(r, "saved");
  std::printf("rename commits=%d\n", renames);
  SendMessageW(panel.Window(), WM_KEYDOWN, VK_ESCAPE, 0);
  ok &= !panel.IsOpen();
  // Close directly with the editor active (no preceding Esc or save).
  caps.animation = ld::core::AnimationKind::GpuComposited;
  ok &= panel.Open(work, caps, items, L"LongDesktop", callbacks);
  const auto trayStart = GetTickCount64();
  while (GetTickCount64()-trayStart < 210) Pump();
  SendMessageW(panel.Window(), WM_KEYDOWN, VK_F2, 0);
  Pump();
  Pump();
  ok &= Corners(r, "F2");
  panel.OnOutsidePress(bg);
  ok &= CheckClose(panel) && renames == 2;
  DestroyWindow(bg);
  std::printf("expanding=%d launch=%d result=%s\n", expanding, launch, ok?"PASS":"FAIL");
  return ok ? 0 : 3;
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  if (FAILED(OleInitialize(nullptr))) return 1;
  const int result = Test(argc > 1 ? argv[1] : nullptr,
      argc > 2 && std::wstring(argv[2]) == L"--warm");
  OleUninitialize();
  return result;
}
