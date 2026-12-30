#pragma once

#include <atomic>
#include <thread>
#include <windows.h>

namespace ld::hook {

// WH_MOUSE_LL runs on a dedicated thread with its own message loop. The hook
// callback snapshots the window at button transitions before an app can
// disappear in response to a click. No MSAA, file I/O or business logic here.
// dispatchMessage reports installation (lParam=success). The next three
// messages carry the HWND in wParam and packed screen point in lParam.
constexpr UINT kDownOffset = 1;
constexpr UINT kMoveOffset = 2;
constexpr UINT kUpOffset = 3;

class MouseHook {
 public:
  MouseHook() = default;
  ~MouseHook();
  MouseHook(const MouseHook&) = delete;
  MouseHook& operator=(const MouseHook&) = delete;

  bool Start(HWND dispatchWindow, UINT dispatchMessage);
  void Stop();

  // Periodic (30s) re-install: Windows can silently remove a low-level hook
  // after repeated LowLevelHooksTimeout overruns, with no notification to the
  // app. Re-hanging is cheaper and more reliable than trying to detect it.
  void HealthCheck();

  bool IsRunning() const { return running_.load(); }
  bool HookInstalled() const { return hookInstalled_.load(); }

 private:
  void ThreadMain();
  bool InstallHook();
  void RemoveHook();

  std::thread thread_;
  std::atomic<bool> running_{false};
  std::atomic<bool> hookInstalled_{false};
  HWND dispatchWindow_ = nullptr;
  UINT dispatchMessage_ = 0;
  HHOOK hook_ = nullptr;  // owned exclusively by the hook thread
};

}  // namespace ld::hook
