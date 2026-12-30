#pragma once

#include <windows.h>

namespace ld::shell {

// A single notification-area (tray) icon for the resident listener.
//
// The icon is drawn in code so the portable build stays a single .exe with no
// resource dependency. It uses the same cool-blue glass language as the clip
// ico and the opened panel, with a 3x3 dot grid as the clip signature.
//
// The icon is attached to the existing HWND_MESSAGE dispatch window, so it
// adds no visible window and no extra thread. Notifications arrive as
// `callbackMessage` with the mouse message in LOWORD(lParam).
class TrayIcon {
 public:
  TrayIcon() = default;
  ~TrayIcon();
  TrayIcon(const TrayIcon&) = delete;
  TrayIcon& operator=(const TrayIcon&) = delete;

  bool Add(HWND hwnd, UINT callbackMessage);
  void Remove();
  bool Added() const { return added_; }

 private:
  HWND hwnd_ = nullptr;
  HICON icon_ = nullptr;
  bool added_ = false;
};

// Exposed for the diagnostic spike; caller owns the returned HICON.
HICON MakeTrayGlyph();

}  // namespace ld::shell
