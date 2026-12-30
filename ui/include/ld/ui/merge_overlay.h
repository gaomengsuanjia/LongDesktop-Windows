#pragma once

#include <windows.h>
#include <ole2.h>
#include <functional>
#include <string>
#include <vector>
#include "ld/shell/desktop_probe.h"

namespace ld::ui {

using ld::shell::MergeSite;

// Only the disjoint shortcut rectangles participate in OLE hit testing.
// The feedback window is a separate, input-transparent layered window.
class MergeOverlay {
 public:
  using Accept = std::function<bool(const MergeSite&, const MergeSite&, POINT)>;
  MergeOverlay() = default;
  ~MergeOverlay();
  MergeOverlay(const MergeOverlay&) = delete;
  MergeOverlay& operator=(const MergeOverlay&) = delete;
  bool Begin(HWND desktop, MergeSite source, std::vector<MergeSite> sites,
             bool animate, Accept accept);
  void Cancel();
  void Shutdown();
  bool Active() const { return active_; }
  HWND Window() const { return window_; }
  bool PreviewVisible() const { return preview_ && IsWindowVisible(preview_); }

 private:
  struct Target;
  static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
  bool Create();
  int Hit(POINT pt) const;
  void Hover(int index);
  void Tick();
  void Paint(const RECT& rect, float progress, bool finish);

  HWND window_ = nullptr;
  HWND preview_ = nullptr;
  HWND desktop_ = nullptr;
  Target* target_ = nullptr;
  Accept accept_;
  MergeSite source_;
  std::vector<MergeSite> sites_;
  std::vector<unsigned char> pixels_;
  bool active_ = false;
  bool entered_ = false;
  bool animate_ = false;
  bool finishing_ = false;
  bool drawing_ = false;
  int hover_ = -1;
  ULONGLONG changed_ = 0;
  ULONGLONG released_ = 0;
  ULONGLONG generation_ = 0;
};
}  // namespace ld::ui
