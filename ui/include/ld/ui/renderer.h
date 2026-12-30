#pragma once

#include <d2d1_1.h>
#include <dwrite.h>

#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>

#include "ld/core/layout.h"

namespace ld::ui {

constexpr int kCloseHit = -2;
constexpr int kTitleHit = -3;
D2D1_RECT_F TitleField(float width, float header, float scale);
inline D2D1_POINT_2F CloseCenter(float width, float header, float scale) {
  return {width - 36 * scale, header / 2};
}

struct PanelItem {
  std::wstring name;
  std::wstring path;   // hidden member .lnk, or launch target
  bool orphan = false;  // launch hint only; does NOT suppress icon extraction
};

struct RenderTheme {
  bool light = true;
  bool transparentPlate = false;  // Win11 Acrylic: DWM supplies the material
  bool roundedSelfDrawn = false;  // Win10: draw rounded plate into alpha surface
  bool blurredBackdrop = false;   // Win10: our own captured+gaussian-ish blur
  float plateAlpha = 1.0f;
  float uiScale = 1.0f;  // physical pixels per 96-DPI logical pixel
  std::wstring editError;
};

// One-shot rendering: the whole 5x4 grid is drawn into a single DComp surface
// once (and on hover/scroll changes only). Animation never redraws here.
class Renderer {
 public:
  ~Renderer();
  bool Initialize(float scale = 1.0f);
  void Shutdown();
  void ReleaseDeviceBitmaps();

  // Extract every item's icon at exactly the size it will be drawn, so D2D
  // never has to resample it. Redraw (hover / scroll) reuses cached bitmaps.
  bool PrepareIcons(const std::vector<PanelItem>& items, int iconPixels);
  struct IconRequest {
    std::wstring path;
    int pixels;
  };
  static constexpr std::size_t kRecentLimit = 64;
  void Prefetch(std::vector<IconRequest> requests);
  void StopPrefetch();
  // Capture the desktop behind the panel once and blur a 1/4-scale copy.
  // Acrylic-like material on Win10 without a per-frame blur pass.
  bool PrepareBackdrop(const ld::core::Rect& screenRect);
  void ClearIconCache();
  std::size_t CachedIconCount() const { return icons_.size(); }
  // BGRA (premultiplied, top-down) of one cached item, for drag feedback.
  const std::vector<unsigned char>* IconBits(int index, int* width,
                                             int* height) const;

  bool DrawPanel(ID2D1DeviceContext* dc, const D2D1_SIZE_F& size,
                 const std::vector<PanelItem>& items, int scrollRows,
                 int hoverIndex, const RenderTheme& theme,
                 const std::wstring& title, bool titleEditing = false,
                 int pressed = -1);

 private:
  bool EnsureBitmaps(ID2D1DeviceContext* dc);

  ID2D1Factory1* d2d_ = nullptr;
  IDWriteFactory* write_ = nullptr;
  IDWriteTextFormat* labelFormat_ = nullptr;
  IDWriteTextFormat* titleFormat_ = nullptr;
  IDWriteTextFormat* metaFormat_ = nullptr;

  struct CachedIcon {
    std::vector<unsigned char> bgra;
    int width = 0;
    int height = 0;
    bool valid = false;
    ID2D1Bitmap1* bitmap = nullptr;
  };
  std::vector<CachedIcon> icons_;
  // Small CPU-only cache across opens. Never retain device-bound bitmaps.
  struct RecentIcon {
    std::wstring path;
    FILETIME modified;
    int request, width, height;
    std::vector<unsigned char> pixels;
  };
  void LoadIcon(const std::wstring& path, int request, CachedIcon& icon,
                bool background);
  std::mutex recentMutex_;
  std::vector<RecentIcon> recent_;
  std::jthread prefetch_;

  std::vector<unsigned char> backdrop_;
  int backdropW_ = 0;
  int backdropH_ = 0;
  ID2D1Bitmap1* backdropBitmap_ = nullptr;
  // Tiny deterministic grain tile, stretched once over the glass. A perfectly
  // flat gradient reads as plastic; Acrylic has a fine luminance texture.
  std::vector<unsigned char> noise_;
  int noiseSize_ = 0;
  ID2D1Bitmap1* noiseBitmap_ = nullptr;
};

int PanelIconSize(const ld::core::PanelLayout& layout, float uiScale);

}  // namespace ld::ui
