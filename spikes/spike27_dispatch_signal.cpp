// spike27_dispatch_signal - diagnostic only.
//
// Sends a synthetic tray callback to the resident LongDesktop dispatch window
// to exercise the context-menu and exit paths without depending on where
// Windows decided to place the tray icon.
//
//   spike27_dispatch_signal [menu|open|exit]
//     menu -> WM_APP+40 / WM_RBUTTONUP (opens context menu)
//     open -> WM_APP+40 / WM_LBUTTONDBLCLK (opens first clip)
//     exit -> context menu + VK_END + VK_RETURN (choose "Exit LongDesktop")
#include <windows.h>

#include <cstdio>
#include <cstring>

int wmain(int argc, wchar_t** argv) {
  SetConsoleOutputCP(CP_UTF8);
  std::printf("=== spike27 dispatch signal (diagnostic) ===\n");
  const wchar_t* mode = argc > 1 ? argv[1] : L"menu";
  if (_wcsicmp(mode, L"cmd") == 0 && argc > 2) {
    HWND cmdHwnd = FindWindowExW(HWND_MESSAGE, nullptr,
                                 L"LongDesktopDispatch_v1", nullptr);
    const UINT id = static_cast<UINT>(_wtoi(argv[2]));
    if (!cmdHwnd || !PostMessageW(cmdHwnd, WM_COMMAND, id, 0)) {
      std::printf("RESULT: FAIL - cannot post WM_COMMAND\n");
      return 2;
    }
    std::printf("posted WM_COMMAND %u\n", id);
    std::printf("RESULT: OK\n");
    return 0;
  }
  HWND hwnd = FindWindowExW(HWND_MESSAGE, nullptr,
                            L"LongDesktopDispatch_v1", nullptr);
  if (!hwnd) {
    std::printf("RESULT: FAIL - no dispatch window (resident not running)\n");
    return 2;
  }
  std::printf("dispatch hwnd=%p mode=%ls\n", static_cast<void*>(hwnd), mode);
  const bool open = _wcsicmp(mode, L"open") == 0;
  const UINT mouse = open ? WM_LBUTTONDBLCLK : WM_RBUTTONUP;
  // NOTIFYICON_VERSION_4: LOWORD(lParam)=event, HIWORD(lParam)=icon id,
  // wParam carries the anchor coordinates.
  PostMessageW(hwnd, WM_APP + 40, MAKELPARAM(1490, 1050),
               MAKELPARAM(mouse, 1));
  std::printf("posted tray callback mouse=0x%04X\n", mouse);
  if (_wcsicmp(mode, L"exit") == 0) {
    Sleep(500);
    keybd_event(VK_END, 0, 0, 0);
    keybd_event(VK_END, 0, KEYEVENTF_KEYUP, 0);
    Sleep(120);
    keybd_event(VK_RETURN, 0, 0, 0);
    keybd_event(VK_RETURN, 0, KEYEVENTF_KEYUP, 0);
    std::printf("sent VK_END + VK_RETURN\n");
  } else if (_wcsicmp(mode, L"exitclick") == 0 && argc > 3) {
    const int x = _wtoi(argv[2]);
    const int y = _wtoi(argv[3]);
    Sleep(400);
    SetCursorPos(x, y);
    mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
    mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
    std::printf("clicked menu item at (%d,%d)\n", x, y);
  }
  std::printf("RESULT: OK\n");
  return 0;
}
