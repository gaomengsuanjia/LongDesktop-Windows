// spike25_panel_click - diagnostic only.
//
// Posts a synthetic left click to an already-open LongDesktop panel window to
// verify the onLaunch callback chain without moving the real cursor. Read-only
// with respect to the Desktop: the only effect is the app the user selected
// being started, exactly as a real click would do.
//
//   spike25_panel_click [clientX clientY]
#include <windows.h>

#include <cstdio>
#include <cstdlib>

int wmain(int argc, wchar_t** argv) {
  SetConsoleOutputCP(CP_UTF8);
  std::printf("=== spike25 panel click (diagnostic) ===\n");
  HWND hwnd = FindWindowExW(nullptr, nullptr, L"LongDesktopPanel_v1", nullptr);
  if (!hwnd) {
    std::printf("RESULT: FAIL - no panel window\n");
    return 2;
  }
  RECT wr = {};
  RECT cr = {};
  GetWindowRect(hwnd, &wr);
  GetClientRect(hwnd, &cr);
  std::printf("panel hwnd=%p rect=(%d,%d)-(%d,%d) client=%dx%d\n",
              static_cast<void*>(hwnd), wr.left, wr.top, wr.right, wr.bottom,
              cr.right, cr.bottom);
  const int x = argc > 1 ? _wtoi(argv[1]) : cr.right / 10;
  const int y = argc > 2 ? _wtoi(argv[2]) : 150;
  std::printf("click client (%d,%d)\n", x, y);
  const LPARAM lp = MAKELPARAM(static_cast<WORD>(x), static_cast<WORD>(y));
  PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lp);
  PostMessageW(hwnd, WM_LBUTTONUP, 0, lp);
  std::printf("RESULT: OK (posted)\n");
  return 0;
}
