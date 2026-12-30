// Spike 2: WH_MOUSE_LL install / callback / teardown on a dedicated message loop.
// Never swallows a message (always CallNextHookEx). No DLL injection into
// explorer. Distinguishing "drag A onto B" itself needs an interactive session;
// this spike only proves the low-level hook path and its teardown are safe.

#include <windows.h>

#include <cstdio>
#include <cstdlib>

#include "spike_common.h"

namespace {
HHOOK g_hook = nullptr;
unsigned g_total = 0;
unsigned g_down = 0;
unsigned g_up = 0;
unsigned g_move = 0;
}  // namespace

LRESULT CALLBACK LowLevelMouseProc(int code, WPARAM wp, LPARAM lp) {
  if (code == HC_ACTION) {
    ++g_total;
    if (wp == WM_LBUTTONDOWN) ++g_down;
    else if (wp == WM_LBUTTONUP) ++g_up;
    else if (wp == WM_MOUSEMOVE) ++g_move;
  }
  return CallNextHookEx(g_hook, code, wp, lp);
}

int main(int argc, char** argv) {
  spike::PrintHeader("spike2 low-level mouse hook",
                     "verify WH_MOUSE_LL works without injection or swallowed input");

  const int seconds = argc > 1 ? std::atoi(argv[1]) : 5;
  if (seconds <= 0 || seconds > 60) {
    std::printf("usage: spike2_hook_drag [seconds 1..60]\n");
    return 1;
  }

  HKEY key = nullptr;
  DWORD timeout = 0;
  DWORD size = sizeof(timeout);
  if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", 0, KEY_READ,
                    &key) == ERROR_SUCCESS) {
    RegQueryValueExW(key, L"LowLevelHooksTimeout", nullptr, nullptr,
                     reinterpret_cast<LPBYTE>(&timeout), &size);
    RegCloseKey(key);
  }
  std::printf("LowLevelHooksTimeout: %lu ms (0 = system default 300ms)\n", timeout);

  g_hook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc,
                             GetModuleHandleW(nullptr), 0);
  std::printf("SetWindowsHookEx(WH_MOUSE_LL): %s (err=%lu)\n",
              g_hook ? "ok" : "FAILED", g_hook ? 0 : GetLastError());
  if (!g_hook) {
    std::printf("RESULT: FAIL - hook unavailable (fallback: right-click merge)\n");
    return 2;
  }

  std::printf("listening for %d s; move the mouse or drag a shortcut to see events\n",
              seconds);
  const ULONGLONG deadline = GetTickCount64() +
                             static_cast<ULONGLONG>(seconds) * 1000ULL;
  MSG msg = {};
  while (GetTickCount64() < deadline) {
    if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) break;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    } else {
      MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
    }
  }

  const bool unhooked = UnhookWindowsHookEx(g_hook) != FALSE;
  std::printf("UnhookWindowsHookEx: %s\n", unhooked ? "ok" : "FAILED");
  std::printf("callback events: total=%u down=%u up=%u move=%u\n", g_total,
              g_down, g_up, g_move);
  std::printf("callback body: wParam compare + counters only, no I/O, no swallow\n");
  std::printf("RESULT: %s - hook installed/uninstalled cleanly%s\n",
              unhooked ? "PASS" : "FAIL",
              g_total == 0 ? "; no input during window (interactive drag verdict pending)"
                           : "; live input observed");
  return unhooked ? 0 : 2;
}
