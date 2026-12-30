#pragma once

#include <dcomp.h>

#include <functional>
#include <string>
#include <vector>
#include <windows.h>

#include "ld/core/capabilities.h"
#include "ld/core/layout.h"
#include "ld/ui/renderer.h"

namespace ld::ui {

struct PanelCallbacks {
  std::function<void(int index)> onLaunch;
  // Drag an item out of the panel: the app restores that member to the Desktop.
  std::function<void(int index)> onExtract;
  std::function<void()> onClosed;
  // Empty on success, otherwise a user-facing reason to keep editing.
  std::function<std::wstring(const std::wstring& name)> onRename;
  // Optional diagnostic hook; the app routes it to trace.log. Never used for
  // control flow, only to explain focus/close events on a real desktop.
  std::function<void(const std::string& line)> onDiagnostic;
};

// Centered 3/5 x 3/5 modal panel. Created on demand, destroyed on close: no
// resident visible window while idle. WS_EX_TOOLWINDOW keeps it out of Alt+Tab.
class Panel {
 public:
  Panel() = default;
  ~Panel();
  Panel(const Panel&) = delete;
  Panel& operator=(const Panel&) = delete;

  // Never show a window on button-down. Optionally prepare Win10's blur.
  void PrepareGraphics(ld::core::Rect backdrop = {});
  void DiscardPreparation();
  void ReleaseIdleGraphics();
  void WarmGraphics();
  void PrefetchIcons(std::vector<Renderer::IconRequest> requests);
  void Shutdown();
  bool Open(const ld::core::Rect& workArea, const ld::core::Capabilities& caps,
            const std::vector<PanelItem>& items, const std::wstring& title,
            PanelCallbacks callbacks, ld::core::Rect icon = {});
  void Close();
  void ForceClose();  // destroy immediately
  bool IsOpen() const { return hwnd_ != nullptr; }
  HWND Window() const { return hwnd_; }
  bool ContainsPoint(POINT screen) const;
  void OnOutsidePress(HWND hitWindow);
  bool CanRefresh() const {
    return hwnd_ && !closing_ && !titleEditing_ && pressIndex_ == -1;
  }
  // Live content update without closing/reopening: a merge or extract that
  // lands while the panel is open must show the new member list immediately.
  bool RefreshItems(const std::vector<PanelItem>& items,
                    const std::wstring& title);
  std::wstring ItemPathAt(int index) const;
  ld::core::Rect Rect() const { return rect_; }
  int HoverIndex() const { return hoverIndex_; }
  const std::string& LastError() const { return lastError_; }

 private:
  static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);
  bool CreateDevices();
  bool CreateComposition();
  void ReleaseComposition(bool retainDevices = false);
  bool Redraw();
  bool Animate(bool opening);
  bool StartZoom();
  void FinishZoom();
  void ReleaseZoom();
  ld::core::PanelLayout Layout() const;
  int ItemAtPoint(POINT client) const;
  void CreateDragGhost(int index);
  void MoveDragGhost(POINT screen);
  void DestroyDragGhost();
  bool InTitleHitZone(POINT client) const;
  static LRESULT CALLBACK EditProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
  void BeginTitleEdit();
  void CancelTitleEdit();
  bool CommitTitleEdit();

  HWND hwnd_ = nullptr;
  HWND previousForeground_ = nullptr;
  ld::core::Rect rect_{};
  ld::core::Rect preparedBackdrop_{};
  ULONGLONG backdropTick_ = 0;
  ld::core::ZoomLayout zoom_{};
  RECT sourceIcon_{};
  HWND zoomWindow_ = nullptr;
  IDCompositionTarget* zoomTarget_ = nullptr;
  IDCompositionVisual* zoomVisual_ = nullptr;
  IDCompositionScaleTransform* zoomScale_ = nullptr;
  IDCompositionEffectGroup* zoomEffect_ = nullptr;
  ld::core::Capabilities caps_{};
  std::vector<PanelItem> items_;
  std::wstring title_;
  PanelCallbacks callbacks_;
  Renderer renderer_;
  RenderTheme theme_;
  HWND dragGhost_ = nullptr;
  HBITMAP ghostBitmap_ = nullptr;
  HDC ghostDc_ = nullptr;
  float uiScale_ = 1.0f;
  int iconPixels_ = 0;
  int hoverIndex_ = -1;
  int pressIndex_ = -1;
  POINT pressPoint_{};
  bool dragging_ = false;
  bool tracking_ = false;
  int scrollRows_ = 0;
  bool closing_ = false;
  bool titleEditing_ = false;
  // explorer can reclaim the foreground asynchronously right after launching
  // the --clip fallback. Ignore that brief focus loss so the panel survives.
  ULONGLONG openedTick_ = 0;
  HWND edit_ = nullptr;
  HFONT editFont_ = nullptr;
  bool composing_ = false;
  std::string lastError_;

  IDCompositionDevice* device_ = nullptr;
  IDCompositionTarget* target_ = nullptr;
  IDCompositionVisual* visual_ = nullptr;
  IDCompositionSurface* surface_ = nullptr;
  IDCompositionScaleTransform* scale_ = nullptr;
  IDCompositionEffectGroup* effect_ = nullptr;
  // CreateSurface + BeginDraw(ID2D1DeviceContext) requires a DComp device
  // bound to a D2D device (spike7). Only the resident opts into reuse.
  bool keepDevices_ = false;
  IUnknown* d3dDevice_ = nullptr;
  IUnknown* dxgiDevice_ = nullptr;
  IUnknown* d2dDevice_ = nullptr;

  static constexpr UINT kCloseTimer = 1;
  static constexpr UINT kZoomTimer = 2;
};

}  // namespace ld::ui
