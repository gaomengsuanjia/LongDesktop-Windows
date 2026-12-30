// spike26_tray_control - diagnostic only.
//
// Sends real input to the LongDesktop tray icon to verify the context menu and
// the right-click -> exit path without hand-guessing window messages.
//
//   spike26_tray_control menu <x> <y>   right-click, leave the menu open
//   spike26_tray_control exit <x> <y>   right-click, VK_END, VK_RETURN
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
  SetConsoleOutputCP(CP_UTF8);
  std::printf("=== spike26 tray control (diagnostic) ===\n");
  if (argc < 4) {
    std::printf("usage: spike26_tray_control menu|exit <x> <y>\n");
    return 2;
  }
  const int x = std::atoi(argv[2]);
  const int y = std::atoi(argv[3]);
  const bool doExit = std::strcmp(argv[1], "exit") == 0;
  const bool left = std::strcmp(argv[1], "left") == 0;
  SetCursorPos(x, y);
  if (left) {
    mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
    mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
    std::printf("left-click at (%d,%d)\n", x, y);
  } else {
    mouse_event(MOUSEEVENTF_RIGHTDOWN, 0, 0, 0, 0);
    mouse_event(MOUSEEVENTF_RIGHTUP, 0, 0, 0, 0);
    std::printf("right-click at (%d,%d)\n", x, y);
  }
  if (left) return 0;
  if (doExit) {
    Sleep(500);
    keybd_event(VK_END, 0, 0, 0);
    keybd_event(VK_END, 0, KEYEVENTF_KEYUP, 0);
    Sleep(120);
    keybd_event(VK_RETURN, 0, 0, 0);
    keybd_event(VK_RETURN, 0, KEYEVENTF_KEYUP, 0);
    std::printf("sent VK_END + VK_RETURN (last menu item = exit)\n");
  }
  std::printf("RESULT: OK\n");
  return 0;
}
