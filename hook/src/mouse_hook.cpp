#include "ld/hook/mouse_hook.h"

namespace ld::hook {
namespace {

constexpr UINT kRelayBase = WM_APP + 20;
constexpr UINT kQuitMessage = WM_APP + 12;
constexpr UINT kRehangMessage = WM_APP + 13;

std::atomic<DWORD> g_relayThreadId{0};
std::atomic<HHOOK> g_hook{nullptr};

LRESULT CALLBACK LowLevelMouseProc(int code, WPARAM wp, LPARAM lp) {
  if (code == HC_ACTION &&
      (wp == WM_LBUTTONDOWN || wp == WM_MOUSEMOVE || wp == WM_LBUTTONUP)) {
    const auto* data = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
    if (data) {
      const UINT offset = wp == WM_MOUSEMOVE ? kMoveOffset :
                          wp == WM_LBUTTONDOWN ? kDownOffset : kUpOffset;
      const HWND hit = wp == WM_MOUSEMOVE ? nullptr : WindowFromPoint(data->pt);
      PostThreadMessageW(
          g_relayThreadId.load(std::memory_order_relaxed), kRelayBase + offset,
          reinterpret_cast<WPARAM>(hit),
          MAKELPARAM(static_cast<short>(data->pt.x),
                     static_cast<short>(data->pt.y)));
    }
  }
  return CallNextHookEx(g_hook.load(std::memory_order_relaxed), code, wp, lp);
}

}  // namespace

MouseHook::~MouseHook() { Stop(); }

bool MouseHook::InstallHook() {
  RemoveHook();
  HHOOK h = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc,
                              GetModuleHandleW(nullptr), 0);
  if (!h) {
    hookInstalled_.store(false);
    return false;
  }
  hook_ = h;
  g_hook.store(h, std::memory_order_relaxed);
  hookInstalled_.store(true);
  return true;
}

void MouseHook::RemoveHook() {
  if (hook_) {
    g_hook.store(nullptr, std::memory_order_relaxed);
    UnhookWindowsHookEx(hook_);
    hook_ = nullptr;
  }
  hookInstalled_.store(false);
}

void MouseHook::ThreadMain() {
  g_relayThreadId.store(GetCurrentThreadId(), std::memory_order_relaxed);
  MSG msg = {};
  // Ensure a message queue exists before the first PostThreadMessage.
  PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);

  if (!InstallHook()) {
    PostMessageW(dispatchWindow_, dispatchMessage_, 0, 0);
    running_.store(false);
    return;
  }
  PostMessageW(dispatchWindow_, dispatchMessage_, 0, 1);

  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (msg.message == kQuitMessage) break;
    if (msg.message == kRehangMessage) {
      InstallHook();
      continue;
    }
    if (msg.message > kRelayBase && msg.message <= kRelayBase + kUpOffset) {
      // Second hop: still no Win32 work here, just hand the raw sample to
      // the app thread where DesktopProbe / DragDetector live.
      PostMessageW(dispatchWindow_, dispatchMessage_ + (msg.message - kRelayBase),
                   msg.wParam, msg.lParam);
    }
  }

  RemoveHook();
  g_relayThreadId.store(0, std::memory_order_relaxed);
  running_.store(false);
}

bool MouseHook::Start(HWND dispatchWindow, UINT dispatchMessage) {
  if (running_.load() || !dispatchWindow || dispatchMessage < WM_APP) {
    return false;
  }
  dispatchWindow_ = dispatchWindow;
  dispatchMessage_ = dispatchMessage;
  running_.store(true);
  thread_ = std::thread([this] { ThreadMain(); });
  return true;
}

void MouseHook::Stop() {
  if (!thread_.joinable()) {
    running_.store(false);
    return;
  }
  for (int i = 0; i < 20 && running_.load(); ++i) {
    PostThreadMessageW(g_relayThreadId.load(std::memory_order_relaxed),
                       kQuitMessage, 0, 0);
    Sleep(10);
  }
  thread_.join();
  running_.store(false);
}

void MouseHook::HealthCheck() {
  if (!running_.load()) return;
  PostThreadMessageW(g_relayThreadId.load(std::memory_order_relaxed),
                     kRehangMessage, 0, 0);
}

}  // namespace ld::hook
