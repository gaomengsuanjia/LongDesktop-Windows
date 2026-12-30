#pragma once

#include "ld/core/types.h"

namespace ld::core {

struct Rect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

// Fixed 3/5 of the work area on both axes, centered. Never content-dependent.
Rect ComputePanelRect(const Rect& workArea, int numerator = 3, int denominator = 5);

constexpr int kGridColumns = 5;
constexpr int kGridRows = 4;
constexpr int kPreviewSide = 2;

constexpr int GridCapacity() { return kGridColumns * kGridRows; }
constexpr int PreviewCapacity() { return kPreviewSide * kPreviewSide; }

Rect GridCell(const Rect& panel, int slot);
// Coordinates relative to the panel. Painting and hit testing share the
// same rounded-to-pixels geometry, including partial rows.
struct PanelLayout {
  int header = 0;
  int footer = 0;
  int columns = 0;
  int rows = 0;
  int count = 0;
  int gap = 0;
  Rect bounds;
  Rect Card(int slot) const;
  int Hit(int x, int y) const;
};
PanelLayout LayoutApps(int width, int height, float scale, int count);

// Minimal transparent canvas containing both ends of an icon-to-panel zoom.
struct ZoomLayout {
  Rect canvas;
  float pivotX = 0;
  float pivotY = 0;
  float startScale = 0.74f;
};
ZoomLayout LayoutZoom(const Rect& panel, const Rect& icon);
bool NeedsScroll(int itemCount);
int PageCount(int itemCount);  // diagnostic only; paging is not used

}  // namespace ld::core
